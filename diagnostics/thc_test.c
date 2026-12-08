/*
 * thc_test.c — Read TCX THC registers via sst_fbctl kernel module.
 * Must run as root (or setuid root) since sst_fbctl requires root.
 *
 * Usage: thc_test
 * Finds TCX THC kva via adb, then reads timing registers via sst_fbctl ioctl.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <stropts.h>
#include "sst_fbctl.h"

static int kva_fd = -1;

static int
kva_read32(unsigned int kva, unsigned int *value)
{
    struct sst_fbctl_req req;
    req.address = kva;
    req.value = 0;
    if (ioctl(kva_fd, SST_FBCTL_READ32, &req) < 0) {
        perror("SST_FBCTL_READ32");
        return -1;
    }
    *value = req.value;
    return 0;
}

static unsigned int
find_thc_kva(void)
{
    FILE *pipe;
    char line[256];
    unsigned long statep_addr = 0;
    unsigned int head_val, inst0_val, thc_val;

    /* Find statep via adb */
    pipe = popen("echo 'statep/X' | adb -k /dev/ksyms /dev/kmem 2>/dev/null", "r");
    if (!pipe) return 0;
    while (fgets(line, sizeof(line), pipe)) {
        char *colon = strchr(line, ':');
        if (colon && strstr(line, "statep")) {
            char *valstr = colon + 1;
            while (*valstr == ' ' || *valstr == '\t') valstr++;
            sscanf(valstr, "%lx", &statep_addr);
        }
    }
    pclose(pipe);

    if (statep_addr == 0) {
        fprintf(stderr, "Cannot find statep\n");
        return 0;
    }
    printf("statep = 0x%lx\n", statep_addr);

    /* Read through kmem (RAM addresses work via read()) */
    {
        int kmem_fd = open("/dev/kmem", O_RDONLY);
        if (kmem_fd < 0) { perror("open /dev/kmem"); return 0; }

        lseek(kmem_fd, (off_t)statep_addr, SEEK_SET);
        read(kmem_fd, &head_val, 4);
        printf("head = 0x%08x\n", head_val);

        lseek(kmem_fd, (off_t)head_val, SEEK_SET);
        read(kmem_fd, &inst0_val, 4);
        printf("inst0 = 0x%08x\n", inst0_val);

        lseek(kmem_fd, (off_t)((unsigned long)inst0_val + 0xa0), SEEK_SET);
        read(kmem_fd, &thc_val, 4);
        printf("THC kva = 0x%08x\n", thc_val);

        close(kmem_fd);
    }

    return thc_val;
}

int main()
{
    unsigned int thc_kva;
    unsigned int val;
    int offsets[] = { 0x800, 0x804, 0x808, 0x80c, 0x810, 0x814, 0x818 };
    const char *names[] = { "HCHS", "HCHSDVS", "HCHD", "HCVS", "HCVD", "HCR", "HCMISC" };
    int reg_index;

    kva_fd = open(SST_FBCTL_DEVICE, O_RDWR);
    if (kva_fd < 0) {
        perror("open " SST_FBCTL_DEVICE);
        return 1;
    }

    thc_kva = find_thc_kva();
    if (thc_kva == 0) {
        close(kva_fd);
        return 1;
    }

    printf("\nTHC registers via sst_fbctl:\n");
    for (reg_index = 0; reg_index < 7; reg_index++) {
        if (kva_read32(thc_kva + offsets[reg_index], &val) == 0) {
            printf("  %-8s [0x%03x] = 0x%08x\n", names[reg_index], offsets[reg_index], val);
        } else {
            printf("  %-8s [0x%03x] = FAILED\n", names[reg_index], offsets[reg_index]);
        }
    }

    close(kva_fd);
    return 0;
}
