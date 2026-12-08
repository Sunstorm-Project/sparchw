/*
 * thc_window_test — standalone harness for THC vertical-only windowing
 * + letterbox detection.  No scummvm dependency.
 *
 * Paints a synthetic source buffer (native_w x native_h, 8-bit indexed)
 * with <top_black> all-zero rows on top, a grayscale gradient + edge
 * markers in the middle, <bot_black> all-zero rows on bottom.  Runs
 * sparc_fb_detect_letterbox() on it (prints detected counts).  Applies
 * sparc_fb_set_window_centered() with active_h = (native_h - top - bot)
 * * scale.  Scales+blits the detected-content rows into VRAM.  Sleeps
 * <seconds> (default 4) so the user can look at the monitor.  Restores
 * the windowing state and exits.
 *
 * Designed to test the centering math + the letterbox detection in
 * isolation from scummvm — every iteration takes ~10s end-to-end vs
 * minutes for a scummvm rebuild.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "sparc_fb.h"

static void usage(const char *prog)
{
    fprintf(stderr,
        "Usage: %s <native_w> <native_h> <scale> <top_black> <bot_black> [<seconds>]\n"
        "\n"
        "  native_w/h : source resolution (e.g. 320 240)\n"
        "  scale      : nearest-neighbor multiplier (e.g. 3)\n"
        "  top_black  : leading all-zero rows in the source (native rows)\n"
        "  bot_black  : trailing all-zero rows in the source (native rows)\n"
        "  seconds    : how long to display before restoring (default 4;\n"
        "               pass 0 to wait for Enter on stdin instead — useful\n"
        "               when you need to fiddle with the LCD's auto-adjust)\n"
        "\n"
        "Examples:\n"
        "  %s 320 240 3 20 20 4   # 320x200-as-240, recovered to 600 active\n"
        "  %s 320 240 3 0  0  4   # full 720, no letterbox\n"
        "  %s 320 200 3 0  0  4   # native 200, scaled to 600\n"
        "  %s 320 240 3 60 60 4   # synthetic deep letterbox (480 active)\n",
        prog, prog, prog, prog, prog);
}

/* 5x7 bitmap font for digits 0-9.  Each row is 5 bits wide; bit 4 is
 * the leftmost column, bit 0 the rightmost. */
static const unsigned char font5x7[10][7] = {
    {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},  /* 0 */
    {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},  /* 1 */
    {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F},  /* 2 */
    {0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E},  /* 3 */
    {0x11, 0x11, 0x11, 0x1F, 0x01, 0x01, 0x01},  /* 4 */
    {0x1F, 0x10, 0x10, 0x1E, 0x01, 0x01, 0x1E},  /* 5 */
    {0x0E, 0x10, 0x10, 0x1E, 0x11, 0x11, 0x0E},  /* 6 */
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},  /* 7 */
    {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E},  /* 8 */
    {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x01, 0x0E},  /* 9 */
};

static void draw_digit(unsigned char *buf, int buf_w, int buf_h, int buf_pitch,
                       int x, int y, int digit, int scale,
                       unsigned char fg, unsigned char bg)
{
    int row, col, dy, dx;
    if (digit < 0 || digit > 9) return;
    for (row = 0; row < 7; row++) {
        unsigned char rowbits = font5x7[digit][row];
        for (col = 0; col < 5; col++) {
            unsigned char pix = (rowbits & (0x10 >> col)) ? fg : bg;
            for (dy = 0; dy < scale; dy++) {
                int py = y + row * scale + dy;
                if (py < 0 || py >= buf_h) continue;
                for (dx = 0; dx < scale; dx++) {
                    int px = x + col * scale + dx;
                    if (px < 0 || px >= buf_w) continue;
                    buf[py * buf_pitch + px] = pix;
                }
            }
        }
    }
}

/* Draw `value` as a base-10 number at (x,y) in `buf`.  Each digit is
 * 5x7 cells * `scale`; characters are spaced one cell apart. */
static void draw_number(unsigned char *buf, int buf_w, int buf_h, int buf_pitch,
                        int x, int y, int value, int scale,
                        unsigned char fg, unsigned char bg)
{
    int digits[12];
    int n = 0, i;
    if (value == 0) {
        digits[n++] = 0;
    } else {
        if (value < 0) value = -value;
        while (value > 0 && n < 12) {
            digits[n++] = value % 10;
            value /= 10;
        }
    }
    for (i = 0; i < n; i++) {
        draw_digit(buf, buf_w, buf_h, buf_pitch,
                   x + i * 6 * scale, y,
                   digits[n - 1 - i], scale, fg, bg);
    }
}

