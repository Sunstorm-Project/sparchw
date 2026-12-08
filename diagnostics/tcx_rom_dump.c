/*
 * tcx_rom_dump.c — Dump the TCX's FCode ROM (reg 7, 4 KB) via sst_fbctl.
 *
 * Reads the 4 KB ROM and writes raw bytes to stdout.  Use with shell
 * redirection (e.g. tcx_rom_dump > /tmp/tcx_rom.bin).
 *
 * READ ONLY.  4 KB is the OBP-declared responsive size for reg 7, so
 * this is safe (won't panic the kernel like reading past reg 11 did).
 *
 * Big-endian SPARC: ROM bytes are read 32 bits at a time and written
 * out in big-endian byte order so the resulting file is byte-identical
 * to the silicon contents.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/ioctl.h>

#define SST_FBCTL_IOC      ('K' << 8)
#define SST_FBCTL_READ32   (SST_FBCTL_IOC | 1)
#define SST_FBCTL_MAP_REGISTERS  (SST_FBCTL_IOC | 3)

struct sst_fbctl_req {
    unsigned int address;
    unsigned int value;
};

struct sst_fbctl_map_req {
    unsigned int reg_set;
    unsigned int address;
    unsigned int size;
};

#define TCX_ROM_REG_SET   7
#define TCX_ROM_BYTES     0x1000   /* OBP-declared size for reg 7 */

int main(void)
{
    int kva_fd = open("/dev/sst_fbctl", O_RDWR);
    struct sst_fbctl_map_req mr;
    unsigned int kva, off;

    if (kva_fd < 0) { perror("open /dev/sst_fbctl"); return 1; }

    mr.reg_set = TCX_ROM_REG_SET;
    mr.address = 0;
    mr.size    = 0;
    if (ioctl(kva_fd, SST_FBCTL_MAP_REGISTERS, &mr) < 0) {
        fprintf(stderr, "SST_FBCTL_MAP_REGISTERS(7) failed: %s\n", strerror(errno));
        close(kva_fd);
        return 1;
    }
    kva = mr.address;
    fprintf(stderr, "TCX ROM mapped at KVA 0x%08x, dumping %d bytes...\n",
            kva, TCX_ROM_BYTES);

    for (off = 0; off < TCX_ROM_BYTES; off += 4) {
        struct sst_fbctl_req rr;
        unsigned char bytes[4];
        rr.address = kva + off;
        rr.value   = 0;
        if (ioctl(kva_fd, SST_FBCTL_READ32, &rr) < 0) {
            fprintf(stderr, "READ32 at +0x%x failed: %s\n", off, strerror(errno));
            close(kva_fd);
            return 1;
        }
        /* SPARC is big-endian; write bytes MSB-first so the file
         * is the silicon's byte order. */
        bytes[0] = (unsigned char)((rr.value >> 24) & 0xFF);
        bytes[1] = (unsigned char)((rr.value >> 16) & 0xFF);
        bytes[2] = (unsigned char)((rr.value >>  8) & 0xFF);
        bytes[3] = (unsigned char)( rr.value        & 0xFF);
        if (fwrite(bytes, 1, 4, stdout) != 4) {
            fprintf(stderr, "fwrite failed at +0x%x\n", off);
            close(kva_fd);
            return 1;
        }
    }
    fflush(stdout);
    fprintf(stderr, "Done.\n");
    close(kva_fd);
    return 0;
}
