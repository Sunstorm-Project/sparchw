/*
 * tcx_features_test.c — Validate two TCX-side features before adding
 * them to libsparc_fb:
 *
 *   1. STIP raster ops beyond GXcopy (specifically GXxor=6) — for cheap
 *      cursor blink (draw twice = erase, no save buffer needed).
 *
 *   2. Software control plane VBlank counter at SBus offset 0x7000E000 —
 *      free-running word at +0x00 that increments on every TCX interrupt.
 *      Replaces FBIOVERTICAL ioctl with a register read.
 *
 * Stand-alone — no libsparc_fb dependency. Talks to /dev/fb directly.
 *
 * Usage:
 *   tcx_features_test xor   — draw yellow square, wait 2s, XOR-erase, exit
 *   tcx_features_test vsync — read counter every 100 ms for 1 second
 *
 * No writes to TCX outside the dfb8 framebuffer + STIP aperture.  Safe.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <sys/fbio.h>
#include <sys/time.h>

#define TCX_DFB8_OFFSET      0x00000000u
#define TCX_STIP_OFFSET      0x10000000u
#define TCX_CTRLPLANE_OFFSET 0x7000E000u
#define CTRLPLANE_SIZE       0x1000u

/* Pack a STIP command word with an X11 raster op.
 * Per the existing sparc_fb.c comment + analysis:
 *   bits 31:28 = rop (X11 GX*)
 *   bits 27:24 = mode (0 = 8-bit indexed)
 *   bits 23:0  = color
 * The existing fill path hardcodes rop=3 (GXcopy). */
#define STIP_ROP_GXCOPY  3u
#define STIP_ROP_GXXOR   6u

static inline void store_64(volatile void *addr,
                            unsigned int upper, unsigned int lower)
{
    unsigned int pair[2] __attribute__((aligned(8)));
    pair[0] = upper;
    pair[1] = lower;
    __asm__ __volatile__(
        "ldd [%0], %%f0\n\t"
        "std %%f0, [%1]\n\t"
        : : "r"(pair), "r"(addr) : "f0", "f1", "memory"
    );
}

/* Issue STIP commands to fill a rectangle at the given rop+color.
 * 32 pixels per command, 64-bit aligned at byte offset (y*linebytes+x)*8.
 *
 * Mask convention (MSB-first): bit 31 = first pixel of the 32-pixel
 * chunk, bit 0 = last pixel.  Set = paint; clear = skip.
 *
 *   left-clip of N: clear top N bits (pixels at chunk_x..chunk_x+N-1)
 *   right-clip of N: clear bottom N bits (pixels at chunk_x+(32-N)..chunk_x+31)
 */
static void stip_fill_rect(volatile char *stip, int linebytes,
                           int x, int y, int w, int h,
                           unsigned int rop, unsigned char color)
{
    unsigned int upper = (rop << 28) | color;  /* mode=0 (8bpp) */
    int aligned_x = (x / 32) * 32;
    int end_x = x + w;
    int row, chunk_x;

    for (row = y; row < y + h; row++) {
        for (chunk_x = aligned_x; chunk_x < end_x; chunk_x += 32) {
            unsigned int mask = 0xFFFFFFFFu;
            if (chunk_x < x) {
                int left = x - chunk_x;          /* skip first 'left' pixels */
                mask &= (0xFFFFFFFFu >> left);   /* clear top 'left' bits */
            }
            if (chunk_x + 32 > end_x) {
                int right = (chunk_x + 32) - end_x;  /* skip last 'right' pixels */
                mask &= (0xFFFFFFFFu << right);      /* clear bottom 'right' bits */
            }
            if (mask) {
                int pixel_off = row * linebytes + chunk_x;
                store_64(stip + pixel_off * 8, upper, mask);
            }
        }
    }
}