static void paint_synthetic(unsigned char *buf, int w, int h, int top, int bot)
{
    int content_top = top;
    int content_bot = h - bot;
    int content_h   = content_bot - content_top;
    int row;

    if (top > 0)
        memset(buf, 0, (size_t)top * (size_t)w);
    if (bot > 0)
        memset(buf + (size_t)content_bot * (size_t)w, 0,
               (size_t)bot * (size_t)w);

    for (row = content_top; row < content_bot; row++) {
        unsigned char *p = buf + (size_t)row * (size_t)w;
        int local = row - content_top;
        int span  = content_h > 1 ? content_h - 1 : 1;
        unsigned char shade = (unsigned char)(64 + (local * 191) / span);

        /* Every 20th content row is a full-white horizontal stripe so
         * the user can count rows visually and verify the THC isn't
         * dropping/duplicating any on its way to the monitor. */
        if ((local % 20) == 0) shade = 255;

        memset(p, shade, (size_t)w);

        /* Edge + center markers help check horizontal centering. */
        p[0]      = 255;
        p[w / 2]  = 255;
        p[w - 1]  = 255;
    }
}

static void install_grayscale_palette(sparc_fb_context *ctx)
{
    unsigned char palette[256 * 3];
    int i;
    for (i = 0; i < 256; i++) {
        palette[i * 3 + 0] = (unsigned char)i;
        palette[i * 3 + 1] = (unsigned char)i;
        palette[i * 3 + 2] = (unsigned char)i;
    }
    if (sparc_fb_set_palette(ctx, 0, 256, palette) < 0) {
        fprintf(stderr,
                "warning: sparc_fb_set_palette failed; gradient colors "
                "will follow whatever palette the tcx driver has set\n");
    }
}

static void scale_blit(sparc_fb_context *ctx,
                       const unsigned char *src, int src_pitch,
                       int src_top, int src_bot, int src_w,
                       int scale, int fb_offset_x)
{
    int fb_stride       = ctx->fb_linebytes;
    unsigned char *fb   = ctx->fb_memory;
    int sr;

    for (sr = src_top; sr < src_bot; sr++) {
        int dst_native_row    = sr - src_top;
        int dst_fb_row_base   = dst_native_row * scale;
        const unsigned char *src_line =
            src + (size_t)sr * (size_t)src_pitch;
        int dy;
        for (dy = 0; dy < scale; dy++) {
            unsigned char *fb_line =
                fb + (size_t)(dst_fb_row_base + dy) * (size_t)fb_stride
                   + (size_t)fb_offset_x;
            int sx;
            for (sx = 0; sx < src_w; sx++) {
                unsigned char p = src_line[sx];
                int dx;
                for (dx = 0; dx < scale; dx++)
                    fb_line[sx * scale + dx] = p;
            }
        }
    }
}

