/*
 * sparc_fb.c — Optimized framebuffer operations for SPARCstation 4
 *
 * Part of the Sunstorm Project — https://github.com/Sunstorm-Project
 */
/* Include Xlib BEFORE sparc_fb.h so the X11 window functions are compiled.
 * sparc_fb.h gates them with #ifdef _XLIB_H_. */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XShm.h>
#include <dga/dga.h>

#include "sparc_fb.h"
#include "tcx_mode_client.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/fbio.h>
#include <sys/ioctl.h>
#include <stropts.h>
#include "sst_fbctl.h"

/* TCX mmap offsets (from /dev/fb base) */
#define TCX_DFB8_OFFSET       0x00000000
#define TCX_STIP_OFFSET       0x10000000
#define TCX_BLIT_OFFSET       0x20000000
#define TCX_CTRLPLANE_OFFSET  0x7000E000   /* software control plane page */
#define TCX_CTRLPLANE_SIZE    0x1000
/* THC and DAC mmap offsets — from Solaris tcx driver mmap region table.
 * CONFIRMED by disassembly of tcx_attach: THC = reg set 9, DAC = reg set 7.
 * The Solaris driver uses its own offset namespace via ddi_map_regs. */
#define TCX_THC_OFFSET       0x70010000    /* THC = reg 9, confirmed working */
#define TCX_THC_SIZE         0x00001000
#define TCX_DAC_OFFSET       0x70002000    /* DAC = reg 7, confirmed working */
#define TCX_DAC_SIZE         0x00001000

/* Real TCX THC timing register offsets (from THC base, byte offsets).
 * IMPORTANT: These are the ACTUAL TCX register layout confirmed by hardware
 * testing.  The cg6thc.h header (0x800-0x814) is WRONG for TCX — those are
 * CG6 (GX) offsets.  Only HCMISC at 0x818 matches between CG6 and TCX.
 * See reference_thc_real_register_dump.md for the discovery. */
#define THC_H_EXTRA      0x09C     /* horizontal config (purpose TBD) */
#define THC_HSS          0x0A0     /* horizontal sync start (4-pixel units) */
#define THC_HSE          0x0A4     /* horizontal sync end (4-pixel units) */
#define THC_HDS          0x0A8     /* horizontal display start (4-pixel units) */
#define THC_HDE          0x0AC     /* horizontal display end (4-pixel units) */
#define THC_HFP          0x0B0     /* horizontal front porch / htotal (4-pixel units) */
#define THC_VSS          0x0C0     /* vertical sync start (scanlines) */
#define THC_VSE          0x0C4     /* vertical sync end (scanlines) */
#define THC_VDS          0x0C8     /* vertical display start (scanlines) */
#define THC_VDE          0x0CC     /* vertical display end (scanlines) */
#define THC_HCMISC       0x818     /* misc control/status (same as CG6) */

/* Cursor registers — these ARE accessible via the THC mmap */
#define THC_CURSXY       0x08FC    /* cursor position: upper 16=X, lower 16=Y */
#define THC_CURSMASK     0x0900    /* 32 words: cursor mask plane */
#define THC_CURSBITS     0x0980    /* 32 words: cursor bitmap plane */

/* THC HCMISC bits */
#define THC_HCMISC_VIDEO  0x0400
#define THC_HCMISC_RESET  0x1000
#define THC_HCMISC_SYNCEN 0x0080
#define THC_HCMISC_INTEN  0x0020

/* All THC timing register offsets for save/restore */
static const int thc_timing_offsets[] = {
    0x09C, 0x0A0, 0x0A4, 0x0A8, 0x0AC, 0x0B0,   /* horizontal */
    0x0C0, 0x0C4, 0x0C8, 0x0CC,                   /* vertical */
    0x818                                           /* HCMISC */
};
#define NUM_THC_TIMING_REGS 11

/* BT458 DAC register offsets (from DAC base) */
#define DAC_ADDRESS       0x00      /* write: color_index << 24 */
#define DAC_COLOR_DATA    0x04      /* write: R/G/B << 24 (3 writes per color) */
#define DAC_COMMAND       0x08      /* command register — ICS2572 serial access */
#define DAC_OVERLAY_DATA  0x0C      /* write: overlay R/G/B << 24 */

/* ICS2572 serial bit-bang pin mapping (decoded from SS4 ROM Rev 2.20).
 * The ICS2572 is connected to the BT458 DAC command register (DAC+0x08).
 * Only the low 4 bits are significant. */
#define ICS_DATA_BIT      0x04     /* bit 2 = serial DATA to ICS2572 */
#define ICS_CLOCK_BIT     0x08     /* bit 3 = serial CLOCK to ICS2572 */

/* Default ICS2572 clock values for 1152x900@76 Sun mode (restore target) */
#define ICS_1152x900_NPROG   60    /* N = 317, Fout = 105.55 MHz */
#define ICS_1152x900_DSELECT  3    /* D = 1 (÷1) */

/* TCX STIP: 32 pixels per 64-bit write
 * Upper 32 bits: (rop << 28) | (mode << 24) | color
 *   rop=3 (GXcopy), mode=0 (8-bit mapped)
 * Lower 32 bits: 32-bit pixel mask (1=paint, 0=leave) */

/* TCX BLIT: fb→fb copy, 32 pixels per 64-bit write
 * Upper 32 bits: color (for solid fill when src=0xFFFFFF)
 * Lower 32 bits: (length-1) << 24 | source_pixel_offset */

/* ================================================================
 * 64-bit store via FP register (required for STIP/BLIT apertures)
 * ================================================================ */
static inline void store_64(volatile void *addr, unsigned int upper, unsigned int lower)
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

/* ================================================================
 * Init / Shutdown
 * ================================================================ */

/* Forward decls for file-scope helpers used before their definition. */
static unsigned int sparc_fb_find_thc_kva(void);
static int kva_read32(sparc_fb_context *ctx, unsigned int kva,
                      unsigned int *value);
static int kva_write32(sparc_fb_context *ctx, unsigned int kva,
                       unsigned int value);

