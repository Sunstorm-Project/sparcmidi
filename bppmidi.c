/*
 * bppmidi — Solaris 7 DDI/DKI driver for the SPARCstation 4/5
 *           bidirectional parallel port (bpp).
 *
 * Exposes the raw bpp register space via peek/poke ioctls for
 * hardware probing and MIDI adapter development.
 *
 * Register map (28 bytes mapped from SBus):
 *   0x00  DMA CSR          (32-bit)  — control/status, interrupt pending
 *   0x04  DMA address       (32-bit)
 *   0x08  DMA byte count    (32-bit)
 *   0x0C  DMA test/diag     (32-bit)
 *   0x10  Hardware config    (32-bit)
 *   0x14  Operation config   (16-bit)
 *   0x16  Pin direction      (16-bit)
 *   0x18  Interrupt control  (16-bit)
 *   0x1A  (padding)          (16-bit)
 *
 * Bugs fixed from original version:
 *   1. Mutex now initialized with iblock cookie (was NULL — panics
 *      on first interrupt due to priority inversion).
 *   2. Interrupt handler checks DMA CSR bits 0-1 before claiming
 *      (was unconditional — starved other devices on shared SBus IRQ).
 *   3. Register access in ioctls now holds the mutex.
 *   4. iblock cookie passed to ddi_add_intr / ddi_remove_intr.
 */

#include <sys/types.h>
#include <sys/param.h>
#include <sys/conf.h>
#include <sys/file.h>
#include <sys/open.h>
#include <sys/stat.h>
#include <sys/modctl.h>
#include <sys/errno.h>
#include <sys/ddi.h>
#include <sys/sunddi.h>

#include "bppmidi.h"

#define BPPMIDI_NAME "bppmidi"

typedef struct bppmidi_state {
    dev_info_t              *dip;
    volatile unsigned char  *regs8;
    volatile unsigned short *regs16;
    volatile unsigned int   *regs32;
    ddi_iblock_cookie_t      iblock_cookie;
    kmutex_t                 lock;
    unsigned int             intr_count;
    int                      instance;
    int                      is_open;
} bppmidi_state_t;

static void *bppmidi_softstate;

/* Forward declarations */
static int    bppmidi_getinfo(dev_info_t *, ddi_info_cmd_t, void *, void **);
static int    bppmidi_attach(dev_info_t *, ddi_attach_cmd_t);
static int    bppmidi_detach(dev_info_t *, ddi_detach_cmd_t);
static int    bppmidi_open(dev_t *, int, int, cred_t *);
static int    bppmidi_close(dev_t, int, int, cred_t *);
static int    bppmidi_ioctl(dev_t, int, intptr_t, int, cred_t *, int *);
static uint_t bppmidi_intr(caddr_t arg);

static struct cb_ops bppmidi_cb_ops = {
    bppmidi_open,       /* open */
    bppmidi_close,      /* close */
    nodev,              /* strategy */
    nodev,              /* print */
    nodev,              /* dump */
    nodev,              /* read */
    nodev,              /* write */
    bppmidi_ioctl,      /* ioctl */
    nodev,              /* devmap */
    nodev,              /* mmap */
    nodev,              /* segmap */
    nochpoll,           /* poll */
    ddi_prop_op,        /* prop_op */
    0,                  /* streamtab */
    D_NEW | D_MP        /* flags */
};

static struct dev_ops bppmidi_dev_ops = {
    DEVO_REV,
    0,
    bppmidi_getinfo,
    nulldev,            /* identify */
    nulldev,            /* probe */
    bppmidi_attach,
    bppmidi_detach,
    nodev,              /* reset */
    &bppmidi_cb_ops,
    (struct bus_ops *)0
};

static struct modldrv modldrv = {
    &mod_driverops,
    "SS4/SS5 bpp probe driver v0.2",
    &bppmidi_dev_ops
};

static struct modlinkage modlinkage = {
    MODREV_1,
    &modldrv,
    NULL
};

/* ------------------------------------------------------------------ */
/*  Module entry points                                               */
/* ------------------------------------------------------------------ */

