/*
 * bppmidi_test — Userland test program for the bppmidi driver.
 *
 * Opens /dev/bppmidi0, dumps all 28 register bytes, and shows
 * the interrupt count.  Useful for probing the bpp hardware state
 * before attaching a MIDI adapter circuit.
 *
 * Build (native on Solaris 7):
 *   cc -o bppmidi_test bppmidi_test.c
 *
 * Build (cross):
 *   sparc-sun-solaris2.7-gcc -o bppmidi_test bppmidi_test.c
 */

#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <string.h>
#include <stdlib.h>

#include "bppmidi.h"

int
main(int argc, char **argv)
{
    int file_descriptor, byte_index;
    struct bppmidi_regs_dump dump;
    struct bppmidi_regop regop;

    file_descriptor = open("/dev/bppmidi0", O_RDWR);
    if (file_descriptor < 0) {
        perror("open /dev/bppmidi0");
        return (1);
    }

    if (ioctl(file_descriptor, BPPMIDI_IOC_GETREGS, &dump) < 0) {
        perror("GETREGS");
        return (1);
    }

    printf("bpp register dump (%d bytes):\n", BPP_REG_SIZE);
    for (byte_index = 0; byte_index < BPP_REG_SIZE; byte_index++) {
        if ((byte_index & 7) == 0)
            printf("  %02x: ", byte_index);
        printf("%02x ", dump.bytes[byte_index]);
        if ((byte_index & 7) == 7)
            printf("\n");
    }
    /* flush partial line if register count isn't a multiple of 8 */
    if ((BPP_REG_SIZE & 7) != 0)
        printf("\n");

    memset(&regop, 0, sizeof (regop));
    if (ioctl(file_descriptor, BPPMIDI_IOC_GETINTR, &regop) == 0)
        printf("interrupts: %u\n", regop.value);

    close(file_descriptor);
    return (0);
}
