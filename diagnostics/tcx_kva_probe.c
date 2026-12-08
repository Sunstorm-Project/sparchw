/*
 * tcx_kva_probe.c — Probe TCX register sets that the user mmap path
 *                    refuses (reg 5 / DHC / ALT) by going through the
 *                    sst_fbctl kernel module.
 *
 * Each sst_fbctl ioctl on SBus space costs ~5-30 ms (copyin/copyout +
 * SBus register access).  Brute-force scanning 128 KB / 4 = 32 K
 * ioctls would take many minutes.  Strategy:
 *
 *   Phase 1 — coarse stride: read one 16-byte slot per 1 KB.  That's
 *             128 slots over a 128 KB region, ~512 ioctls.  Tells us
 *             whether the region's content is structurally uniform
 *             or whether different "zones" exist.
 *
 *   Phase 2 — only if phase 1 shows multiple distinct slot values,
 *             narrow each transition with bisection (TODO; not in
 *             this version — phase 1 alone is highly informative).
 *
 * READ ONLY.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/fbio.h>

#define SST_FBCTL_IOC          ('K' << 8)
#define SST_FBCTL_READ32       (SST_FBCTL_IOC | 1)
#define SST_FBCTL_MAP_REGISTERS      (SST_FBCTL_IOC | 3)

struct sst_fbctl_req {
    unsigned int address;
    unsigned int value;
};

struct sst_fbctl_map_req {
    unsigned int reg_set;
    unsigned int address;
    unsigned int size;
};

static int kva_fd = -1;

#define SLOT_WORDS 4    /* 16-byte slot */

struct region {
    const char  *name;
    int          reg_set;
    unsigned int total_bytes;
    unsigned int stride_bytes; /* 0 = full scan, else stride */
};

static int kva_read32(unsigned int kva, unsigned int *value)
{
    struct sst_fbctl_req req;
    req.address = kva;
    req.value   = 0;
    if (ioctl(kva_fd, SST_FBCTL_READ32, &req) < 0) return -1;
    *value = req.value;
    return 0;
}

static int kva_map_tcx(int reg_set, unsigned int *kva_out)
{
    struct sst_fbctl_map_req req;
    req.reg_set = (unsigned int)reg_set;
    req.address = 0;
    req.size    = 0;
    if (ioctl(kva_fd, SST_FBCTL_MAP_REGISTERS, &req) < 0) return -1;
    *kva_out = req.address;
    return 0;
}

static int read_slot(unsigned int base, unsigned int offset,
                     unsigned int slot[SLOT_WORDS])
{
    int w;
    for (w = 0; w < SLOT_WORDS; w++)
        if (kva_read32(base + offset + (unsigned int)(w * 4), &slot[w]) < 0)
            return -1;
    return 0;
}

static int slot_eq(const unsigned int *a, const unsigned int *b)
{
    int w;
    for (w = 0; w < SLOT_WORDS; w++)
        if (a[w] != b[w]) return 0;
    return 1;
}

/* Phase 1: strided scan.  Print every distinct slot value with the
 * range of stride-offsets where it appears (run-length compressed). */
static void strided_scan(const char *name, int reg_set,
                         unsigned int start, unsigned int total,
                         unsigned int stride)
{
    unsigned int kva;
    unsigned int n_strides;
    unsigned int *all_slots;   /* SLOT_WORDS per stride */
    unsigned int i;
    int faults = 0;
    unsigned int run_start;

    printf("\n==================================================\n");
    printf("Region %s: SST_FBCTL_MAP_REGISTERS(reg_set=%d), start +0x%x, %u bytes scanned, stride %u bytes\n",
           name, reg_set, start, total, stride);

    if (kva_map_tcx(reg_set, &kva) < 0) {
        printf("  ioctl failed: %s\n", strerror(errno));
        return;
    }
    printf("  kernel mapped at KVA 0x%08x\n", kva);
    if (kva == 0) { printf("  (KVA is zero)\n"); return; }

    n_strides = total / stride;
    all_slots = (unsigned int *)calloc(n_strides * SLOT_WORDS,
                                       sizeof(unsigned int));
    if (!all_slots) { printf("  calloc failed\n"); return; }

    printf("  Reading %u strided slots...\n", n_strides);
    for (i = 0; i < n_strides; i++) {
        unsigned int *slot = &all_slots[i * SLOT_WORDS];
        if (read_slot(kva, start + i * stride, slot) < 0) {
            slot[0] = slot[1] = slot[2] = slot[3] = 0xDEADBEEFu;
            faults++;
        }
    }
    printf("  Done. %d faulting slots.\n", faults);

    /* Run-length compress: consecutive strides with the same slot
     * value collapse into one line. */
    printf("\n  --- distinct slot patterns ---\n");
    run_start = 0;
    for (i = 1; i <= n_strides; i++) {
        int boundary;
        if (i == n_strides) boundary = 1;
        else boundary = !slot_eq(&all_slots[run_start * SLOT_WORDS],
                                 &all_slots[i * SLOT_WORDS]);
        if (boundary) {
            const unsigned int *s = &all_slots[run_start * SLOT_WORDS];
            unsigned int run_len = i - run_start;
            printf("  offsets [+0x%05x..+0x%05x] (%u stride%s): %08x %08x %08x %08x\n",
                   start + run_start * stride,
                   start + (i - 1) * stride,
                   run_len, run_len == 1 ? "" : "s",
                   s[0], s[1], s[2], s[3]);
            run_start = i;
        }
    }

    free(all_slots);
}

int main(int argc, char **argv)
{
    setbuf(stdout, NULL);

    kva_fd = open("/dev/sst_fbctl", O_RDWR);
    if (kva_fd < 0) { perror("open /dev/sst_fbctl"); return 1; }

    printf("TCX kva probe — strided scan (1 slot per stride).\n");

    if (argc >= 5) {
        /* CLI: tcx_kva_probe <reg_set> <start> <bytes> <stride> */
        int reg_set        = atoi(argv[1]);
        unsigned int start = (unsigned int)strtoul(argv[2], NULL, 0);
        unsigned int bytes = (unsigned int)strtoul(argv[3], NULL, 0);
        unsigned int stride= (unsigned int)strtoul(argv[4], NULL, 0);
        char tag[64];
        sprintf(tag, "reg%d (custom)", reg_set);
        strided_scan(tag, reg_set, start, bytes, stride);
    } else {
        /* DHC: scan full 64 KB at 64-byte stride.
         * 64 KB / 64 = 1024 strides × 4 ioctls = 4096 ioctls (~2 minutes).
         * Already-known first 4 KB will repeat, but cheap to confirm. */
        strided_scan("reg10 (DHC, full 64 KB) — 64-byte stride",
                     10, 0x0, 0x10000, 0x40);
    }

    close(kva_fd);
    printf("\nDone. No writes performed.\n");
    return 0;
}