int sparc_fb_init(sparc_fb_context *ctx)
{
    struct fbtype fb_type;
    int aperture_size;

    memset(ctx, 0, sizeof(*ctx));
    ctx->fb_fd = -1;

    ctx->fb_fd = open("/dev/fb", O_RDWR);
    if (ctx->fb_fd < 0) return -1;

    if (ioctl(ctx->fb_fd, FBIOGTYPE, &fb_type) < 0) {
        close(ctx->fb_fd);
        ctx->fb_fd = -1;
        return -1;
    }

    ctx->fb_width = fb_type.fb_width;
    ctx->fb_height = fb_type.fb_height;
    ctx->fb_depth = fb_type.fb_depth;
    ctx->fb_linebytes = fb_type.fb_width; /* 8bpp: 1 byte per pixel */
    ctx->fb_size = fb_type.fb_size;

    /* Map 8-bit framebuffer */
    ctx->fb_memory = mmap(NULL, fb_type.fb_size,
        PROT_READ | PROT_WRITE, MAP_SHARED,
        ctx->fb_fd, TCX_DFB8_OFFSET);
    if (ctx->fb_memory == MAP_FAILED) {
        ctx->fb_memory = NULL;
        close(ctx->fb_fd);
        ctx->fb_fd = -1;
        return -1;
    }

    /* Try to map STIP engine */
    aperture_size = fb_type.fb_width * fb_type.fb_height * 8;
    ctx->stip_base = mmap(NULL, aperture_size,
        PROT_READ | PROT_WRITE, MAP_SHARED,
        ctx->fb_fd, TCX_STIP_OFFSET);
    if (ctx->stip_base != MAP_FAILED) {
        ctx->have_stip = 1;
    } else {
        ctx->stip_base = NULL;
    }

    /* Try to map BLIT engine */
    ctx->blit_base = mmap(NULL, aperture_size,
        PROT_READ | PROT_WRITE, MAP_SHARED,
        ctx->fb_fd, TCX_BLIT_OFFSET);
    if (ctx->blit_base != MAP_FAILED) {
        ctx->have_blit = 1;
    } else {
        ctx->blit_base = NULL;
    }

    /* Map THC (timing + cursor registers) */
    ctx->thc_base = mmap(NULL, TCX_THC_SIZE,
        PROT_READ | PROT_WRITE, MAP_SHARED,
        ctx->fb_fd, TCX_THC_OFFSET);
    if (ctx->thc_base != (volatile unsigned int *)MAP_FAILED) {
        ctx->have_thc = 1;
    } else {
        ctx->thc_base = NULL;
    }

    /* Try to map BT458 DAC (palette + ICS2572 clock access) */
    ctx->dac_base = mmap(NULL, TCX_DAC_SIZE,
        PROT_READ | PROT_WRITE, MAP_SHARED,
        ctx->fb_fd, TCX_DAC_OFFSET);
    if (ctx->dac_base != (volatile unsigned int *)MAP_FAILED) {
        ctx->have_dac = 1;
    } else {
        ctx->dac_base = NULL;
    }

    /* TCX software control plane page — DISABLED.
     *
     * Mmap'ing this page (SBus 0x7000E000, 4 KB) and calibrating
     * against FBIOVERTICAL caused a kernel panic on real SS-4 when
     * combined with sparc_fb_init's other mmaps in the same process.
     * The standalone tcx_features_test ran the same primitive cleanly
     * with X killed, so the control-plane page IS readable in
     * isolation — but the combination with the rest of init's mmaps
     * (DFB8/STIP/BLIT/THC/DAC) plus the calibration ioctl reliably
     * crashes the box.  Three forced reboots on 2026-04-29 confirmed
     * this.  Until the conflict is understood, the cheap-vsync
     * primitive is documented in HARDWARE_PROBING.md but NOT enabled
     * by default in libsparc_fb.  Callers who want it must mmap
     * 0x7000E000 themselves in a process that does NOT call
     * sparc_fb_init. */
    ctx->ctrlplane_page = NULL;
    ctx->ctrlplane_ticks_per_vsync = 0;
    ctx->have_ctrlplane = 0;

    ctx->mode_switched = 0;
    ctx->kva_fd = -1;
    ctx->thc_kva = 0;
    ctx->have_kva = 0;

    /* Try to open sst_fbctl for THC timing register access.
     * This requires the sst_fbctl kernel module to be loaded on the SS4. */
    /* A separate guardian owns mode registers in this session. Avoid
     * spawning adb from a threaded SDL application merely to rediscover
     * registers which this process must not change. */
    if (getenv("SPARCFB_MODE_FD")) return 0;
    ctx->kva_fd = open(SST_FBCTL_DEVICE, O_RDWR);
    if (ctx->kva_fd >= 0) {
        ctx->thc_kva = sparc_fb_find_thc_kva();
        if (ctx->thc_kva != 0)
            ctx->have_kva = 1;
    }

    return 0;
}

void sparc_fb_shutdown(sparc_fb_context *ctx)
{
    /* Restore video mode if we switched it */
    if (ctx->mode_switched)
        sparc_fb_restore_mode(ctx);

    if (ctx->fb_memory)
        munmap(ctx->fb_memory, ctx->fb_size);
    if (ctx->thc_base)
        munmap((void *)ctx->thc_base, TCX_THC_SIZE);
    if (ctx->dac_base)
        munmap((void *)ctx->dac_base, TCX_DAC_SIZE);
    if (ctx->ctrlplane_page)
        munmap((void *)ctx->ctrlplane_page, TCX_CTRLPLANE_SIZE);
    /* stip/blit unmapped on process exit */
    if (ctx->kva_fd >= 0)
        close(ctx->kva_fd);
    if (ctx->fb_fd >= 0)
        close(ctx->fb_fd);
    memset(ctx, 0, sizeof(*ctx));
    ctx->fb_fd = -1;
    ctx->kva_fd = -1;
}

/* ================================================================
 * ldd/std copy: RAM → framebuffer (or any aligned destination)
 * ================================================================ */

void sparc_fb_ldd_copy(unsigned char *fb_dest, int fb_stride,
                       const unsigned char *ram_src, int ram_stride,
                       int width, int height)
{
    int row;
    int use_ldd = (((unsigned long)ram_src & 7) == 0) &&
                  (((unsigned long)fb_dest & 7) == 0) &&
                  ((width & 7) == 0);

    if (use_ldd) {
        int doubles_per_row = width / 8;
        for (row = 0; row < height; row++) {
            const char *source_row = (const char *)(ram_src + row * ram_stride);
            char *dest_row = (char *)(fb_dest + row * fb_stride);
            int double_index;
            for (double_index = 0; double_index < doubles_per_row; double_index++) {
                double temp_register;
                __asm__ __volatile__(
                    "ldd [%1], %0\n\t"
                    "std %0, [%2]\n\t"
                    : "=&f"(temp_register)
                    : "r"(source_row + double_index * 8),
                      "r"(dest_row + double_index * 8)
                    : "memory"
                );
            }
        }
    } else {
        for (row = 0; row < height; row++) {
            memcpy(fb_dest + row * fb_stride,
                   ram_src + row * ram_stride,
                   width);
        }
    }
}

