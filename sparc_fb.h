/*
 * sparc_fb.h — Optimized rendering for SPARCstation 4
 *
 * Hardware-tuned blit, fill, and copy routines for MicroSPARC-II + TCX.
 * Supports three rendering modes:
 *
 *   1. Raw framebuffer (/dev/fb mmap, no X) — fastest, full screen only
 *   2. DGA windowed (X running, direct FB write via DGA grab) — fast
 *   3. XShm (X11 shared memory, fallback) — standard
 *
 * All modes use ldd/std 64-bit transfers and TCX STIP/BLIT where available.
 *
 * Performance (SS4, 110MHz MicroSPARC-II, 8-bit TCX, 640x400):
 *
 *   Mode               | Full redraw | Dirty rect (128x96) | Fill
 *   -------------------|-------------|---------------------|--------
 *   Raw FB + ldd/std   | 103 fps     | 350+ fps            | 240 fps (STIP)
 *   DGA windowed       | 87 fps      | ~290 fps            | 240 fps (STIP)
 *   XShm               | 42 fps      | ~135 fps            | n/a
 *
 * Quick start — raw framebuffer (no X):
 *
 *   sparc_fb_context ctx;
 *   sparc_fb_init(&ctx);
 *   sparc_fb_ram_to_fb(&ctx, x, y, pixels, pitch, w, h);
 *   sparc_fb_fill_rect(&ctx, x, y, w, h, color);
 *   sparc_fb_shutdown(&ctx);
 *
 * Quick start — X11 window (DGA or XShm auto-selected):
 *
 *   sparc_fb_context ctx;
 *   sparc_fb_init(&ctx);
 *   sparc_fb_attach_window(&ctx, display, window);  // grabs DGA if possible
 *   sparc_fb_window_put(&ctx, pixels, pitch, w, h); // blits to window
 *   sparc_fb_detach_window(&ctx);
 *   sparc_fb_shutdown(&ctx);
 *
 * Part of the Sunstorm Project — https://github.com/Sunstorm-Project
 */
#ifndef SPARC_FB_H
#define SPARC_FB_H

#include <sys/types.h>

/* Forward-declare X11 types to avoid requiring Xlib.h in every consumer.
 * Users who call window functions must include <X11/Xlib.h> themselves. */
#ifndef _XLIB_H_
typedef struct _XDisplay Display;
typedef unsigned long Window;
#endif

/* Forward-declare DGA types (must match dga/dga.h if both are included) */
#ifndef _DGA_H
typedef unsigned long Dga_token;
typedef struct dga_window *Dga_window;
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SPARC_FB_MODE_NONE = 0,
    SPARC_FB_MODE_RAW_FB,    /* Direct /dev/fb mmap, no X */
    SPARC_FB_MODE_DGA,       /* X running, DGA window grab */
    SPARC_FB_MODE_XSHM       /* X running, XShmPutImage fallback */
} sparc_fb_mode;

