/*
 * thc_switch.c — TCX mode switch test via sst_fbctl.
 *
 * Saves current THC timing, writes 640x480 timing, waits, restores.
 * READ the current values first and verify they're sane before proceeding.
 *
 * Usage: thc_switch [seconds]   (default 5 seconds, then auto-restore)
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

/* Saved register values for restore */
static unsigned int saved_regs[16];
static int saved_offsets[] = {
    0x09c, 0x0a0, 0x0a4, 0x0a8, 0x0ac, 0x0b0,  /* horizontal */
    0x0c0, 0x0c4, 0x0c8, 0x0cc,                  /* vertical */
    0x818                                          /* HCMISC */
};
#define NUM_SAVED_REGS 11
static int mode_switched = 0;

static int kva_read32(unsigned int kva, unsigned int *value) {
    struct sst_fbctl_req req;
    req.address = kva;
    req.value = 0;
    if (ioctl(kva_fd, SST_FBCTL_READ32, &req) < 0) { perror("read32"); return -1; }
    *value = req.value;
    return 0;
}

static int kva_write32(unsigned int kva, unsigned int value) {
    struct sst_fbctl_req req;
    req.address = kva;
    req.value = value;
    if (ioctl(kva_fd, SST_FBCTL_WRITE32, &req) < 0) { perror("write32"); return -1; }
    return 0;
}

static void restore_mode(void) {
    int reg_index;
    if (!mode_switched || !thc_kva || kva_fd < 0) return;

    printf("Restoring saved timing...\n");
    for (reg_index = 0; reg_index < NUM_SAVED_REGS; reg_index++) {
        kva_write32(thc_kva + saved_offsets[reg_index], saved_regs[reg_index]);
        printf("  [0x%03x] = 0x%08x\n", saved_offsets[reg_index], saved_regs[reg_index]);
    }
    mode_switched = 0;
    printf("Restored.\n");
}