int main(int argc, char **argv)
{
    sparc_fb_context ctx;
    int native_w, native_h, scale, top_black, bot_black, seconds;
    int det_top = -1, det_bot = -1;
    int active_native_h, active_scaled_h, active_scaled_w, fb_offset_x;
    size_t src_bytes;
    unsigned char *src;

    if (argc < 6 || argc > 7) {
        usage(argv[0]);
        return 1;
    }

    native_w  = atoi(argv[1]);
    native_h  = atoi(argv[2]);
    scale     = atoi(argv[3]);
    top_black = atoi(argv[4]);
    bot_black = atoi(argv[5]);
    seconds   = (argc == 7) ? atoi(argv[6]) : 4;

    if (native_w <= 0 || native_h <= 0 || scale <= 0) {
        usage(argv[0]);
        return 1;
    }
    if (top_black < 0 || bot_black < 0 ||
        top_black + bot_black >= native_h) {
        fprintf(stderr,
                "top + bot must be >= 0 and < native_h (%d)\n", native_h);
        return 1;
    }
    if (seconds < 0) {
        fprintf(stderr, "seconds must be >= 0 (0 = wait for stdin)\n");
        return 1;
    }

    if (sparc_fb_init(&ctx) < 0) {
        fprintf(stderr, "sparc_fb_init failed (need /dev/fb + sst_fbctl)\n");
        return 1;
    }

    printf("fb: %dx%d %d-bit linebytes=%d  thc_kva=%s\n",
           ctx.fb_width, ctx.fb_height, ctx.fb_depth, ctx.fb_linebytes,
           ctx.have_kva ? "yes" : "NO (windowing will fail)");
    printf("requested: native=%dx%d scale=%d top_black=%d bot_black=%d\n",
           native_w, native_h, scale, top_black, bot_black);

    src_bytes = (size_t)native_w * (size_t)native_h;
    src = (unsigned char *)malloc(src_bytes);
    if (!src) {
        fprintf(stderr, "malloc(%lu) failed\n", (unsigned long)src_bytes);
        sparc_fb_shutdown(&ctx);
        return 1;
    }
    paint_synthetic(src, native_w, native_h, top_black, bot_black);

    /* Stamp the requested win_height (= active_native_h * scale) on the
     * source pattern so the user can see, on the monitor, which test
     * iteration is currently showing — including the moment the LCD
     * goes out-of-frequency.  Drawn as a black-on-white badge near the
     * top of the content. */
    {
        int active_h = native_h - top_black - bot_black;
        int win_h_for_label = active_h * scale;
        int pad = 3;
        int char_scale = (native_h >= 240) ? 3 : 2;
        int badge_x = pad;
        int badge_y = top_black + pad;
        int badge_w = (4 * 6 - 1) * char_scale + 2 * pad;
        int badge_h = 7 * char_scale + 2 * pad;
        int yy, xx;
        for (yy = 0; yy < badge_h; yy++) {
            int py = badge_y + yy;
            if (py >= native_h) break;
            for (xx = 0; xx < badge_w; xx++) {
                int px = badge_x + xx;
                if (px >= native_w) break;
                src[py * native_w + px] = 255;
            }
        }
        draw_number(src, native_w, native_h, native_w,
                    badge_x + pad, badge_y + pad,
                    win_h_for_label, char_scale,
                    /*fg*/ 0, /*bg*/ 255);
    }

    sparc_fb_detect_letterbox(src, native_w, native_h, native_w,
                              &det_top, &det_bot);
    printf("detected: top=%d bot=%d  active_native=%d  active_scaled=%d\n",
           det_top, det_bot,
           native_h - det_top - det_bot,
           (native_h - det_top - det_bot) * scale);

    active_native_h = native_h - det_top - det_bot;
    active_scaled_h = active_native_h * scale;
    active_scaled_w = native_w * scale;
    fb_offset_x     = (ctx.fb_width - active_scaled_w) / 2;
    if (fb_offset_x < 0) fb_offset_x = 0;
    printf("blit: scaled=%dx%d  fb_offset_x=%d  win_height=%d\n",
           active_scaled_w, active_scaled_h, fb_offset_x, active_scaled_h);

    install_grayscale_palette(&ctx);

    /* Zero the visible region first — anything left over from a prior
     * test would show through if the new pattern doesn't fully cover. */
    memset(ctx.fb_memory, 0,
           (size_t)ctx.fb_height * (size_t)ctx.fb_linebytes);

    if (sparc_fb_set_window_centered(&ctx, ctx.fb_width,
                                     active_scaled_h) < 0) {
        fprintf(stderr,
                "sparc_fb_set_window_centered failed "
                "(thc_kva=%d, win_active=%d)\n",
                ctx.have_kva, ctx.window_active);
        free(src);
        sparc_fb_shutdown(&ctx);
        return 1;
    }

    scale_blit(&ctx, src, native_w,
               det_top, native_h - det_bot, native_w,
               scale, fb_offset_x);

    if (seconds == 0) {
        /* Interactive: hold the windowed display until the user hits
         * Enter on stdin (Space + Enter both work).  Useful for letting
         * the LCD's auto-adjust settle without a hard timeout. */
        printf("displayed — press Enter to advance / restore.\n");
        fflush(stdout);
        {
            char ignore[16];
            (void)fgets(ignore, sizeof(ignore), stdin);
        }
    } else {
        printf("displayed for %d s — look for: gradient centered, edge "
               "markers visible, no black bar above or below.\n", seconds);
        fflush(stdout);
        sleep(seconds);
    }

    sparc_fb_restore_window(&ctx);
    free(src);
    sparc_fb_shutdown(&ctx);
    printf("restored.\n");
    return 0;
}