typedef struct {
    /* Framebuffer (always available after init) */
    int fb_fd;
    unsigned char *fb_memory;
    int fb_width;
    int fb_height;
    int fb_depth;
    int fb_linebytes;
    int fb_size;

    /* TCX hardware engines */
    volatile char *stip_base;
    int have_stip;
    volatile char *blit_base;
    int have_blit;

    /* TCX THC (Timing & Hardware Control) — cursor + timing.
     * NOTE: THC mmap via /dev/fb returns 0xFFFFFFFF on 8-bit TCX (Sun blocks
     * it in the driver's mmap callback).  For timing register access we use
     * the sst_fbctl kernel module which does ioctl-based read/write of kernel
     * virtual addresses.  The thc_base mmap is kept for hardware cursor
     * registers which ARE accessible via mmap. */
    volatile unsigned int *thc_base;
    int have_thc;

    /* sst_fbctl: kernel virtual address access for THC timing registers */
    int kva_fd;              /* fd to /devices/pseudo/sst_fbctl@0:sst_fbctl */
    unsigned int thc_kva;    /* THC kernel virtual address (from softstate) */
    int have_kva;            /* 1 if kva_fd and thc_kva are valid */

    /* TCX BT458 DAC — palette + ICS2572 clock access */
    volatile unsigned int *dac_base;
    int have_dac;

    /* TCX software control plane page (SBus 0x7000E000, 4 KB).
     * The kernel tcx driver allocates this page in kmem and increments
     * a counter at +0x00 on every TCX interrupt (fires ~10× per VBlank
     * — counts cursor-update / cmap-update / VBlank events together).
     * Mapping this page from a process while Xsun is also using it has
     * caused kernel panics on real SS-4. **Caller must ensure no X
     * server is running before sparc_fb_init() is called** for this
     * mapping to be safe. Documented in HARDWARE_PROBING.md. */
    volatile unsigned int *ctrlplane_page;
    unsigned int ctrlplane_ticks_per_vsync;  /* calibrated during init; 0 = unavailable */
    int have_ctrlplane;

    /* Saved video mode state for restore */
    unsigned int saved_thc_regs[11];    /* THC timing registers at 0x09c-0x0cc + 0x818 */
    int saved_ics_nprog;                /* ICS2572 N_prog for restore */
    int saved_ics_dselect;             /* ICS2572 D_select for restore */
    int saved_fb_width;
    int saved_fb_height;
    int saved_fb_linebytes;
    int mode_switched;

    /* THC windowing state (separate from mode-switch state) */
    unsigned int saved_window_hds;
    unsigned int saved_window_hde;
    unsigned int saved_window_vds;
    unsigned int saved_window_vde;
    unsigned int saved_window_hcmisc;
    int window_active;
    /* When window_active, callers should write game pixels at:
     *   VRAM[ (window_offset_y + game_y) * fb_linebytes
     *         + window_offset_x + game_x ]
     * window_visible_width / window_visible_height are the windowed
     * dimensions. fb_width/fb_linebytes stay at their original full
     * values so VRAM stride is unchanged. */
    int window_offset_x;            /* pixels into each scanline */
    int window_offset_y;            /* scanlines into VRAM */
    int window_visible_width;       /* pixels */
    int window_visible_height;      /* lines */

    /* X11 window attachment */
    sparc_fb_mode window_mode;
    Display *x_display;
    Window x_window;

    /* DGA state (when window_mode == SPARC_FB_MODE_DGA) */
    Dga_token dga_token;
    Dga_window dga_window;

    /* XShm state (when window_mode == SPARC_FB_MODE_XSHM) */
    void *shm_image;       /* XImage* */
    void *shm_info;        /* XShmSegmentInfo* */
    void *x_gc;            /* GC */
    int shm_width;
    int shm_height;
} sparc_fb_context;

/* ================================================================
 * Lifecycle
 * ================================================================ */

/*
 * Initialize: opens /dev/fb, mmaps framebuffer + TCX STIP/BLIT.
 * Returns 0 on success, -1 on failure.
 */
int sparc_fb_init(sparc_fb_context *ctx);

/*
 * Shutdown: unmaps everything, closes /dev/fb, detaches window.
 */
void sparc_fb_shutdown(sparc_fb_context *ctx);

/* ================================================================
 * Raw framebuffer operations (no X required)
 * ================================================================ */

/*
 * RAM → framebuffer copy using ldd/std (1.4x faster than memcpy).
 * src should be 8-byte aligned for best performance.
 */
void sparc_fb_ram_to_fb(sparc_fb_context *ctx,
                        int dest_x, int dest_y,
                        const unsigned char *src, int src_pitch,
                        int width, int height);

/*
 * Fill rectangle on framebuffer.
 * Uses TCX STIP engine if available (3-4x faster).
 */
void sparc_fb_fill_rect(sparc_fb_context *ctx,
                        int x, int y, int width, int height,
                        unsigned char color);

/*
 * FB → FB copy. Uses the TCX BLIT engine if available.
 * Overlapping regions are supported; rows and commands follow memmove order.
 */