/* ================================================================
 * RAM → framebuffer with position
 * ================================================================ */

void sparc_fb_ram_to_fb(sparc_fb_context *ctx,
                        int dest_x, int dest_y,
                        const unsigned char *src, int src_pitch,
                        int width, int height)
{
    /* Bounds check */
    if (dest_x < 0) { width += dest_x; src -= dest_x; dest_x = 0; }
    if (dest_y < 0) { height += dest_y; src -= dest_y * src_pitch; dest_y = 0; }
    if (dest_x + width > ctx->fb_width) width = ctx->fb_width - dest_x;
    if (dest_y + height > ctx->fb_height) height = ctx->fb_height - dest_y;
    if (width <= 0 || height <= 0) return;

    sparc_fb_ldd_copy(
        ctx->fb_memory + dest_y * ctx->fb_linebytes + dest_x,
        ctx->fb_linebytes,
        src, src_pitch,
        width, height
    );
}

/* ================================================================
 * Fill rectangle
 * ================================================================ */

void sparc_fb_fill_rect(sparc_fb_context *ctx,
                        int fill_x, int fill_y, int fill_width, int fill_height,
                        unsigned char color)
{
    /* Bounds check */
    if (fill_x < 0) { fill_width += fill_x; fill_x = 0; }
    if (fill_y < 0) { fill_height += fill_y; fill_y = 0; }
    if (fill_x + fill_width > ctx->fb_width) fill_width = ctx->fb_width - fill_x;
    if (fill_y + fill_height > ctx->fb_height) fill_height = ctx->fb_height - fill_y;
    if (fill_width <= 0 || fill_height <= 0) return;

    if (ctx->have_stip) {
        /* TCX STIP engine: 32 pixels per command */
        unsigned int stip_upper = 0x30000000 | color;
        unsigned int stip_mask_full = 0xFFFFFFFF;
        int aligned_x = (fill_x / 32) * 32;
        int end_x = fill_x + fill_width;
        int row, chunk_x;

        for (row = fill_y; row < fill_y + fill_height; row++) {
            for (chunk_x = aligned_x; chunk_x < end_x; chunk_x += 32) {
                unsigned int mask = stip_mask_full;

                /* Clip left edge */
                if (chunk_x < fill_x) {
                    int left_clip = fill_x - chunk_x;
                    mask >>= left_clip;
                    mask <<= left_clip;
                }
                /* Clip right edge */
                if (chunk_x + 32 > end_x) {
                    int right_clip = chunk_x + 32 - end_x;
                    mask = (mask >> right_clip) << right_clip;
                    /* Actually need to mask from MSB side for right clip */
                    mask = stip_mask_full;
                    if (chunk_x < fill_x) {
                        int left_clip = fill_x - chunk_x;
                        mask >>= left_clip;
                        mask <<= left_clip;
                    }
                    int visible_pixels = end_x - chunk_x;
                    if (visible_pixels < 32) {
                        mask &= (0xFFFFFFFF << (32 - visible_pixels));
                    }
                }

                if (mask != 0) {
                    int pixel_offset = row * ctx->fb_linebytes + chunk_x;
                    store_64(ctx->stip_base + pixel_offset * 8, stip_upper, mask);
                }
            }
        }
    } else {
        /* CPU fallback: memset per row */
        int row;
        for (row = fill_y; row < fill_y + fill_height; row++) {
            memset(ctx->fb_memory + row * ctx->fb_linebytes + fill_x, color, fill_width);
        }
    }
}

/* ================================================================
 * Framebuffer → framebuffer copy
 * ================================================================ */

static inline void tcx_blit_store_integer(volatile void *dst,unsigned int value){
 union{unsigned long long both;unsigned int word[2];} v;v.word[0]=0;v.word[1]=value;
 __asm__ __volatile__("std %0, [%1]"::"r"(v.both),"r"(dst):"memory");
}
void sparc_fb_fb_copy(sparc_fb_context *ctx,
                      int src_x, int src_y,
                      int dst_x, int dst_y,
                      int copy_width, int copy_height)
{
    /* Bounds check */
    if (src_x < 0) { copy_width += src_x; dst_x -= src_x; src_x = 0; }
    if (src_y < 0) { copy_height += src_y; dst_y -= src_y; src_y = 0; }
    if (dst_x < 0) { copy_width += dst_x; src_x -= dst_x; dst_x = 0; }
    if (dst_y < 0) { copy_height += dst_y; src_y -= dst_y; dst_y = 0; }
    if (src_x + copy_width > ctx->fb_width) copy_width = ctx->fb_width - src_x;
    if (src_y + copy_height > ctx->fb_height) copy_height = ctx->fb_height - src_y;
    if (dst_x + copy_width > ctx->fb_width) copy_width = ctx->fb_width - dst_x;
    if (dst_y + copy_height > ctx->fb_height) copy_height = ctx->fb_height - dst_y;
    if (copy_width <= 0 || copy_height <= 0) return;

    {
        int reverse_rows=dst_y>src_y && dst_y<src_y+copy_height &&
            dst_x<src_x+copy_width && src_x<dst_x+copy_width;
        int reverse_columns=dst_y==src_y && dst_x>src_x && dst_x<src_x+copy_width;
        int first=reverse_rows?copy_height-1:0,last=reverse_rows?-1:copy_height,step=reverse_rows?-1:1;
        int row;
        if(src_x==dst_x && src_y==dst_y)return;
        if(ctx->have_blit){
            for(row=first;row!=last;row+=step){
                if(reverse_columns){
                    int x=copy_width;
                    while(x>0){
                        int count=x;unsigned int source,target;
                        if(count>32)count=32;x-=count;
                        source=(src_y+row)*ctx->fb_linebytes+src_x+x;
                        target=(dst_y+row)*ctx->fb_linebytes+dst_x+x;
                        tcx_blit_store_integer(ctx->blit_base+target*8,((count-1U)<<24)|(source&0xffffffU));
                    }
                }else{
                    int x;
                    for(x=0;x<copy_width;x+=32){
                        int count=copy_width-x;unsigned int source,target;
                        if(count>32)count=32;
                        source=(src_y+row)*ctx->fb_linebytes+src_x+x;
                        target=(dst_y+row)*ctx->fb_linebytes+dst_x+x;
                        tcx_blit_store_integer(ctx->blit_base+target*8,((count-1U)<<24)|(source&0xffffffU));
                    }
                }
            }
            __asm__ __volatile__("stbar" ::: "memory");
        }else{
            for(row=first;row!=last;row+=step)
                memmove(ctx->fb_memory+(dst_y+row)*ctx->fb_linebytes+dst_x,
                    ctx->fb_memory+(src_y+row)*ctx->fb_linebytes+src_x,copy_width);
        }
    }

}