int
_init(void)
{
    int return_code;

    return_code = ddi_soft_state_init(&bppmidi_softstate,
        sizeof (bppmidi_state_t), 1);
    if (return_code != 0)
        return (return_code);

    return_code = mod_install(&modlinkage);
    if (return_code != 0)
        ddi_soft_state_fini(&bppmidi_softstate);

    return (return_code);
}

int
_fini(void)
{
    int return_code;

    return_code = mod_remove(&modlinkage);
    if (return_code == 0)
        ddi_soft_state_fini(&bppmidi_softstate);

    return (return_code);
}

int
_info(struct modinfo *modinfop)
{
    return (mod_info(&modlinkage, modinfop));
}

/* ------------------------------------------------------------------ */
/*  Autoconfiguration                                                 */
/* ------------------------------------------------------------------ */

static int
bppmidi_getinfo(dev_info_t *dip, ddi_info_cmd_t cmd, void *arg, void **result)
{
    bppmidi_state_t *state;
    int instance = getminor((dev_t)arg);

    switch (cmd) {
    case DDI_INFO_DEVT2DEVINFO:
        state = ddi_get_soft_state(bppmidi_softstate, instance);
        if (state == NULL)
            return (DDI_FAILURE);
        *result = state->dip;
        return (DDI_SUCCESS);

    case DDI_INFO_DEVT2INSTANCE:
        *result = (void *)(uintptr_t)instance;
        return (DDI_SUCCESS);
    }

    return (DDI_FAILURE);
}

static int
bppmidi_attach(dev_info_t *dip, ddi_attach_cmd_t cmd)
{
    bppmidi_state_t *state;
    int instance;
    int return_code;
    caddr_t register_base;

    if (cmd != DDI_ATTACH)
        return (DDI_FAILURE);

    instance = ddi_get_instance(dip);

    return_code = ddi_soft_state_zalloc(bppmidi_softstate, instance);
    if (return_code != DDI_SUCCESS)
        return (DDI_FAILURE);

    state = ddi_get_soft_state(bppmidi_softstate, instance);
    if (state == NULL)
        return (DDI_FAILURE);

    state->dip = dip;
    state->instance = instance;
    state->intr_count = 0;
    state->is_open = 0;
    state->regs8 = NULL;
    state->regs16 = NULL;
    state->regs32 = NULL;

    /*
     * FIX 1: Get the interrupt block cookie BEFORE mutex_init so the
     * mutex is initialized at the correct interrupt priority level.
     * Without this, mutex_enter from the interrupt handler panics on
     * priority inversion.
     */
    return_code = ddi_get_iblock_cookie(dip, 0, &state->iblock_cookie);
    if (return_code != DDI_SUCCESS) {
        cmn_err(CE_WARN, "%s%d: ddi_get_iblock_cookie failed",
            BPPMIDI_NAME, instance);
        goto fail;
    }

    mutex_init(&state->lock, NULL, MUTEX_DRIVER,
        (void *)state->iblock_cookie);

    return_code = ddi_map_regs(dip, 0, &register_base, 0, BPP_REG_SIZE);
    if (return_code != DDI_SUCCESS) {
        cmn_err(CE_WARN, "%s%d: ddi_map_regs failed",
            BPPMIDI_NAME, instance);
        goto fail_mutex;
    }

    state->regs8 = (volatile unsigned char *)register_base;
    state->regs16 = (volatile unsigned short *)register_base;
    state->regs32 = (volatile unsigned int *)register_base;

    /* FIX 4: Pass iblock_cookie to ddi_add_intr */
    return_code = ddi_add_intr(dip, 0, &state->iblock_cookie, NULL,
        bppmidi_intr, (caddr_t)state);
    if (return_code != DDI_SUCCESS) {
        cmn_err(CE_WARN, "%s%d: ddi_add_intr failed",
            BPPMIDI_NAME, instance);
        goto fail_unmap;
    }

    if (ddi_create_minor_node(dip, "bppmidi", S_IFCHR, instance,
        NULL, 0) != DDI_SUCCESS) {
        cmn_err(CE_WARN, "%s%d: ddi_create_minor_node failed",
            BPPMIDI_NAME, instance);
        goto fail_intr;
    }

    ddi_report_dev(dip);
    return (DDI_SUCCESS);

fail_intr:
    ddi_remove_intr(dip, 0, state->iblock_cookie);
fail_unmap:
    {
        caddr_t unmap_address = (caddr_t)state->regs8;
        ddi_unmap_regs(dip, 0, &unmap_address, 0, BPP_REG_SIZE);
    }
fail_mutex:
    mutex_destroy(&state->lock);
fail:
    ddi_soft_state_free(bppmidi_softstate, instance);
    return (DDI_FAILURE);
}