void sparc_fb_fb_copy(sparc_fb_context *ctx,
                      int src_x, int src_y,
                      int dst_x, int dst_y,
                      int width, int height);

/*
 * Low-level ldd/std row copy. Both pointers should be 8-byte aligned.
 */
void sparc_fb_ldd_copy(unsigned char *dest, int dest_stride,
                       const unsigned char *src, int src_stride,
                       int width, int height);

/*
 * Wait for vertical blank via FBIOVERTICAL ioctl.  ~15 ms/call due to
 * syscall + kernel cv_wait overhead.  Returns 0 if available, -1 if not.
 */
int sparc_fb_vsync(sparc_fb_context *ctx);

/*
 * Cheap-vsync primitives — currently DISABLED in sparc_fb_init().
 *
 * The TCX has a software control plane page at SBus 0x7000E000 whose
 * word at +0x00 increments on every TCX interrupt (~10× VBlank rate).
 * In isolation this works as a cheap vsync replacement — the
 * standalone tcx_features_test demonstrates an ~11× speedup over
 * FBIOVERTICAL (1.4 ms vs 15 ms per call) on real SS-4 hardware
 * with Xsun killed.
 *
 * However, mmap'ing it as part of sparc_fb_init() (which already
 * mmaps DFB8/STIP/BLIT/THC/DAC and calibrates against FBIOVERTICAL)
 * reliably caused kernel panics on 2026-04-29 testing.  The
 * standalone primitive works; the integration into the library does
 * not.  Until the conflict is understood, sparc_fb_init() leaves
 * have_ctrlplane=0 and these accessors degrade to the ioctl path.
 *
 * sparc_fb_int_counter() always returns 0 in this state.
 * sparc_fb_vsync_fast() falls back to sparc_fb_vsync().
 */
unsigned int sparc_fb_int_counter(sparc_fb_context *ctx);
int sparc_fb_vsync_fast(sparc_fb_context *ctx);

/* ================================================================
 * X11 window operations
 * ================================================================ */

/*
 * Attach to an X11 window. Tries DGA first, falls back to XShm.
 * The Display and Window must remain valid until detach.
 * Returns the mode selected (SPARC_FB_MODE_DGA or SPARC_FB_MODE_XSHM).
 */
sparc_fb_mode sparc_fb_attach_window(sparc_fb_context *ctx,
                                     Display *display, Window window);

/*
 * Detach from the X11 window. Releases DGA grab or XShm segment.
 */
void sparc_fb_detach_window(sparc_fb_context *ctx);

/*
 * Blit pixels to the attached X11 window.
 * Uses DGA (ldd/std to FB) or XShm depending on attach mode.
 * src_pixels: 8-bit indexed pixel data, 8-byte aligned preferred.
 */
void sparc_fb_window_put(sparc_fb_context *ctx,
                         const unsigned char *src_pixels, int src_pitch,
                         int src_x, int src_y,
                         int dest_x, int dest_y,
                         int width, int height);

/*
 * Blit full buffer to the attached window (convenience).
 */
void sparc_fb_window_update(sparc_fb_context *ctx,
                            const unsigned char *pixels, int pitch,
                            int width, int height);

/* ================================================================
 * Runtime video mode switching (TCX THC + ICS2572)
 * ================================================================ */

/*
 * Request a validated fitting mode from tcx-mode-run; update context pitch.
 * Supervisor owns hardware and restores it after the process exits.
 * Without SPARCFB_MODE_FD, returns -1 without hardware writes.
 * width/height: desired display resolution (e.g. 640, 480)
 * Returns 0 on success, -1 on failure.
 */
int sparc_fb_set_mode(sparc_fb_context *ctx, int width, int height);

/*
 * Release local mode state. Hardware restore is performed by tcx-mode-run
 * after every application framebuffer descriptor/mapping has closed.
 */
int sparc_fb_restore_mode(sparc_fb_context *ctx);