static int test_xor(int fb_fd, int fb_w, int fb_h, int fb_size)
{
    volatile char *stip;
    int aperture = fb_w * fb_h * 8;

    stip = mmap(NULL, aperture, PROT_READ | PROT_WRITE, MAP_SHARED,
                fb_fd, TCX_STIP_OFFSET);
    if (stip == MAP_FAILED) {
        fprintf(stderr, "STIP mmap failed: %s\n", strerror(errno));
        return 1;
    }
    (void)fb_size;

    printf("Clearing screen to color 0 (GXcopy)...\n");
    stip_fill_rect(stip, fb_w, 0, 0, fb_w, fb_h, STIP_ROP_GXCOPY, 0x00);
    sleep(1);

    printf("Drawing 64x64 rect at (200,200) with GXxor (rop=6) color=0xFE...\n");
    stip_fill_rect(stip, fb_w, 200, 200, 64, 64, STIP_ROP_GXXOR, 0xFE);
    printf("Drawn. Sleep 2s, then XOR same rect to erase.\n");
    sleep(2);
    stip_fill_rect(stip, fb_w, 200, 200, 64, 64, STIP_ROP_GXXOR, 0xFE);
    printf("Erased via second XOR.\n");
    sleep(2);

    stip_fill_rect(stip, fb_w, 0, 0, fb_w, fb_h, STIP_ROP_GXCOPY, 0x00);
    return 0;
}

/* ROP-by-ROP probe: lay out a 4x4 grid of 64x64 squares, one per ROP
 * value 0..15.  Background is filled to a contrasting non-zero color
 * (0xAA) using rop=3 first.  Each grid cell is then drawn with a
 * different rop value and color 0xFE.  Visual inspection shows which
 * rop nibble values produce visible effects on this silicon. */
static int test_rop_grid(int fb_fd, int fb_w, int fb_h, int fb_size)
{
    volatile char *stip;
    int aperture = fb_w * fb_h * 8;
    int rop;
    int cell_w = 64, cell_h = 64;
    /* All coordinates 32-aligned so the rect spans exactly 2 full
     * 32-pixel chunks per row — mask is always 0xFFFFFFFF, no clipping
     * needed.  This isolates ROP behaviour from any mask-edge bug. */
    int grid_x0 = 96, grid_y0 = 96;
    int gap = 32;  /* col pitch = 96, so 4 cols = 96+288 = 384px wide */

    (void)fb_size;
    stip = mmap(NULL, aperture, PROT_READ | PROT_WRITE, MAP_SHARED,
                fb_fd, TCX_STIP_OFFSET);
    if (stip == MAP_FAILED) {
        fprintf(stderr, "STIP mmap failed: %s\n", strerror(errno));
        return 1;
    }

    /* Clear screen to color 0xAA (some mid-palette color, distinct
     * from the rect color 0xFE) using GXcopy. */
    printf("Clearing screen to bg color 0xAA via GXcopy...\n");
    stip_fill_rect(stip, fb_w, 0, 0, fb_w, fb_h, STIP_ROP_GXCOPY, 0xAA);
    sleep(1);

    /* For each ROP 0..15, draw a 64x64 rect with color 0xFE.
     * Cell layout: 4 columns x 4 rows. rop = row*4 + col. */
    printf("Drawing 16 rects, one per rop value 0..15:\n");
    for (rop = 0; rop < 16; rop++) {
        int col = rop & 3;
        int row = rop >> 2;
        int x = grid_x0 + col * (cell_w + gap);
        int y = grid_y0 + row * (cell_h + gap);
        printf("  rop=%2d at (%d, %d)\n", rop, x, y);
        stip_fill_rect(stip, fb_w, x, y, cell_w, cell_h,
                       (unsigned int)rop, 0xFE);
    }

    printf("All 16 rects drawn. Holding for 5 minutes (or kill via ctrl-C).\n");
    printf("Layout (top-left origin):\n");
    printf("    col0   col1   col2   col3\n");
    printf("row0  0      1      2      3\n");
    printf("row1  4      5      6      7\n");
    printf("row2  8      9     10     11\n");
    printf("row3 12     13     14     15\n");
    sleep(300);

    stip_fill_rect(stip, fb_w, 0, 0, fb_w, fb_h, STIP_ROP_GXCOPY, 0x00);
    printf("Restored screen.\n");
    return 0;
}