/* ================================================================
 * VSync
 * ================================================================ */

int sparc_fb_vsync(sparc_fb_context *ctx)
{
    if (ctx->fb_fd >= 0 && ioctl(ctx->fb_fd, FBIOVERTICAL, 0) == 0)
        return 0;
    return -1;
}

unsigned int sparc_fb_int_counter(sparc_fb_context *ctx)
{
    if (!ctx->have_ctrlplane || !ctx->ctrlplane_page)
        return 0;
    return ctx->ctrlplane_page[0];
}

int sparc_fb_vsync_fast(sparc_fb_context *ctx)
{
    if (ctx->have_ctrlplane && ctx->ctrlplane_page &&
        ctx->ctrlplane_ticks_per_vsync > 0) {
        unsigned int target = ctx->ctrlplane_page[0]
                              + ctx->ctrlplane_ticks_per_vsync;
        /* Busy-spin until the counter passes target.  No syscalls.
         * If interrupt rate ever drops to zero this hangs — but in
         * practice TCX always fires at least the VBlank interrupt. */
        while ((int)(ctx->ctrlplane_page[0] - target) < 0) {
            /* spin */
        }
        return 0;
    }
    return sparc_fb_vsync(ctx);
}

/* ================================================================
 * X11 window operations
 *
 * These require linking with -lX11 -lXext -ldga.
 * Only compiled if X11 headers are available.
 * ================================================================ */
#ifdef _XLIB_H_

#include <X11/extensions/XShm.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <dga/dga.h>

extern void dga_init_version(int);
extern Dga_token XDgaGrabWindow(Display *, Window);
extern int XDgaUnGrabWindow(Display *, Window);
extern Dga_window dga_win_grab(int, Dga_token);
extern int dga_win_ungrab(Dga_window, int);
extern int dga_win_bbox(Dga_window, int *, int *, int *, int *);
extern int dga_win_empty(Dga_window);

sparc_fb_mode sparc_fb_attach_window(sparc_fb_context *ctx,
                                     Display *display, Window window)
{
    ctx->x_display = display;
    ctx->x_window = window;
    ctx->window_mode = SPARC_FB_MODE_NONE;

    /* Try DGA first */
    if (ctx->fb_memory) {
        dga_init_version(1);
        ctx->dga_token = XDgaGrabWindow(display, window);
        if (ctx->dga_token) {
            ctx->dga_window = dga_win_grab(-1, ctx->dga_token);
            if (ctx->dga_window) {
                ctx->window_mode = SPARC_FB_MODE_DGA;
                return SPARC_FB_MODE_DGA;
            }
            XDgaUnGrabWindow(display, window);
        }
    }

    /* Fall back to XShm */
    if (XShmQueryExtension(display)) {
        XShmSegmentInfo *shm_info_ptr;
        XImage *shm_image_ptr;
        XGCValues gcv;
        XWindowAttributes wattr;

        XGetWindowAttributes(display, window, &wattr);

        shm_info_ptr = (XShmSegmentInfo *)calloc(1, sizeof(XShmSegmentInfo));
        if (!shm_info_ptr) return SPARC_FB_MODE_NONE;

        shm_image_ptr = XShmCreateImage(display,
            DefaultVisual(display, DefaultScreen(display)),
            wattr.depth, ZPixmap, NULL, shm_info_ptr,
            wattr.width, wattr.height);
        if (!shm_image_ptr) { free(shm_info_ptr); return SPARC_FB_MODE_NONE; }

        shm_info_ptr->shmid = shmget(IPC_PRIVATE,
            shm_image_ptr->bytes_per_line * wattr.height, IPC_CREAT | 0777);
        if (shm_info_ptr->shmid < 0) {
            XDestroyImage(shm_image_ptr);
            free(shm_info_ptr);
            return SPARC_FB_MODE_NONE;
        }

        shm_info_ptr->shmaddr = shm_image_ptr->data = shmat(shm_info_ptr->shmid, 0, 0);
        shm_info_ptr->readOnly = False;
        XShmAttach(display, shm_info_ptr);
        XSync(display, False);
        shmctl(shm_info_ptr->shmid, IPC_RMID, NULL);

        gcv.graphics_exposures = False;
        ctx->x_gc = (void *)XCreateGC(display, window, GCGraphicsExposures, &gcv);
        ctx->shm_image = shm_image_ptr;
        ctx->shm_info = shm_info_ptr;
        ctx->shm_width = wattr.width;
        ctx->shm_height = wattr.height;
        ctx->window_mode = SPARC_FB_MODE_XSHM;
        return SPARC_FB_MODE_XSHM;
    }

    return SPARC_FB_MODE_NONE;
}

void sparc_fb_detach_window(sparc_fb_context *ctx)
{
    if (ctx->window_mode == SPARC_FB_MODE_DGA) {
        if (ctx->dga_window) {
            dga_win_ungrab(ctx->dga_window, 0);
            ctx->dga_window = NULL;
        }
        if (ctx->dga_token && ctx->x_display) {
            XDgaUnGrabWindow(ctx->x_display, ctx->x_window);
            ctx->dga_token = 0;
        }
    } else if (ctx->window_mode == SPARC_FB_MODE_XSHM) {
        if (ctx->shm_info && ctx->x_display) {
            XShmSegmentInfo *shm_info_ptr = (XShmSegmentInfo *)ctx->shm_info;
            XShmDetach(ctx->x_display, shm_info_ptr);
            shmdt(shm_info_ptr->shmaddr);
            free(shm_info_ptr);
            ctx->shm_info = NULL;
        }
        if (ctx->shm_image) {
            XDestroyImage((XImage *)ctx->shm_image);
            ctx->shm_image = NULL;
        }
        if (ctx->x_gc) {
            XFreeGC(ctx->x_display, (GC)ctx->x_gc);
            ctx->x_gc = NULL;
        }
    }
    ctx->window_mode = SPARC_FB_MODE_NONE;
    ctx->x_display = NULL;
    ctx->x_window = 0;
}

