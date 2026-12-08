/*
 * dga/dga.h — Minimal DGA (Direct Graphics Access) header for cross-compilation
 *
 * Provides the subset of the Sun DGA API used by sparc_fb and SDL2's sparcfb backend.
 * The actual libdga.so is on the Solaris target at /usr/openwin/lib/.
 *
 * Type definitions here must match what sparc_fb.h forward-declares.
 */

#ifndef _DGA_H
#define _DGA_H

#include <X11/Xlib.h>

typedef struct dga_window *Dga_window;
typedef unsigned long Dga_token;

/* Library initialization */
extern void DGA_INIT(void);

/* Grab/ungrab a window for DGA access */
extern Dga_window dga_win_grab(int device_file_descriptor, Dga_token token);
extern int dga_win_ungrab(Dga_window window_handle, int flush);

/* Window geometry and visibility */
extern int dga_win_bbox(Dga_window window_handle,
                        int *origin_x, int *origin_y,
                        int *extent_width, int *extent_height);
extern int dga_win_empty(Dga_window window_handle);

/* Lock/unlock for safe drawing.
 * Solaris 7 libdga.so does NOT export dga_win_lock/dga_win_unlock.
 * The actual symbols are _dga_winlockat (lock) and _dga_winlockdt (unlock),
 * but calling them crashes (different calling convention or internal-only).
 *
 * For fullscreen override_redirect windows (our use case), the X server
 * won't be drawing into the window, so locking is unnecessary.
 * Use XGrabServer/XUngrabServer if synchronization is ever needed. */
#define DGA_WIN_LOCK(window_handle)   ((void)0)
#define DGA_WIN_UNLOCK(window_handle) ((void)0)
#define dga_win_lock(window_handle)   ((void)0)
#define dga_win_unlock(window_handle) ((void)0)

/* X11 DGA extension */
extern Dga_token XDgaGrabWindow(Display *display_handle, Window window_id);
extern int XDgaUnGrabWindow(Display *display_handle, Window window_id);

#endif /* _DGA_H */
