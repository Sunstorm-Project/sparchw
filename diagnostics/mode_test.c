/*
 * mode_test.c — TCX video mode switch test utility
 *
 * Switches the SS4 TCX framebuffer to 640x480@60Hz, draws a test pattern,
 * waits for a keypress, then restores the original mode.
 *
 * Build: sparc-sun-solaris2.7-gcc -o mode_test mode_test.c -lsparc_fb -L. -I.
 * Run:   ./mode_test
 *
 * Part of the Sunstorm Project
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <sys/mman.h>
#include "sparc_fb.h"

static sparc_fb_context ctx;
static int mode_active = 0;

/* Signal handler: restore mode on crash */
static void crash_handler(int sig)
{
    if (mode_active) {
        sparc_fb_restore_mode(&ctx);
        mode_active = 0;
    }
    fprintf(stderr, "\nmode_test: caught signal %d, mode restored\n", sig);
    _exit(1);
}

/* Draw a test pattern at the current resolution */
static void draw_test_pattern(sparc_fb_context *c)
{
    int x, y;
    int width = sparc_fb_fb_width(c);
    int height = sparc_fb_fb_height(c);
    unsigned char *fb = sparc_fb_fb_ptr(c);
    int linebytes = c->fb_linebytes;

    /* Color bars */
    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            unsigned char color;
            int bar = (x * 8) / width;
            switch (bar) {
                case 0: color = 0xFF; break;  /* white */
                case 1: color = 0xE0; break;  /* red */
                case 2: color = 0x1C; break;  /* green */
                case 3: color = 0x03; break;  /* blue */
                case 4: color = 0xFC; break;  /* yellow */
                case 5: color = 0xE3; break;  /* magenta */
                case 6: color = 0x1F; break;  /* cyan */
                default: color = 0x00; break; /* black */
            }
            fb[y * linebytes + x] = color;
        }
    }

    /* Border: white rectangle */
    for (x = 0; x < width; x++) {
        fb[x] = 0xFF;
        fb[(height - 1) * linebytes + x] = 0xFF;
    }
    for (y = 0; y < height; y++) {
        fb[y * linebytes] = 0xFF;
        fb[y * linebytes + width - 1] = 0xFF;
    }

    /* Center crosshair */
    for (x = width / 4; x < width * 3 / 4; x++)
        fb[(height / 2) * linebytes + x] = 0xFF;
    for (y = height / 4; y < height * 3 / 4; y++)
        fb[y * linebytes + width / 2] = 0xFF;
}

