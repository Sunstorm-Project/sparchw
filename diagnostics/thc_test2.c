/*
 * thc_test2.c — Atomic THC register test with RESET pulse.
 * Changes hde, pulses HCMISC RESET, waits, restores.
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
static unsigned int saved_hde = 0;
static unsigned int saved_hcmisc = 0;
static int changed = 0;

static int kva_read32(unsigned int kva, unsigned int *value) {
    struct sst_fbctl_req req;
    req.address = kva; req.value = 0;
    if (ioctl(kva_fd, SST_FBCTL_READ32, &req) < 0) return -1;
    *value = req.value; return 0;
}
static int kva_write32(unsigned int kva, unsigned int value) {
    struct sst_fbctl_req req;
    req.address = kva; req.value = value;
    if (ioctl(kva_fd, SST_FBCTL_WRITE32, &req) < 0) return -1;
    return 0;
}

static unsigned int saved_vde_global = 0;
static unsigned int saved_hds_global = 0;

static void restore(void) {
    if (!changed) return;
    printf("Restoring...\n");
    kva_write32(thc_kva + 0x818, (saved_hcmisc & ~0x0420) | 0x0010);  /* disable int + blank */
    usleep(50000);
    kva_write32(thc_kva + 0x0a8, saved_hds_global);
    kva_write32(thc_kva + 0x0ac, saved_hde);
    kva_write32(thc_kva + 0x0cc, saved_vde_global);
    kva_write32(thc_kva + 0x818, saved_hcmisc | 0x1000);  /* pulse RESET */
    usleep(50000);
    kva_write32(thc_kva + 0x818, saved_hcmisc);  /* restore HCMISC fully */
    changed = 0;
    printf("Restored hds=%u, hde=%u, vde=%u\n", saved_hds_global, saved_hde, saved_vde_global);
}

static void sighandler(int sig) { restore(); _exit(0); }

static unsigned int find_thc_kva(void) {
    FILE *pipe; char line[256]; unsigned long sa=0; unsigned int h,i,t; int fd;
    pipe = popen("echo 'statep/X' | adb -k /dev/ksyms /dev/kmem 2>/dev/null", "r");
    if (!pipe) return 0;
    while (fgets(line, sizeof(line), pipe)) {
        char *c=strchr(line,':');
        if(c&&strstr(line,"statep")){char *v=c+1;while(*v==' ')v++;sscanf(v,"%lx",&sa);}
    }
    pclose(pipe); if(!sa)return 0;
    fd=open("/dev/kmem",O_RDONLY); if(fd<0)return 0;
    lseek(fd,(off_t)sa,SEEK_SET); read(fd,&h,4);
    lseek(fd,(off_t)h,SEEK_SET); read(fd,&i,4);
    lseek(fd,(off_t)((unsigned long)i+0xa0),SEEK_SET); read(fd,&t,4);
    close(fd); return t;
}

int main(int argc, char **argv) {
    unsigned int new_hde;
    int wait_secs = 5;

    signal(SIGINT, sighandler);
    signal(SIGTERM, sighandler);

    kva_fd = open(SST_FBCTL_DEVICE, O_RDWR);
    if (kva_fd < 0) { perror("open sst_fbctl"); return 1; }

    thc_kva = find_thc_kva();
    if (!thc_kva) { printf("No THC\n"); return 1; }

    unsigned int saved_vde = 0;

    kva_read32(thc_kva + 0x0ac, &saved_hde);
    kva_read32(thc_kva + 0x0a8, &saved_hds_global);
    kva_read32(thc_kva + 0x0cc, &saved_vde);
    saved_vde_global = saved_vde;
    kva_read32(thc_kva + 0x818, &saved_hcmisc);

    printf("THC kva=0x%x\n", thc_kva);
    printf("  hde=%u (visible H = %u * 4 = %u px)\n", saved_hde, saved_hde - 93, (saved_hde - 93) * 4);
    printf("  vde=%u (visible V = %u lines)\n", saved_vde, saved_vde - 36);
    printf("  HCMISC=0x%x\n", saved_hcmisc);

    /* Shrink to 640x480 display area:
     * hde = hds + 640/4 = 93 + 160 = 253
     * vde = vds + 480   = 36 + 480 = 516 */
    new_hde = 253;
    printf("\nShrinking to 640x480 (hde=%u, vde=%u)...\n", new_hde, 516);

    /* Step 1: Disable vblank interrupt + blank video.
     * The stock tcx driver may re-write timing registers in its
     * interrupt handler. Disable interrupts first.
     * INTEN = bit 5 (0x0020), INT = bit 4 (0x0010) */
    kva_write32(thc_kva + 0x818, (saved_hcmisc & ~0x0420) | 0x0010);  /* clear INTEN, clear INT, blank */
    usleep(50000);

    /* Step 2: Try different registers to see which ones visibly affect display.
     * Change hds (display start) from 93 to 200 — should shift image right. */
    printf("Also changing hds from 93 to 200 (shift right)\n");
    kva_write32(thc_kva + 0x0a8, 200);  /* hds */
    kva_write32(thc_kva + 0x0ac, new_hde);  /* hde */
    changed = 1;

    /* Step 3: Pulse RESET to latch */
    kva_write32(thc_kva + 0x818, ((saved_hcmisc & ~0x0420) | 0x1010));
    usleep(50000);

    /* Step 4: Unblank — keep interrupts disabled */
    kva_write32(thc_kva + 0x818, (saved_hcmisc & ~0x0020) | 0x0010);

    printf("Holding for 15 seconds — look at the display!\n");
    printf("(Ctrl+C to restore immediately)\n");
    sleep(15);

    restore();
    close(kva_fd);
    return 0;
}