static int
bppmidi_detach(dev_info_t *dip, ddi_detach_cmd_t cmd)
{
    bppmidi_state_t *state;
    int instance;

    if (cmd != DDI_DETACH)
        return (DDI_FAILURE);

    instance = ddi_get_instance(dip);
    state = ddi_get_soft_state(bppmidi_softstate, instance);
    if (state == NULL)
        return (DDI_FAILURE);

    ddi_remove_minor_node(dip, NULL);
    ddi_remove_intr(dip, 0, state->iblock_cookie);

    if (state->regs8 != NULL) {
        caddr_t register_base = (caddr_t)state->regs8;
        ddi_unmap_regs(dip, 0, &register_base, 0, BPP_REG_SIZE);
    }

    mutex_destroy(&state->lock);
    ddi_soft_state_free(bppmidi_softstate, instance);

    return (DDI_SUCCESS);
}

/* ------------------------------------------------------------------ */
/*  Character device operations                                       */
/* ------------------------------------------------------------------ */

static int
bppmidi_open(dev_t *devp, int flag, int otyp, cred_t *cred_p)
{
    bppmidi_state_t *state;
    int instance = getminor(*devp);

    if (otyp != OTYP_CHR)
        return (EINVAL);

    state = ddi_get_soft_state(bppmidi_softstate, instance);
    if (state == NULL)
        return (ENXIO);

    mutex_enter(&state->lock);
    if (state->is_open) {
        mutex_exit(&state->lock);
        return (EBUSY);
    }
    state->is_open = 1;
    mutex_exit(&state->lock);

    return (0);
}

static int
bppmidi_close(dev_t dev, int flag, int otyp, cred_t *cred_p)
{
    bppmidi_state_t *state;
    int instance = getminor(dev);

    state = ddi_get_soft_state(bppmidi_softstate, instance);
    if (state == NULL)
        return (ENXIO);

    mutex_enter(&state->lock);
    state->is_open = 0;
    mutex_exit(&state->lock);

    return (0);
}

