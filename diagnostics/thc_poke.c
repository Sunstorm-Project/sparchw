/*
 * thc_poke.c — Minimal THC register test.
 * Changes ONE register, waits, restores.
 * Tests if THC writes actually take effect.
 *
 * Usage: thc_poke <offset> <value> [seconds]
 * Example: thc_poke 0x0cc 500 3    (change vde from 936 to 500 for 3 seconds)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <stropts.h>
#include "sst_fbctl.h"

static int kva_fd = -1;
static unsigned int thc_kva = 0;
static int poke_offset = 0;
static unsigned int saved_value = 0;
static int poked = 0;

static int kva_read32(unsigned int kva, unsigned int *value) {
    struct sst_fbctl_req req;
    req.address = kva; req.value = 0;
    if (ioctl(kva_fd, SST_FBCTL_READ32, &req) < 0) return -1;
    *value = req.value;
    return 0;
}

static int kva_write32(unsigned int kva, unsigned int value) {
    struct sst_fbctl_req req;
    req.address = kva; req.value = value;
    if (ioctl(kva_fd, SST_FBCTL_WRITE32, &req) < 0) return -1;
    return 0;
}

static void restore(void) {
    if (poked && thc_kva && kva_fd >= 0) {
        kva_write32(thc_kva + poke_offset, saved_value);
        printf("Restored [0x%03x] = 0x%08x\n", poke_offset, saved_value);
        poked = 0;
    }
}

static void sighandler(int sig) {
    restore();
    _exit(1);
}

static unsigned int find_thc_kva(void) {
    FILE *pipe; char line[256];
    unsigned long statep_addr = 0;
    unsigned int h, i, t; int fd;
    pipe = popen("echo 'statep/X' | adb -k /dev/ksyms /dev/kmem 2>/dev/null", "r");
    if (!pipe) return 0;
    while (fgets(line, sizeof(line), pipe)) {
        char *c = strchr(line, ':');
        if (c && strstr(line, "statep")) { char *v=c+1; while(*v==' ')v++; sscanf(v,"%lx",&statep_addr); }
    }
    pclose(pipe);
    if (!statep_addr) return 0;
    fd = open("/dev/kmem", O_RDONLY);
    if (fd < 0) return 0;
    lseek(fd, (off_t)statep_addr, SEEK_SET); read(fd, &h, 4);
    lseek(fd, (off_t)h, SEEK_SET); read(fd, &i, 4);
    lseek(fd, (off_t)((unsigned long)i + 0xa0), SEEK_SET); read(fd, &t, 4);
    close(fd);
    return t;
}

int main(int argc, char **argv) {
    unsigned int new_value;
    int wait_secs = 3;
    unsigned int readback;

    if (argc < 3) {
        printf("Usage: thc_poke <offset> <value> [seconds]\n");
        printf("Example: thc_poke 0x0cc 500 3\n");
        return 1;
    }

    poke_offset = (int)strtol(argv[1], NULL, 0);
    new_value = (unsigned int)strtoul(argv[2], NULL, 0);
    if (argc > 3) wait_secs = atoi(argv[3]);
    if (wait_secs < 1) wait_secs = 1;
    if (wait_secs > 15) wait_secs = 15;

    signal(SIGINT, sighandler);
    signal(SIGTERM, sighandler);

    kva_fd = open(SST_FBCTL_DEVICE, O_RDWR);
    if (kva_fd < 0) { perror("open sst_fbctl"); return 1; }

    thc_kva = find_thc_kva();
    if (!thc_kva) { printf("Cannot find THC\n"); close(kva_fd); return 1; }

    /* Save current value */
    if (kva_read32(thc_kva + poke_offset, &saved_value) < 0) {
        printf("Cannot read [0x%03x]\n", poke_offset);
        close(kva_fd); return 1;
    }

    printf("THC kva = 0x%08x\n", thc_kva);
    printf("Current [0x%03x] = 0x%08x (%u)\n", poke_offset, saved_value, saved_value);
    printf("Writing [0x%03x] = 0x%08x (%u)\n", poke_offset, new_value, new_value);

    /* Write new value */
    kva_write32(thc_kva + poke_offset, new_value);
    poked = 1;

    /* Read back to verify */
    kva_read32(thc_kva + poke_offset, &readback);
    printf("Readback [0x%03x] = 0x%08x (%u)\n", poke_offset, readback, readback);

    if (readback != new_value) {
        printf("WARNING: readback != written value! Register may be read-only.\n");
    }

    printf("Waiting %d seconds... (Ctrl+C to restore immediately)\n", wait_secs);
    sleep(wait_secs);

    restore();
    close(kva_fd);
    return 0;
}