int main(int argc, char **argv)
{
    int target_width = 640;
    int target_height = 480;

    printf("mode_test: TCX video mode switch test\n");

    /* Install crash handlers */
    signal(SIGINT, crash_handler);
    signal(SIGTERM, crash_handler);
    signal(SIGSEGV, crash_handler);
    signal(SIGBUS, crash_handler);

    /* Initialize sparc_fb */
    if (sparc_fb_init(&ctx) < 0) {
        fprintf(stderr, "mode_test: sparc_fb_init failed\n");
        return 1;
    }

    printf("mode_test: current mode: %dx%d\n",
           sparc_fb_fb_width(&ctx), sparc_fb_fb_height(&ctx));
    printf("mode_test: have_thc=%d have_dac=%d\n",
           ctx.have_thc, ctx.have_dac);

    /* Probe all known mmap offsets to find which ones the kernel allows */
    {
        unsigned int probe_offsets[] = {
            0x00000000, 0x00200000, 0x00300000, 0x00301000,
            0x01000000, 0x10000000, 0x20000000, 0x28000000,
            0x30000000, 0x38000000, 0x70000000, 0x70002000,
            0x70004000, 0x70010000, 0x70008000, 0x7000a000
        };
        int probe_index;
        printf("mode_test: probing /dev/fb mmap offsets:\n");
        for (probe_index = 0; probe_index < 16; probe_index++) {
            void *probe_ptr = mmap(0, 4096, PROT_READ|PROT_WRITE, MAP_SHARED,
                                   ctx.fb_fd, probe_offsets[probe_index]);
            if (probe_ptr == MAP_FAILED) {
                printf("  0x%08x: FAIL\n", probe_offsets[probe_index]);
            } else {
                unsigned int first_word = *(volatile unsigned int *)probe_ptr;
                printf("  0x%08x: OK (first word = 0x%08x)\n",
                       probe_offsets[probe_index], first_word);
                munmap(probe_ptr, 4096);
            }
        }
    }

    if (!ctx.have_thc || !ctx.have_dac) {
        fprintf(stderr, "mode_test: THC or DAC not available, cannot switch modes\n");
        fprintf(stderr, "mode_test: (THC and DAC probed above — check which offsets work)\n");
        sparc_fb_shutdown(&ctx);
        return 1;
    }

    /* SAFE READ-ONLY PROBE: dump the entire THC mapped page to find registers */
    {
        volatile unsigned int *thc = ctx.thc_base;
        int word_offset;
        printf("\nmode_test: THC page dump (READ ONLY — looking for non-0xffffffff words):\n");
        for (word_offset = 0; word_offset < 1024; word_offset++) {
            unsigned int val = thc[word_offset];
            if (val != 0xffffffff && val != 0x00000000) {
                printf("  [0x%03x] word %d = 0x%08x\n",
                       word_offset * 4, word_offset, val);
            }
        }
        printf("\nmode_test: Also dump at cg6thc.h offsets (0x800-0x818):\n");
        printf("  [0x800] HCHS    = 0x%08x\n", thc[0x800/4]);
        printf("  [0x804] HCHSDVS = 0x%08x\n", thc[0x804/4]);
        printf("  [0x808] HCHD    = 0x%08x\n", thc[0x808/4]);
        printf("  [0x80c] HCVS    = 0x%08x\n", thc[0x80c/4]);
        printf("  [0x810] HCVD    = 0x%08x\n", thc[0x810/4]);
        printf("  [0x814] HCR     = 0x%08x\n", thc[0x814/4]);
        printf("  [0x818] HCMISC  = 0x%08x\n", thc[0x818/4]);

        printf("\nmode_test: Dump at offset 0x000 (in case registers are at page start):\n");
        printf("  [0x000] = 0x%08x\n", thc[0]);
        printf("  [0x004] = 0x%08x\n", thc[1]);
        printf("  [0x008] = 0x%08x\n", thc[2]);
        printf("  [0x00c] = 0x%08x\n", thc[3]);
        printf("  [0x010] = 0x%08x\n", thc[4]);
        printf("  [0x014] = 0x%08x\n", thc[5]);
        printf("  [0x018] = 0x%08x\n", thc[6]);
        printf("  [0x01c] = 0x%08x\n", thc[7]);
    }

    printf("\nmode_test: READ-ONLY probe complete. NOT switching modes.\n");
    printf("mode_test: No writes were performed. Display should be unaffected.\n");
    sparc_fb_shutdown(&ctx);
    return 0;

    /* --- DISABLED: mode switching code below --- */
    printf("\nmode_test: switching to %dx%d...\n", target_width, target_height);

    if (sparc_fb_set_mode(&ctx, target_width, target_height) < 0) {
        fprintf(stderr, "mode_test: sparc_fb_set_mode failed\n");
        sparc_fb_shutdown(&ctx);
        return 1;
    }

    mode_active = 1;
    printf("mode_test: mode switched! Drawing test pattern...\n");

    /* Draw test pattern */
    draw_test_pattern(&ctx);

    /* Set a 3-3-2 palette so colors are visible */
    if (ctx.have_dac) {
        volatile unsigned int *dac = ctx.dac_base;
        int i;
        /* Set address to 0 */
        *(volatile unsigned int *)((char *)dac + 0x00) = 0;
        for (i = 0; i < 256; i++) {
            unsigned int r = ((i >> 5) & 0x07) * 255 / 7;
            unsigned int g = ((i >> 2) & 0x07) * 255 / 7;
            unsigned int b = (i & 0x03) * 255 / 3;
            *(volatile unsigned int *)((char *)dac + 0x04) = r << 24;
            *(volatile unsigned int *)((char *)dac + 0x04) = g << 24;
            *(volatile unsigned int *)((char *)dac + 0x04) = b << 24;
        }
    }

    printf("mode_test: test pattern displayed at %dx%d\n", target_width, target_height);
    printf("mode_test: press ENTER to restore original mode...\n");

    getchar();

    printf("mode_test: restoring original mode...\n");
    sparc_fb_restore_mode(&ctx);
    mode_active = 0;

    printf("mode_test: mode restored to %dx%d\n",
           sparc_fb_fb_width(&ctx), sparc_fb_fb_height(&ctx));

    sparc_fb_shutdown(&ctx);
    return 0;
}