/* ================================================================
 * BT458 DAC palette upload (8-bit indexed mode)
 * ================================================================ */

int sparc_fb_set_palette(sparc_fb_context *ctx,
                         int start, int count,
                         const unsigned char *rgb);

int sparc_fb_set_palette_entry(sparc_fb_context *ctx,
                               int index,
                               unsigned char r,
                               unsigned char g,
                               unsigned char b);

int sparc_fb_set_overlay_palette(sparc_fb_context *ctx,
                                 const unsigned char *rgb12);

/* ================================================================
 * THC vertical-only windowing — STOCK-ROM ALTERNATIVE to mode switching
 *
 * sparc_fb_set_mode() (above) is the proper mode-change path that
 * reprograms the ICS2572 pixel clock. On the stock SS4 OBP the
 * strapping register that gates ICS2572 programming is hardware
 * write-locked at runtime (Sun's protection for fixed-frequency
 * monitors). A patched OBP that leaves strapping writable will make
 * sparc_fb_set_mode() work for true mode changes.
 *
 * Until that ROM patch ships, this windowing path is the alternative:
 * shrink only the VERTICAL active video region by raising the THC
 * vds register. Pixel clock and horizontal timing untouched. Refresh
 * stays at ~76 Hz, no out-of-frequency risk.
 *
 * Empirical findings on real SS4 hardware (2026-04-27):
 *   - Writing hde to constrain horizontal does NOT actually narrow
 *     the visible width — THC still reads full ~1112 px per scanline.
 *     The win_width parameter to sparc_fb_set_window() is ignored.
 *   - Writing vds to raise the vertical start DOES constrain the THC
 *     to read fewer scanlines per frame — real bandwidth save.
 *   - vde MUST stay at saved value (936 default) to preserve vtotal
 *     and refresh rate.
 *
 * Performance: linear with vertical reduction.
 *   720-line window: ~20% bandwidth save (matches scummvm scale=3)
 *   480-line window: ~47% bandwidth save (matches scummvm scale=2)
 *
 * After applying the window, the user should press the monitor's
 * AUTO-ADJUST button once to recenter the picture vertically.
 * ================================================================ */

/*
 * Shrink the THC's vertical scan to win_height scanlines, anchored
 * to the bottom of the original active area.
 *
 * The visible region occupies VRAM rows 0..(win_height-1) at full
 * width. Game pixels are written normally — no offset translation.
 * The remaining VRAM rows (win_height..fb_height-1) are NOT read by
 * the THC and become available offscreen for sprite caches, BLIT
 * staging, etc. (see sparc_fb_offscreen_bottom_addr).
 *
 * win_width: ignored on stock SS4 hardware. Pass any positive value
 *            (e.g. fb_width) for API symmetry.
 * win_height: desired visible height in scanlines (1..fb_height).
 *
 * Returns 0 on success, -1 if THC access not available or window
 * already active.
 */
int sparc_fb_set_window(sparc_fb_context *ctx,
                        int win_width, int win_height);

/*
 * Minimum win_height that the SS-4's bundled LCD will reliably lock to.
 * Empirically determined 2026-04-29:
 *   - 641 reliably locks
 *   - 640 reliably fails
 *   - 642–~647 are a flaky band: lock varies across runs, even though
 *     641 just below works fine.  Stay above it.
 * The floor is set to a multiple of 3 (so scale=3 callers get clean
 * target_scaled = target_native * 3 with no rounding artifacts) and
 * comfortably above the flaky band.  660 = 220 native rows × 3.
 *
 * Hardware-specific (the LCD's input-side timing-window detector).  A
 * different display might tolerate smaller active regions; this floor
 * is correct for the LCD currently attached to skywarp.
 */
#define SPARC_FB_MIN_WIN_HEIGHT 660