void sparc_fb_window_put(sparc_fb_context *ctx,
                         const unsigned char *src_pixels, int src_pitch,
                         int src_x, int src_y,
                         int dest_x, int dest_y,
                         int width, int height)
{
    if (ctx->window_mode == SPARC_FB_MODE_DGA && ctx->dga_window) {
        int win_x, win_y, win_w, win_h;

        DGA_WIN_LOCK(ctx->dga_window);
        dga_win_bbox(ctx->dga_window, &win_x, &win_y, &win_w, &win_h);

        if (!dga_win_empty(ctx->dga_window) &&
            win_w > 0 && win_h > 0 && win_x >= 0 && win_y >= 0) {

            int blit_w = width, blit_h = height;
            if (dest_x + blit_w > win_w) blit_w = win_w - dest_x;
            if (dest_y + blit_h > win_h) blit_h = win_h - dest_y;
            if (win_x + dest_x + blit_w > ctx->fb_width) blit_w = ctx->fb_width - win_x - dest_x;
            if (win_y + dest_y + blit_h > ctx->fb_height) blit_h = ctx->fb_height - win_y - dest_y;

            if (blit_w > 0 && blit_h > 0) {
                sparc_fb_ldd_copy(
                    ctx->fb_memory + (win_y + dest_y) * ctx->fb_linebytes + win_x + dest_x,
                    ctx->fb_linebytes,
                    src_pixels + src_y * src_pitch + src_x,
                    src_pitch,
                    blit_w, blit_h
                );
            }
        }

        DGA_WIN_UNLOCK(ctx->dga_window);

    } else if (ctx->window_mode == SPARC_FB_MODE_XSHM && ctx->shm_image) {
        XImage *shm_image_ptr = (XImage *)ctx->shm_image;
        XShmSegmentInfo *shm_info_ptr = (XShmSegmentInfo *)ctx->shm_info;
        int row;

        /* Copy pixels into shared memory image */
        for (row = 0; row < height && (dest_y + row) < ctx->shm_height; row++) {
            memcpy(shm_image_ptr->data + (dest_y + row) * shm_image_ptr->bytes_per_line + dest_x,
                   src_pixels + (src_y + row) * src_pitch + src_x,
                   width);
        }

        /* Blit to window */
        XShmPutImage(ctx->x_display, ctx->x_window, (GC)ctx->x_gc, shm_image_ptr,
                     dest_x, dest_y, dest_x, dest_y, width, height, False);
        XSync(ctx->x_display, False);
    }
}

void sparc_fb_window_update(sparc_fb_context *ctx,
                            const unsigned char *pixels, int pitch,
                            int width, int height)
{
    sparc_fb_window_put(ctx, pixels, pitch, 0, 0, 0, 0, width, height);
}

/* ================================================================
 * Runtime video mode switching
 *
 * THC timing registers are NOT accessible via the /dev/fb mmap on
 * 8-bit TCX (Sun deliberately blocks it).  We access them through
 * the sst_fbctl kernel module which does ioctl read/write of kernel
 * virtual addresses.  The THC kva is discovered by walking the
 * Solaris softstate linked list via /dev/kmem + adb.
 *
 * ICS2572 pixel clock is programmed via the BT458 DAC command
 * register which IS accessible via /dev/fb mmap at 0x70002000.
 * ================================================================ */

/* Discover the THC kernel virtual address by walking Solaris softstate.
 * Procedure: adb → statep → *statep → *head → inst0+0xa0 → THC kva.
 * Returns 0 on failure. */
