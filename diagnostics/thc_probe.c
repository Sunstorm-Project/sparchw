/*
 * thc_probe.c — Dump all non-zero words from THC mapped region via sst_fbctl.
 * READ ONLY — no writes. Safe to run.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <stropts.h>
#include "sst_fbctl.h"

static int kva_fd = -1;

static int kva_read32(unsigned int kva, unsigned int *value) {
    struct sst_fbctl_req req;
    req.address = kva;
    req.value = 0;
    if (ioctl(kva_fd, SST_FBCTL_READ32, &req) < 0) return -1;
    *value = req.value;
    return 0;
}

static unsigned int find_thc_kva(void) {
    FILE *pipe;
    char line[256];
    unsigned long statep_addr = 0;
    unsigned int head_val, inst0_val, thc_val;
    int kmem_fd;

    pipe = popen("echo 'statep/X' | adb -k /dev/ksyms /dev/kmem 2>/dev/null", "r");
    if (!pipe) return 0;
    while (fgets(line, sizeof(line), pipe)) {
        char *colon = strchr(line, ':');
        if (colon && strstr(line, "statep")) {
            char *v = colon + 1;
            while (*v == ' ' || *v == '\t') v++;
            sscanf(v, "%lx", &statep_addr);
        }
    }
    pclose(pipe);
    if (!statep_addr) return 0;

    kmem_fd = open("/dev/kmem", O_RDONLY);
    if (kmem_fd < 0) return 0;
    lseek(kmem_fd, (off_t)statep_addr, SEEK_SET);
    read(kmem_fd, &head_val, 4);
    lseek(kmem_fd, (off_t)head_val, SEEK_SET);
    read(kmem_fd, &inst0_val, 4);
    lseek(kmem_fd, (off_t)((unsigned long)inst0_val + 0xa0), SEEK_SET);
    read(kmem_fd, &thc_val, 4);
    close(kmem_fd);
    return thc_val;
}

int main() {
    unsigned int thc_kva, val;
    int offset;

    kva_fd = open(SST_FBCTL_DEVICE, O_RDWR);
    if (kva_fd < 0) { perror("open sst_fbctl"); return 1; }

    thc_kva = find_thc_kva();
    if (!thc_kva) { printf("Cannot find THC\n"); close(kva_fd); return 1; }
    printf("THC kva = 0x%08x\n\n", thc_kva);

    printf("Full THC page scan (non-zero words only):\n");
    for (offset = 0; offset < 0x1000; offset += 4) {
        if (kva_read32(thc_kva + offset, &val) == 0) {
            if (val != 0)
                printf("  [0x%03x] = 0x%08x\n", offset, val);
        }
    }

    printf("\nDone. No writes performed.\n");
    close(kva_fd);
    return 0;
}