/*
 * Same as sparc_fb_set_window() but centers the active video region
 * vertically inside the original 1152x900 active area: shifts vds and
 * vde together by half the shrinkage, leaving vtotal (refresh) untouched.
 * Use this when the caller wants the picture symmetrically letterboxed
 * on the monitor instead of bottom-anchored.
 *
 * VRAM addressing is identical to set_window — game pixels still go at
 * VRAM rows 0..(win_height-1).  Only the on-monitor position changes.
 */
int sparc_fb_set_window_centered(sparc_fb_context *ctx,
                                 int win_width, int win_height);

/*
 * Restore THC timing to the saved (pre-window) state.
 * Returns 0 on success, -1 if no window was set.
 */
int sparc_fb_restore_window(sparc_fb_context *ctx);

/*
 * Letterbox detection — scan an 8-bit indexed buffer for contiguous
 * all-zero rows at the top and bottom edges. Used by callers that
 * receive padded source frames (e.g. 320x200 game rendered as 320x240
 * with black borders) and want to shrink the THC active area to the
 * real content height.
 *
 *   buf    : pointer to the source buffer's first byte
 *   width  : pixels per row (active samples; loop iterates [0, width))
 *   height : total rows in the buffer
 *   pitch  : bytes per row stride (>= width; allows for buffer padding)
 *   top    : OUT — number of leading rows from buf[0] that are all-zero
 *   bottom : OUT — number of trailing rows that are all-zero
 *
 * If the entire buffer is zero, both outputs are clamped so that
 * top + bottom < height (the caller doesn't get a degenerate empty
 * active region during a fade-to-black).
 *
 * O(width * (top+bottom)) — early-exits on the first non-zero pixel
 * in each row, so for a typical small letterbox this is a tiny scan.
 * Safe to call every frame.
 */
void sparc_fb_detect_letterbox(const unsigned char *buf,
                               int width, int height, int pitch,
                               int *top, int *bottom);

/* ================================================================
 * Hardware cursor (TCX THC — zero CPU cost, composited at scanout)
 * ================================================================ */

/*
 * Set the 32x32 hardware cursor bitmap.
 * bitmap: 32 x 32-bit words (1 = foreground, 0 = transparent)
 * mask:   32 x 32-bit words (1 = visible, 0 = transparent)
 * Cursor appearance: mask=1,bitmap=1 → foreground color
 *                    mask=1,bitmap=0 → background color
 *                    mask=0          → transparent
 */
void sparc_fb_set_cursor(sparc_fb_context *ctx,
                         const unsigned int *bitmap,
                         const unsigned int *mask);

/*
 * Move the hardware cursor to (x, y) in framebuffer coordinates.
 */
void sparc_fb_move_cursor(sparc_fb_context *ctx, int x, int y);

/*
 * Show or hide the hardware cursor.
 */
void sparc_fb_show_cursor(sparc_fb_context *ctx, int visible);

/* ================================================================
 * Queries
 * ================================================================ */

static inline int sparc_fb_fb_width(const sparc_fb_context *ctx) { return ctx->fb_width; }
static inline int sparc_fb_fb_height(const sparc_fb_context *ctx) { return ctx->fb_height; }
static inline int sparc_fb_fb_depth(const sparc_fb_context *ctx) { return ctx->fb_depth; }
static inline unsigned char *sparc_fb_fb_ptr(const sparc_fb_context *ctx) { return ctx->fb_memory; }
static inline int sparc_fb_has_stip(const sparc_fb_context *ctx) { return ctx->have_stip; }
static inline int sparc_fb_has_blit(const sparc_fb_context *ctx) { return ctx->have_blit; }
static inline sparc_fb_mode sparc_fb_get_mode(const sparc_fb_context *ctx) { return ctx->window_mode; }