static unsigned int sparc_fb_find_thc_kva(void)
{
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
            char *value_str = colon + 1;
            while (*value_str == ' ' || *value_str == '\t') value_str++;
            sscanf(value_str, "%lx", &statep_addr);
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

/* Read a THC timing register via sst_fbctl ioctl */
static int kva_read32(sparc_fb_context *ctx, unsigned int kva,
                      unsigned int *value)
{
    struct sst_fbctl_req req;
    req.address = kva;
    req.value = 0;
    if (ioctl(ctx->kva_fd, SST_FBCTL_READ32, &req) < 0) return -1;
    *value = req.value;
    return 0;
}

/* Write a THC timing register via sst_fbctl ioctl */
static int kva_write32(sparc_fb_context *ctx, unsigned int kva,
                       unsigned int value)
{
    struct sst_fbctl_req req;
    req.address = kva;
    req.value = value;
    if (ioctl(ctx->kva_fd, SST_FBCTL_WRITE32, &req) < 0) return -1;
    return 0;
}

/* Write to BT458 DAC register (byte offset from DAC mmap base).
 * DAC mmap at 0x70002000 IS accessible from userland. */
static void dac_write(sparc_fb_context *ctx, int byte_offset,
                      unsigned int value)
{
    volatile unsigned int *reg =
        (volatile unsigned int *)((char *)ctx->dac_base + byte_offset);
    *reg = value;
}

/* ================================================================
 * BT458 palette upload
 *
 *   - Write starting index to DAC_ADDRESS (value in bits [31:24]).
 *   - Write R, G, B bytes to DAC_COLOR_DATA (each in bits [31:24]).
 *   - The BT458 auto-increments after every third data write.
 *   - Overlay palette uses DAC_OVERLAY_DATA (4 entries).
 * ================================================================ */

int sparc_fb_set_palette(sparc_fb_context *ctx,
                         int start, int count,
                         const unsigned char *rgb)
{
    int entry_index;

    if (!ctx || !ctx->have_dac || !rgb) return -1;
    if (start < 0 || count < 0 || start + count > 256) return -1;
    if (count == 0) return 0;

    dac_write(ctx, DAC_ADDRESS, ((unsigned int)start & 0xFF) << 24);

    for (entry_index = 0; entry_index < count; entry_index++) {
        unsigned int r = rgb[entry_index * 3 + 0];
        unsigned int g = rgb[entry_index * 3 + 1];
        unsigned int b = rgb[entry_index * 3 + 2];
        dac_write(ctx, DAC_COLOR_DATA, r << 24);
        dac_write(ctx, DAC_COLOR_DATA, g << 24);
        dac_write(ctx, DAC_COLOR_DATA, b << 24);
    }
    return 0;
}

int sparc_fb_set_palette_entry(sparc_fb_context *ctx,
                               int index,
                               unsigned char r,
                               unsigned char g,
                               unsigned char b)
{
    unsigned char rgb[3];
    rgb[0] = r; rgb[1] = g; rgb[2] = b;
    return sparc_fb_set_palette(ctx, index, 1, rgb);
}

int sparc_fb_set_overlay_palette(sparc_fb_context *ctx,
                                 const unsigned char *rgb12)
{
    int entry_index;

    if (!ctx || !ctx->have_dac || !rgb12) return -1;

    dac_write(ctx, DAC_ADDRESS, 0);

    for (entry_index = 0; entry_index < 4; entry_index++) {
        unsigned int r = rgb12[entry_index * 3 + 0];
        unsigned int g = rgb12[entry_index * 3 + 1];
        unsigned int b = rgb12[entry_index * 3 + 2];
        dac_write(ctx, DAC_OVERLAY_DATA, r << 24);
        dac_write(ctx, DAC_OVERLAY_DATA, g << 24);
        dac_write(ctx, DAC_OVERLAY_DATA, b << 24);
    }
    return 0;
}

/* Validated hardware modes are owned by tcx-mode-run, outside the game.
 * This replaces the obsolete DAC-command clock path and guessed registers.
 * No supervisor means no hardware writes and an ordinary bordered display. */
int sparc_fb_set_mode(sparc_fb_context *ctx, int width, int height)
{
    int actual_w, actual_h;
    if (!ctx || width <= 0 || height <= 0 ||
        sst_tcx_request_mode((unsigned int)width, (unsigned int)height,
                             &actual_w, &actual_h) < 0)
        return -1;
    ctx->fb_width = actual_w;
    ctx->fb_height = actual_h;
    ctx->fb_linebytes = actual_w;
    /* Guardian performs physical restore only after every game fd is closed. */
    ctx->mode_switched = 0;
    return 0;
}

int sparc_fb_restore_mode(sparc_fb_context *ctx)
{
    if (!ctx) return -1;
    ctx->mode_switched = 0;
    return 0; /* Hardware restoration belongs to the supervising process. */
}

/* ================================================================
 * THC vertical-only windowing — STOCK-ROM ALTERNATIVE to mode switching
 *
 * sparc_fb_set_mode() (above) is the proper mode-change path that
 * reprograms the ICS2572 pixel clock. That requires the strapping
 * register to be writable, which on the stock SS4 OBP is hardware
 * write-locked at runtime (see project_ics2572_2026_04_27_session.md).
 * A patched OBP that leaves strapping writable will make set_mode work.
 *
 * Until that ROM patch lands, this windowing path is the alternative:
 * it shrinks only the VERTICAL active video region while keeping pixel
 * clock and horizontal timing untouched. The monitor sees no mode
 * change, refresh stays at ~76 Hz, no "out of frequency" risk.
 *
 * Empirical findings on real SS4 hardware (2026-04-27):
 *   - Writing hde to constrain horizontal does NOT actually narrow what
 *     the THC reads — visible width stays at full ~1112 px regardless
 *   - Writing vds to raise the vertical start DOES constrain the THC
 *     to read fewer scanlines per frame (real bandwidth save)
 *   - vde MUST stay at original (936) to preserve vtotal/refresh
 *
 * Strategy: keep hds/hde at original full-width values; only change
 * vds to make the visible region 'win_height' lines, anchored to the
 * bottom of the original active area (since vde must stay = 936).
 *
 * VRAM layout after windowing:
 *   Rows 0..(win_height-1):    visible (THC reads these)
 *   Rows win_height..899:      OFFSCREEN (not read by THC)
 *
 * The user will need to press the monitor's AUTO-ADJUST button after
 * applying the window to recenter the visible region vertically.
 * ================================================================ */

int sparc_fb_set_window(sparc_fb_context *ctx,
                        int win_width, int win_height)
{
    unsigned int orig_vds_lines, orig_vde_lines;
    unsigned int orig_visible_lines;
    unsigned int new_vds;

    /* Unused: horizontal windowing has no effect on real SS4 hardware
     * (proven 2026-04-27 by visible-marker test — markers past hde still
     * appeared on the monitor). Caller passes win_width for API symmetry
     * but it's logged only. */
    (void)win_width;

    if (!ctx->have_kva || ctx->thc_kva == 0)
        return -1;

    if (ctx->window_active)
        return -1;  /* already windowed; restore first */

    /* Save current THC timing for later restore. We only modify vds,
     * but save all four for safety in case future hardware variants
     * respect the horizontal registers too. */
    if (kva_read32(ctx, ctx->thc_kva + THC_HDS,
                   &ctx->saved_window_hds) < 0) return -1;
    if (kva_read32(ctx, ctx->thc_kva + THC_HDE,
                   &ctx->saved_window_hde) < 0) return -1;
    if (kva_read32(ctx, ctx->thc_kva + THC_VDS,
                   &ctx->saved_window_vds) < 0) return -1;
    if (kva_read32(ctx, ctx->thc_kva + THC_VDE,
                   &ctx->saved_window_vde) < 0) return -1;
    if (kva_read32(ctx, ctx->thc_kva + THC_HCMISC,
                   &ctx->saved_window_hcmisc) < 0) return -1;

    if (ctx->saved_window_hcmisc == 0 ||
        ctx->saved_window_hcmisc == 0xffffffff)
        return -1;

    orig_vds_lines = ctx->saved_window_vds;
    orig_vde_lines = ctx->saved_window_vde;

    if (orig_vde_lines <= orig_vds_lines)
        return -1;

    orig_visible_lines = orig_vde_lines - orig_vds_lines;

    if ((unsigned int)win_height > orig_visible_lines)
        return -1;  /* requested height larger than original visible */

    /* Bottom-anchored: keep vde at saved value (preserves vtotal/refresh),
     * raise vds to make visible region exactly win_height scanlines.
     * vds also controls where in VRAM the THC starts reading — but our
     * empirical testing showed the THC reads VRAM rows 0..(win_height-1)
     * mapped to scan lines vds..vde, so VRAM addressing for game pixels
     * is at row 0 (no Y offset needed). */
    new_vds = orig_vde_lines - (unsigned int)win_height;

    /* Blank video during change */
    kva_write32(ctx, ctx->thc_kva + THC_HCMISC,
                ctx->saved_window_hcmisc & ~THC_HCMISC_VIDEO);

    /* Only write VDS — leave hds, hde, vde at their saved values */
    kva_write32(ctx, ctx->thc_kva + THC_VDS, new_vds);

    /* Pulse RESET to latch */
    kva_write32(ctx, ctx->thc_kva + THC_HCMISC,
                ctx->saved_window_hcmisc | THC_HCMISC_RESET);
    usleep(1000);

    /* Unblank */
    kva_write32(ctx, ctx->thc_kva + THC_HCMISC,
                ctx->saved_window_hcmisc | THC_HCMISC_VIDEO
                                         | THC_HCMISC_SYNCEN);

    /* Game pixels go at VRAM[y * fb_linebytes + x] for y=0..win_height-1.
     * Horizontal offset is 0 (hds unchanged → VRAM column 0 maps to
     * leftmost visible pixel). */
    ctx->window_offset_x = 0;
    ctx->window_offset_y = 0;
    ctx->window_visible_width = ctx->fb_width;  /* full width — hde doesn't constrain */
    ctx->window_visible_height = win_height;
    ctx->window_active = 1;
    usleep(50000);
    return 0;
}

int sparc_fb_restore_window(sparc_fb_context *ctx)
{
    if (!ctx->have_kva || ctx->thc_kva == 0)
        return -1;

    if (!ctx->window_active)
        return -1;

    /* Zero the rows that are about to become visible again. Otherwise
     * whatever the caller cached in the offscreen strip would suddenly
     * show up on the monitor. */
    if (ctx->fb_memory && ctx->window_visible_height > 0 &&
        ctx->window_visible_height < ctx->fb_height) {
        unsigned char *bottom = ctx->fb_memory
            + (unsigned long)ctx->window_visible_height
            * (unsigned long)ctx->fb_linebytes;
        size_t bytes = (size_t)(ctx->fb_height - ctx->window_visible_height)
                       * (size_t)ctx->fb_linebytes;
        memset(bottom, 0, bytes);
    }

    /* Blank during restore */
    kva_write32(ctx, ctx->thc_kva + THC_HCMISC,
                ctx->saved_window_hcmisc & ~THC_HCMISC_VIDEO);

    /* Restore VDS and VDE.  The bottom-anchored set_window only
     * changes vds; the centered set_window_centered changes both.
     * Writing the saved vde value when it wasn't changed is a no-op,
     * so this is safe for either path. */
    kva_write32(ctx, ctx->thc_kva + THC_VDS, ctx->saved_window_vds);
    kva_write32(ctx, ctx->thc_kva + THC_VDE, ctx->saved_window_vde);

    /* Latch */
    kva_write32(ctx, ctx->thc_kva + THC_HCMISC,
                ctx->saved_window_hcmisc | THC_HCMISC_RESET);
    usleep(1000);

    /* Restore full HCMISC (including VIDEO bit) */
    kva_write32(ctx, ctx->thc_kva + THC_HCMISC, ctx->saved_window_hcmisc);

    ctx->window_active = 0;
    usleep(50000);
    return 0;
}

/* ================================================================
 * Centered windowing — shift both vds and vde together so the active
 * video region sits in the middle of the original 1152x900 active
 * area instead of being bottom-anchored.  vtotal (refresh) is in a
 * different register family and stays untouched, so the monitor still
 * sees 76 Hz sync — only the active-video sub-window moves.
 *
 * The empirical claim that "THC reads VRAM rows 0..(win_height-1)
 * regardless of vds" was established for bottom-anchored windowing.
 * This function inherits that assumption; if centering turns out to
 * shift the VRAM read base, the test harness (thc_window_test) will
 * show it as the painted gradient drifting up/down inside the visible
 * region, and we'll add a window_offset_y compensation here.
 * ================================================================ */
int sparc_fb_set_window_centered(sparc_fb_context *ctx,
                                 int win_width, int win_height)
{
    unsigned int orig_vds_lines, orig_vde_lines;
    unsigned int orig_visible_lines;
    unsigned int new_vds, new_vde;
    unsigned int shrink;

    (void)win_width;  /* horizontal windowing has no effect on real HW */

    if (!ctx->have_kva || ctx->thc_kva == 0)
        return -1;
    if (ctx->window_active)
        return -1;

    if (kva_read32(ctx, ctx->thc_kva + THC_HDS,
                   &ctx->saved_window_hds) < 0) return -1;
    if (kva_read32(ctx, ctx->thc_kva + THC_HDE,
                   &ctx->saved_window_hde) < 0) return -1;
    if (kva_read32(ctx, ctx->thc_kva + THC_VDS,
                   &ctx->saved_window_vds) < 0) return -1;
    if (kva_read32(ctx, ctx->thc_kva + THC_VDE,
                   &ctx->saved_window_vde) < 0) return -1;
    if (kva_read32(ctx, ctx->thc_kva + THC_HCMISC,
                   &ctx->saved_window_hcmisc) < 0) return -1;

    if (ctx->saved_window_hcmisc == 0 ||
        ctx->saved_window_hcmisc == 0xffffffff)
        return -1;

    orig_vds_lines = ctx->saved_window_vds;
    orig_vde_lines = ctx->saved_window_vde;

    if (orig_vde_lines <= orig_vds_lines)
        return -1;

    orig_visible_lines = orig_vde_lines - orig_vds_lines;

    if ((unsigned int)win_height > orig_visible_lines)
        return -1;

    /* LCD floor — see SPARC_FB_MIN_WIN_HEIGHT in sparc_fb.h.  Callers
     * should clamp before calling, but enforce here as a safety net so
     * we never write a vds/vde combo the LCD can't lock to. */
    if (win_height < SPARC_FB_MIN_WIN_HEIGHT)
        return -1;

    shrink  = orig_visible_lines - (unsigned int)win_height;
    new_vds = orig_vds_lines + shrink / 2;
    new_vde = new_vds + (unsigned int)win_height;

    {
        /* Optional "force LCD relock" path: kill VIDEO + SYNCEN entirely
         * for SST_THC_BLANK_MS milliseconds before applying the new mode.
         * Most LCD input-side detectors re-engage their auto-mode-detect
         * if they see >2-3 s of no sync, so this is a way to push the
         * LCD off its committed mode and into a fresh re-lock with the
         * new active region.  Set to 0 (default) to keep the original
         * minimal-blank behaviour. */
        unsigned int hcmisc_blank = ctx->saved_window_hcmisc
                                    & ~(THC_HCMISC_VIDEO | THC_HCMISC_SYNCEN);
        unsigned int hcmisc_video = ctx->saved_window_hcmisc & ~THC_HCMISC_VIDEO;
        const char *blank_ms_env = getenv("SST_THC_BLANK_MS");
        int blank_ms = blank_ms_env ? atoi(blank_ms_env) : 0;

        if (blank_ms > 0) {
            /* Sync-off blank — LCD loses signal entirely. */
            kva_write32(ctx, ctx->thc_kva + THC_HCMISC, hcmisc_blank);
            usleep((unsigned int)blank_ms * 1000u);
        } else {
            /* Original short blank — just video off. */
            kva_write32(ctx, ctx->thc_kva + THC_HCMISC, hcmisc_video);
        }

        /* Both vds and vde shift to center the active region */
        kva_write32(ctx, ctx->thc_kva + THC_VDS, new_vds);
        kva_write32(ctx, ctx->thc_kva + THC_VDE, new_vde);

        /* Pulse RESET to latch */
        kva_write32(ctx, ctx->thc_kva + THC_HCMISC,
                    ctx->saved_window_hcmisc | THC_HCMISC_RESET);
        usleep(1000);

        /* Unblank with full sync — if we did the long blank above, this
         * is the moment the LCD sees a fresh signal at the new mode. */
        kva_write32(ctx, ctx->thc_kva + THC_HCMISC,
                    ctx->saved_window_hcmisc | THC_HCMISC_VIDEO
                                             | THC_HCMISC_SYNCEN);
    }

    ctx->window_offset_x = 0;
    ctx->window_offset_y = 0;
    ctx->window_visible_width = ctx->fb_width;
    ctx->window_visible_height = win_height;
    ctx->window_active = 1;
    usleep(50000);
    return 0;
}

/* ================================================================
 * Letterbox detection — find leading and trailing all-zero rows.
 *
 * Cheap because each row scan early-exits on the first non-zero byte.
 * For a typical small letterbox (40 native rows) the total work is
 * (top + bot + a few interior_first_pixel checks) * width bytes.
 *
 * Caller passes 8-bit indexed buffer; "zero" means palette index 0,
 * which is conventionally black.  If a particular game's palette[0]
 * isn't black, this misdetects, and the caller should disable
 * detection on that engine.
 * ================================================================ */
void sparc_fb_detect_letterbox(const unsigned char *buf,
                               int width, int height, int pitch,
                               int *top, int *bottom)
{
    int row, col, top_count = 0, bot_count = 0;

    if (top)    *top    = 0;
    if (bottom) *bottom = 0;
    if (!buf || width <= 0 || height <= 0 || pitch < width)
        return;

    /* Top: scan rows 0, 1, 2, ... while each is all-zero. */
    for (row = 0; row < height; row++) {
        const unsigned char *p = buf + (size_t)row * (size_t)pitch;
        int row_is_zero = 1;
        for (col = 0; col < width; col++) {
            if (p[col] != 0) { row_is_zero = 0; break; }
        }
        if (!row_is_zero) break;
        top_count++;
    }

    /* Bottom: scan rows (height-1), (height-2), ... while each is
     * all-zero, but stop before crossing the top zone — otherwise an
     * entirely-black frame would report top=height and bot=height. */
    for (row = height - 1; row > top_count; row--) {
        const unsigned char *p = buf + (size_t)row * (size_t)pitch;
        int row_is_zero = 1;
        for (col = 0; col < width; col++) {
            if (p[col] != 0) { row_is_zero = 0; break; }
        }
        if (!row_is_zero) break;
        bot_count++;
    }

    /* Guard against the all-zero-frame case (palette init, fade-out
     * mid-scene): if top + bot would consume the whole buffer, return
     * (0, 0) so the caller keeps the previous active region. */
    if (top_count + bot_count >= height) {
        top_count = 0;
        bot_count = 0;
    }

    if (top)    *top    = top_count;
    if (bottom) *bottom = bot_count;
}

/* ================================================================
 * Hardware cursor (TCX THC registers)
 * ================================================================ */

void sparc_fb_set_cursor(sparc_fb_context *ctx,
                         const unsigned int *bitmap,
                         const unsigned int *mask)
{
    int row_index;
    if (!ctx->have_thc || !ctx->thc_base)
        return;

    /* Write 32 rows of mask plane (THC_CURSMASK at offset 0x900) */
    for (row_index = 0; row_index < 32; row_index++) {
        volatile unsigned int *mask_register =
            (volatile unsigned int *)((char *)ctx->thc_base + THC_CURSMASK + row_index * 4);
        *mask_register = mask ? mask[row_index] : 0;
    }

    /* Write 32 rows of bitmap plane (THC_CURSBITS at offset 0x980) */
    for (row_index = 0; row_index < 32; row_index++) {
        volatile unsigned int *bits_register =
            (volatile unsigned int *)((char *)ctx->thc_base + THC_CURSBITS + row_index * 4);
        *bits_register = bitmap ? bitmap[row_index] : 0;
    }
}

void sparc_fb_move_cursor(sparc_fb_context *ctx, int cursor_x, int cursor_y)
{
    if (!ctx->have_thc || !ctx->thc_base)
        return;

    /* THC_CURSXY: upper 16 bits = X, lower 16 bits = Y */
    volatile unsigned int *cursxy_register =
        (volatile unsigned int *)((char *)ctx->thc_base + THC_CURSXY);
    *cursxy_register = ((cursor_x & 0xFFFF) << 16) | (cursor_y & 0xFFFF);
}

void sparc_fb_show_cursor(sparc_fb_context *ctx, int visible)
{
    if (!ctx->have_thc || !ctx->thc_base)
        return;

    if (!visible) {
        /* Move cursor off-screen to hide it */
        sparc_fb_move_cursor(ctx, -32, -32);
    }
}

#endif /* _XLIB_H_ */
