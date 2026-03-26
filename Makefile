#
# Makefile for bppmidi — Solaris 7 kernel module + userland test
#
# Native build (on Solaris 7 with Sun Workshop or GCC):
#   make
#   make test
#
# Cross build (from the Sunstorm toolchain container):
#   make CROSS=sparc-sun-solaris2.7- \
#        KFLAGS="--sysroot=/opt/sysroot-build"
#

CROSS       ?=
CC           = $(CROSS)cc
LD           = $(CROSS)ld

# Kernel module flags — position-independent, no libc
KFLAGS      += -D_KERNEL -DSVR4 -DSOL2 -DSUNOS -DSPARC
KFLAGS      += -mcpu=v8 -O2 -ffreestanding -fno-builtin
KFLAGS      += -I/usr/include

# Userland flags
UFLAGS       = -O2

MODULE       = bppmidi
TEST         = bppmidi_test

.PHONY: all clean test install

all: $(MODULE) $(TEST)

$(MODULE): bppmidi.c bppmidi.h
	$(CC) $(KFLAGS) -c -o bppmidi.o bppmidi.c
	$(LD) -r -o $(MODULE) bppmidi.o

$(TEST): bppmidi_test.c bppmidi.h
	$(CC) $(UFLAGS) -o $(TEST) bppmidi_test.c

test: $(TEST)
	@echo "Run ./$(TEST) on the target Solaris system as root."

#
# Install targets — run as root on the Solaris 7 target.
#
# After install, load with:
#   add_drv bppmidi          (first time)
#   modload /usr/kernel/drv/bppmidi   (subsequent loads)
#
install: $(MODULE) bppmidi.conf
	cp $(MODULE) /usr/kernel/drv/bppmidi
	cp bppmidi.conf /usr/kernel/drv/bppmidi.conf
	@echo "Run 'add_drv bppmidi' to register the driver."

clean:
	rm -f bppmidi.o $(MODULE) $(TEST)