static void signal_handler(int sig) {
    printf("\nCaught signal %d, restoring...\n", sig);
    restore_mode();
    _exit(1);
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

int main(int argc, char **argv) {
    int wait_seconds = 5;
    int reg_index;
    unsigned int val;
    int all_sane;

    if (argc > 1) wait_seconds = atoi(argv[1]);
    if (wait_seconds < 1) wait_seconds = 1;
    if (wait_seconds > 30) wait_seconds = 30;

    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);

    kva_fd = open(SST_FBCTL_DEVICE, O_RDWR);
    if (kva_fd < 0) { perror("open sst_fbctl"); return 1; }

    thc_kva = find_thc_kva();
    if (!thc_kva) { printf("Cannot find THC\n"); close(kva_fd); return 1; }
    printf("THC kva = 0x%08x\n", thc_kva);

    /* Step 1: Read and save current timing */
    printf("\nSaving current timing:\n");
    all_sane = 1;
    for (reg_index = 0; reg_index < NUM_SAVED_REGS; reg_index++) {
        if (kva_read32(thc_kva + saved_offsets[reg_index], &saved_regs[reg_index]) < 0) {
            printf("  FAILED to read [0x%03x]\n", saved_offsets[reg_index]);
            close(kva_fd);
            return 1;
        }
        printf("  [0x%03x] = 0x%08x\n", saved_offsets[reg_index], saved_regs[reg_index]);

        /* Sanity: HCMISC should have VIDEO bit set */
        if (saved_offsets[reg_index] == 0x818 && saved_regs[reg_index] == 0) {
            printf("  WARNING: HCMISC is 0 — bad read!\n");
            all_sane = 0;
        }
        /* Sanity: vde (0x0cc) should be > 400 for any reasonable mode */
        if (saved_offsets[reg_index] == 0x0cc && saved_regs[reg_index] < 400) {
            printf("  WARNING: VDE too small — bad read!\n");
            all_sane = 0;
        }
    }

    if (!all_sane) {
        printf("\nSanity check FAILED — aborting, no writes performed.\n");
        close(kva_fd);
        return 1;
    }

    /* Step 2: Compute 640x480@60 VESA timing.
     *
     * Current 1152x900 register interpretation (horizontal in 4-pixel units):
     *   0x09c: htotal-1 in 4px units? = 653 → htotal = 654*4 = 2616?
     *          No, that's too big. Maybe raw pixel count / 4.
     *
     * Actually, looking at the vertical: vde=936, vds=36, visible=900.
     * For horizontal: hde=371, hds=93, visible=371-93=278.
     * 278 * 4 = 1112... not 1152. But 278*4 + 40 = 1152? Off by some.
     *
     * Let me try a proportional approach instead of absolute values.
     * Scale the current 1152x900 timing to 640x480.
     *
     * Horizontal scale: 640/1152 = 0.556
     * Vertical scale: 480/900 = 0.533
     *
     * But this won't give correct sync — we need VESA standard timing.
     *
     * VESA 640x480@60: htotal=800, vtotal=525
     *   H: 640 active, 16 FP, 96 sync, 48 BP
     *   V: 480 active, 10 FP, 2 sync, 33 BP
     *
     * If horizontal is in 4-pixel units:
     *   htotal = 800/4 = 200
     *   hsync_start = (640+16)/4 = 164
     *   hsync_end = (640+16+96)/4 = 188
     *   hdisp_start = (640+16+96+48)/4 = 200 → 0 (wraps)
     *   hdisp_end = 640/4 = 160
     *
     * Map to our register offsets based on 1152x900 pattern:
     *   Current 1152x900:
     *     0x09c = 653  (htotal related?)
     *     0x0a0 = 5    (hsync start)
     *     0x0a4 = 21   (hsync end, pulse=16 units)
     *     0x0a8 = 93   (display start / back porch end)
     *     0x0ac = 371  (display end)
     *     0x0b0 = 381  (front porch end / htotal?)
     *
     * For 1152x900: visible=371-93=278 units, 278*4=1112.
     * Actual 1152 pixels. 1152/4=288. So the units aren't pure 4-pixel.
     * Maybe: visible = hde - hds = 371-93 = 278, and 278+10=288 (off by one somewhere).
     *
     * Let me try direct: set registers to VESA values mapped to this layout.
     *
     * For 640x480 (htotal=800 pixels, vtotal=525 lines):
     *   If units are 4px: htotal=200, visible=160
     *   hsync pulse = 96/4 = 24 units
     *   hbp = 48/4 = 12 units
     *   hfp = 16/4 = 4 units
     *
     *   hds (display start) = hsync_pulse + hbp = 24+12 = 36
     *   hde (display end) = hds + visible = 36+160 = 196
     *   hsync_start = 0 or 1
     *   hsync_end = hsync_pulse = 24
     *   htotal-ish = 200
     *
     * Vertical (units = scanlines):
     *   vds = vsync + vbp = 2+33 = 35
     *   vde = vds + 480 = 515
     *   vsync_start = 0 or 1
     *   vsync_end = 2
     */

    printf("\nWriting 640x480@60 VESA timing...\n");

    /* Blank video first */
    val = saved_regs[10];  /* HCMISC */
    kva_write32(thc_kva + 0x818, val & ~0x0400);  /* clear VIDEO bit */
    mode_switched = 1;

    /* Write horizontal timing (tentative — based on pattern analysis) */
    kva_write32(thc_kva + 0x09c, 200);    /* htotal-ish (800/4) */
    kva_write32(thc_kva + 0x0a0, 1);      /* hsync start */
    kva_write32(thc_kva + 0x0a4, 25);     /* hsync end (24 units pulse) */
    kva_write32(thc_kva + 0x0a8, 37);     /* display start (sync+bp) */
    kva_write32(thc_kva + 0x0ac, 197);    /* display end (37+160) */
    kva_write32(thc_kva + 0x0b0, 200);    /* htotal / front porch end */

    /* Write vertical timing */
    kva_write32(thc_kva + 0x0c0, 1);      /* vsync start */
    kva_write32(thc_kva + 0x0c4, 3);      /* vsync end (2 line pulse) */
    kva_write32(thc_kva + 0x0c8, 36);     /* display start (sync+bp) */
    kva_write32(thc_kva + 0x0cc, 516);    /* display end (36+480) */

    /* Re-enable video */
    kva_write32(thc_kva + 0x818, val | 0x0400);

    printf("Mode written. Waiting %d seconds...\n", wait_seconds);
    printf("(Ctrl+C or kill to restore immediately)\n");

    sleep(wait_seconds);

    /* Step 3: Restore */
    restore_mode();

    close(kva_fd);
    return 0;
}