/* ================================================================
 * THC windowing queries — off-screen VRAM region.
 *
 * sparc_fb_set_window() shrinks the THC's vertical scan range to the
 * top win_height rows of VRAM. The remaining bottom rows of VRAM are
 * invisible and free for caller's offscreen use:
 *
 *   ┌──────────────────────────────────┐  row 0
 *   │   VISIBLE rows (game pixels)     │   THC reads these
 *   │   full width × win_height rows   │
 *   ├──────────────────────────────────┤  row win_height
 *   │   BOTTOM STRIP (offscreen)       │   THC does NOT read these
 *   │   full width × (fb_height -      │   contiguous, full width
 *   │                  win_height) rows│
 *   └──────────────────────────────────┘  row fb_height
 *
 * The bottom strip is CONTIGUOUS — full fb_linebytes per row. Use it
 * for sprite caches, BLIT staging, etc. The TCX BLIT engine can copy
 * from offscreen → visible at ~57 MB/s (vs ~10 MB/s for CPU writes).
 *
 * Note: horizontal windowing has no effect on this hardware (proven
 * empirically), so there is no left/right margin within visible rows.
 * The full width is read per scanline whether or not we 'window' it.
 *
 * IMPORTANT: before sparc_fb_restore_window(), zero the offscreen
 * strip (memset or STIP fill). When the window is restored, those
 * rows become visible — garbage you left there will show up.
 *
 * If no window is active, all helpers return NULL/0.
 * ================================================================ */

static inline int sparc_fb_window_active(const sparc_fb_context *ctx) {
    return ctx->window_active;
}

/* Visible region dimensions. With vertical-only windowing, the visible
 * rectangle starts at VRAM (0, 0) and extends full width × win_height. */
static inline int sparc_fb_window_offset_x(const sparc_fb_context *ctx) {
    (void)ctx; return 0;
}
static inline int sparc_fb_window_offset_y(const sparc_fb_context *ctx) {
    (void)ctx; return 0;
}
static inline int sparc_fb_window_width(const sparc_fb_context *ctx) {
    return ctx->fb_width;  /* full width — hde doesn't constrain on real HW */
}
static inline int sparc_fb_window_height(const sparc_fb_context *ctx) {
    return ctx->window_active ? ctx->window_visible_height : ctx->fb_height;
}

/* Address of the visible rectangle's upper-left pixel (game pixel 0,0). */
static inline unsigned char *sparc_fb_window_visible_ptr(const sparc_fb_context *ctx) {
    return ctx->fb_memory;
}

/* Compute VRAM address for game pixel (x, y) inside the visible region.
 * With vertical-only windowing this is just the standard fb addressing. */
static inline unsigned char *sparc_fb_window_pixel_addr(
    const sparc_fb_context *ctx, int x, int y)
{
    return ctx->fb_memory
         + (unsigned long)y * (unsigned long)ctx->fb_linebytes
         + (unsigned long)x;
}

/* BOTTOM off-screen strip: the rows below the visible region.
 * Contiguous, full-width (fb_linebytes per row).
 * Returns NULL if no window or visible region fills full height. */
static inline unsigned char *sparc_fb_offscreen_bottom_addr(const sparc_fb_context *ctx) {
    if (!ctx->window_active) return NULL;
    if (ctx->window_visible_height >= ctx->fb_height) return NULL;
    return ctx->fb_memory
         + (unsigned long)ctx->window_visible_height
         * (unsigned long)ctx->fb_linebytes;
}
static inline int sparc_fb_offscreen_bottom_size(const sparc_fb_context *ctx) {
    if (!ctx->window_active) return 0;
    if (ctx->window_visible_height >= ctx->fb_height) return 0;
    return (ctx->fb_height - ctx->window_visible_height) * ctx->fb_linebytes;
}
static inline int sparc_fb_offscreen_bottom_rows(const sparc_fb_context *ctx) {
    if (!ctx->window_active) return 0;
    if (ctx->window_visible_height >= ctx->fb_height) return 0;
    return ctx->fb_height - ctx->window_visible_height;
}

/* Total contiguous off-screen VRAM. With vertical-only windowing, this
 * equals the bottom strip. */
static inline int sparc_fb_offscreen_contiguous_bytes(const sparc_fb_context *ctx) {
    return sparc_fb_offscreen_bottom_size(ctx);
}

#ifdef __cplusplus
}
#endif

#endif /* SPARC_FB_H */