static int test_vsync(int fb_fd)
{
    volatile unsigned int *ctrlplane;
    unsigned int prev, cur;
    int i;

    ctrlplane = mmap(NULL, CTRLPLANE_SIZE, PROT_READ, MAP_SHARED,
                     fb_fd, TCX_CTRLPLANE_OFFSET);
    if (ctrlplane == (volatile unsigned int *)MAP_FAILED) {
        fprintf(stderr, "control plane mmap failed: %s\n", strerror(errno));
        return 1;
    }

    printf("Software control plane mapped. Reading counter at +0x00 every 100ms:\n");
    prev = ctrlplane[0];
    printf("  t=0    counter=%u\n", prev);
    for (i = 1; i <= 10; i++) {
        usleep(100000);
        cur = ctrlplane[0];
        printf("  t=%dms counter=%u  delta=%u\n", i*100, cur, cur - prev);
        prev = cur;
    }

    /* Compare ioctl FBIOVERTICAL cost to counter polling cost. */
    {
        struct timeval t0, t1;
        unsigned int start, end;
        int rounds = 100;

        gettimeofday(&t0, NULL);
        for (i = 0; i < rounds; i++) ioctl(fb_fd, FBIOVERTICAL, 0);
        gettimeofday(&t1, NULL);
        printf("\n%d FBIOVERTICAL ioctls: %ld us (%ld us/call)\n",
               rounds,
               (t1.tv_sec - t0.tv_sec)*1000000L + (t1.tv_usec - t0.tv_usec),
               ((t1.tv_sec - t0.tv_sec)*1000000L + (t1.tv_usec - t0.tv_usec))/rounds);

        gettimeofday(&t0, NULL);
        start = ctrlplane[0];
        for (i = 0; i < rounds; i++) {
            unsigned int target = start + i + 1;
            while (ctrlplane[0] < target) { /* spin */ }
        }
        end = ctrlplane[0];
        gettimeofday(&t1, NULL);
        printf("%d counter polls (waited for %u ticks): %ld us total\n",
               rounds, end - start,
               (t1.tv_sec - t0.tv_sec)*1000000L + (t1.tv_usec - t0.tv_usec));
    }

    munmap((void *)ctrlplane, CTRLPLANE_SIZE);
    return 0;
}

int main(int argc, char **argv)
{
    int fb_fd;
    struct fbtype fbt;
    int rc;

    setbuf(stdout, NULL);
    if (argc < 2) {
        fprintf(stderr, "usage: %s {xor|vsync}\n", argv[0]);
        return 1;
    }

    fb_fd = open("/dev/fb", O_RDWR);
    if (fb_fd < 0) { perror("open /dev/fb"); return 1; }
    if (ioctl(fb_fd, FBIOGTYPE, &fbt) < 0) { perror("FBIOGTYPE"); return 1; }
    printf("TCX %dx%d %dbpp\n", fbt.fb_width, fbt.fb_height, fbt.fb_depth);

    if (strcmp(argv[1], "xor") == 0)
        rc = test_xor(fb_fd, fbt.fb_width, fbt.fb_height, fbt.fb_size);
    else if (strcmp(argv[1], "vsync") == 0)
        rc = test_vsync(fb_fd);
    else if (strcmp(argv[1], "rops") == 0)
        rc = test_rop_grid(fb_fd, fbt.fb_width, fbt.fb_height, fbt.fb_size);
    else { fprintf(stderr, "unknown subcommand %s\n", argv[1]); rc = 1; }

    close(fb_fd);
    return rc;
}
