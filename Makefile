#
# Makefile for bppmidi — Solaris kernel module + userland tools
#
# Native build (on Solaris 7 with Sun Workshop or GCC):
#   make
#   make userland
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
ULIBS        = -lsocket -lnsl

MODULE       = bppmidi
TEST         = bppmidi_test
DAEMON       = bppmidi_bitbang
SEND         = midi_send
RECV         = midi_recv

.PHONY: all userland clean test install install-userland

all: $(MODULE) $(TEST)

userland: $(DAEMON) $(SEND) $(RECV)

$(MODULE): bppmidi.c bppmidi.h
	$(CC) $(KFLAGS) -c -o bppmidi.o bppmidi.c
	$(LD) -r -o $(MODULE) bppmidi.o

$(TEST): bppmidi_test.c bppmidi.h
	$(CC) $(UFLAGS) -o $(TEST) bppmidi_test.c

$(DAEMON): bppmidi_bitbang.c bppmidi.h
	$(CC) $(UFLAGS) -o $(DAEMON) bppmidi_bitbang.c $(ULIBS)

$(SEND): midi_send.c
	$(CC) $(UFLAGS) -o $(SEND) midi_send.c $(ULIBS)

$(RECV): midi_recv.c
	$(CC) $(UFLAGS) -o $(RECV) midi_recv.c $(ULIBS)

test: $(TEST)
	@echo "Run ./$(TEST) on the target Solaris system as root."

#
# Install targets — run as root on the Solaris target.
#
# After install, load with:
#   add_drv -i '"SUNW,bpp"' bppmidi   (first time)
#   modload /usr/kernel/drv/bppmidi   (subsequent loads)
#
install: $(MODULE) bppmidi.conf
	cp $(MODULE) /usr/kernel/drv/bppmidi
	cp bppmidi.conf /usr/kernel/drv/bppmidi.conf
	@echo "Run 'add_drv -i '\"SUNW,bpp\"' bppmidi' to register the driver."

install-userland: userland
	mkdir -p /opt/sst/bin
	cp $(DAEMON) $(SEND) $(RECV) /opt/sst/bin/
	@echo "Installed $(DAEMON), $(SEND), $(RECV) to /opt/sst/bin/"

clean:
	rm -f bppmidi.o $(MODULE) $(TEST) $(DAEMON) $(SEND) $(RECV)
