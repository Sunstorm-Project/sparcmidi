/*
 * bppmidi.h — Shared ioctl definitions for the bppmidi driver
 *
 * Used by both the kernel driver (bppmidi.c) and userland test
 * programs (bppmidi_test.c).
 */

#ifndef _BPPMIDI_H
#define _BPPMIDI_H

/* ioctl commands — 'M' namespace */
#define BPPMIDI_IOC_GETREGS   (('M' << 8) | 1)
#define BPPMIDI_IOC_PEEK8     (('M' << 8) | 2)
#define BPPMIDI_IOC_POKE8     (('M' << 8) | 3)
#define BPPMIDI_IOC_PEEK16    (('M' << 8) | 4)
#define BPPMIDI_IOC_POKE16    (('M' << 8) | 5)
#define BPPMIDI_IOC_PEEK32    (('M' << 8) | 6)
#define BPPMIDI_IOC_POKE32    (('M' << 8) | 7)
#define BPPMIDI_IOC_GETINTR   (('M' << 8) | 8)
#define BPPMIDI_IOC_CLRINTR   (('M' << 8) | 9)

/* BPP register space size — 0x1c (28) bytes mapped from SBus */
#define BPP_REG_SIZE          0x1c

/*
 * BPP DMA CSR (Control/Status Register) — offset 0x00, 32-bit
 * From disassembly of the Sun bpp driver (bpp_intr):
 *   ld [%l0], %o0; btst 1, %o0  — checks TC bit
 *   btst 2, %o0                  — checks ERR bit
 */
#define BPP_DMA_CSR_OFF       0x00
#define BPP_CSR_TC            0x01    /* Terminal Count / transfer done */
#define BPP_CSR_ERR           0x02    /* Error interrupt               */
#define BPP_CSR_INT_MASK      (BPP_CSR_TC | BPP_CSR_ERR)

/* BPP Interrupt Control Register — offset 0x18, 16-bit */
#define BPP_ICR_OFF           0x18

/* Structures shared between kernel and userland */
struct bppmidi_regs_dump {
    unsigned char bytes[BPP_REG_SIZE];
};

struct bppmidi_regop {
    unsigned int offset;
    unsigned int value;
};

#endif /* _BPPMIDI_H */