static int
bppmidi_ioctl(dev_t dev, int cmd, intptr_t arg, int mode,
    cred_t *cred_p, int *rval_p)
{
    bppmidi_state_t *state;
    int instance = getminor(dev);
    struct bppmidi_regs_dump dump;
    struct bppmidi_regop regop;
    int byte_index;

    state = ddi_get_soft_state(bppmidi_softstate, instance);
    if (state == NULL)
        return (ENXIO);

    switch (cmd) {
    case BPPMIDI_IOC_GETREGS:
        /*
         * FIX 3: Hold the lock while reading registers so an
         * interrupt mid-dump doesn't give inconsistent state.
         */
        mutex_enter(&state->lock);
        for (byte_index = 0; byte_index < BPP_REG_SIZE; byte_index++)
            dump.bytes[byte_index] = state->regs8[byte_index];
        mutex_exit(&state->lock);
        if (ddi_copyout(&dump, (void *)arg, sizeof (dump), mode) != 0)
            return (EFAULT);
        return (0);

    case BPPMIDI_IOC_PEEK8:
        if (ddi_copyin((void *)arg, &regop, sizeof (regop), mode) != 0)
            return (EFAULT);
        if (regop.offset >= BPP_REG_SIZE)
            return (EINVAL);
        mutex_enter(&state->lock);
        regop.value = state->regs8[regop.offset];
        mutex_exit(&state->lock);
        if (ddi_copyout(&regop, (void *)arg, sizeof (regop), mode) != 0)
            return (EFAULT);
        return (0);

    case BPPMIDI_IOC_POKE8:
        if (ddi_copyin((void *)arg, &regop, sizeof (regop), mode) != 0)
            return (EFAULT);
        if (regop.offset >= BPP_REG_SIZE)
            return (EINVAL);
        mutex_enter(&state->lock);
        state->regs8[regop.offset] = (unsigned char)(regop.value & 0xff);
        mutex_exit(&state->lock);
        return (0);

    case BPPMIDI_IOC_PEEK16:
        if (ddi_copyin((void *)arg, &regop, sizeof (regop), mode) != 0)
            return (EFAULT);
        if (regop.offset > 0x1a || (regop.offset & 1))
            return (EINVAL);
        mutex_enter(&state->lock);
        regop.value = state->regs16[regop.offset >> 1];
        mutex_exit(&state->lock);
        if (ddi_copyout(&regop, (void *)arg, sizeof (regop), mode) != 0)
            return (EFAULT);
        return (0);

    case BPPMIDI_IOC_POKE16:
        if (ddi_copyin((void *)arg, &regop, sizeof (regop), mode) != 0)
            return (EFAULT);
        if (regop.offset > 0x1a || (regop.offset & 1))
            return (EINVAL);
        mutex_enter(&state->lock);
        state->regs16[regop.offset >> 1] =
            (unsigned short)(regop.value & 0xffff);
        mutex_exit(&state->lock);
        return (0);

    case BPPMIDI_IOC_PEEK32:
        if (ddi_copyin((void *)arg, &regop, sizeof (regop), mode) != 0)
            return (EFAULT);
        if (regop.offset > 0x18 || (regop.offset & 3))
            return (EINVAL);
        mutex_enter(&state->lock);
        regop.value = state->regs32[regop.offset >> 2];
        mutex_exit(&state->lock);
        if (ddi_copyout(&regop, (void *)arg, sizeof (regop), mode) != 0)
            return (EFAULT);
        return (0);

    case BPPMIDI_IOC_POKE32:
        if (ddi_copyin((void *)arg, &regop, sizeof (regop), mode) != 0)
            return (EFAULT);
        if (regop.offset > 0x18 || (regop.offset & 3))
            return (EINVAL);
        mutex_enter(&state->lock);
        state->regs32[regop.offset >> 2] = regop.value;
        mutex_exit(&state->lock);
        return (0);

    case BPPMIDI_IOC_GETINTR:
        regop.offset = 0;
        mutex_enter(&state->lock);
        regop.value = state->intr_count;
        mutex_exit(&state->lock);
        if (ddi_copyout(&regop, (void *)arg, sizeof (regop), mode) != 0)
            return (EFAULT);
        return (0);

    case BPPMIDI_IOC_CLRINTR:
        mutex_enter(&state->lock);
        state->intr_count = 0;
        mutex_exit(&state->lock);
        return (0);
    }

    return (ENOTTY);
}

/* ------------------------------------------------------------------ */
/*  Interrupt handler                                                 */
/* ------------------------------------------------------------------ */

/*
 * FIX 2: Check DMA CSR before claiming the interrupt.
 *
 * The Sun bpp driver (from disassembly of bpp_intr at 0x1798) does:
 *   ld [%l0], %o0          ; load DMA CSR at offset 0
 *   btst 1, %o0            ; bit 0 = TC (transfer complete)
 *   bne -> claimed
 *   btst 2, %o0            ; bit 1 = ERR
 *   bne -> claimed
 *   ; ... fall through to unclaimed
 *
 * On SBus, interrupts are shared across devices on the same level.
 * Returning DDI_INTR_CLAIMED without checking starves every other
 * driver on the same IRQ (disk, network, serial).
 */
static uint_t
bppmidi_intr(caddr_t arg)
{
    bppmidi_state_t *state = (bppmidi_state_t *)arg;
    unsigned int csr_value;

    /* Read DMA CSR — is this interrupt ours? */
    csr_value = state->regs32[BPP_DMA_CSR_OFF >> 2];
    if (!(csr_value & BPP_CSR_INT_MASK))
        return (DDI_INTR_UNCLAIMED);

    mutex_enter(&state->lock);
    state->intr_count++;
    mutex_exit(&state->lock);

    return (DDI_INTR_CLAIMED);
}
