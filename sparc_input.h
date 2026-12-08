/*
 * sparc_input — raw input device library for Solaris 7 SPARC
 *
 * Reads /dev/kbd and /dev/mouse (Sun Firm_event / VUID protocol) directly,
 * plus a serial gamepad layer for a small NES-controller-to-RS232 adapter
 * (microcontroller strobes the NES shift register, streams bytes over
 * /dev/ttya or /dev/ttyb). No existing standard defines the on-wire
 * format, so sparc_input defines the contract the adapter firmware
 * must match:
 *
 *   Line:    9600 8N1, no flow control, TTL→RS-232 level-shifted
 *   Framing: one byte per 16 ms (~60 Hz), adapter streams autonomously
 *   Byte:    bit0=A  bit1=B  bit2=Select bit3=Start
 *            bit4=Up bit5=Down bit6=Left  bit7=Right
 *            1 = pressed, 0 = released, 0x00 = all released (idle)
 *
 * Each received byte is diffed against the prior state and emitted as
 * per-button SPARC_INPUT_EV_GAMEPAD_BUTTON events (press/release). D-pad
 * is reported as buttons, not analog axes — matches NES semantics.
 *
 * Intended as the input side of a no-X11 stack pairing with sparc_fb's
 * RAW_FB / DGA modes.
 *
 * No threading; caller drives sparc_input_poll() from its main loop.
 */

#ifndef SPARC_INPUT_H
#define SPARC_INPUT_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sparc_input_context sparc_input_context;

/* Init flags — bitmask, OR together. */
#define SPARC_INPUT_OPEN_KEYBOARD  0x01
#define SPARC_INPUT_OPEN_MOUSE     0x02
#define SPARC_INPUT_OPEN_GAMEPAD   0x04
#define SPARC_INPUT_OPEN_ALL       (SPARC_INPUT_OPEN_KEYBOARD | \
                                    SPARC_INPUT_OPEN_MOUSE | \
                                    SPARC_INPUT_OPEN_GAMEPAD)

typedef enum {
    SPARC_INPUT_EV_NONE = 0,
    SPARC_INPUT_EV_KEY_DOWN,
    SPARC_INPUT_EV_KEY_UP,
    SPARC_INPUT_EV_MOUSE_MOTION,    /* relative dx/dy */
    SPARC_INPUT_EV_MOUSE_BUTTON,    /* pressed = 1 down, 0 up */
    SPARC_INPUT_EV_GAMEPAD_AXIS,    /* axis index + value */
    SPARC_INPUT_EV_GAMEPAD_BUTTON,  /* button index + pressed */
    SPARC_INPUT_EV_VT_RELEASE       /* user wants to leave fullscreen */
} sparc_input_event_type;

/*
 * Sun keycodes are passed through verbatim in key.sun_keycode. Toolkit
 * layers (e.g. an SDL2 sparcfb video driver) own the keymap translation
 * to their own keycode space — sparc_input stays toolkit-agnostic.
 */
typedef struct {
    sparc_input_event_type type;
    unsigned int           timestamp_ms;
    union {
        struct { int sun_keycode; }            key;
        struct { int dx, dy; }                 motion;
        struct { int button; int pressed; }    button;
        struct { int axis; int value; }        axis;       /* -32768..32767 */
        struct { int button; int pressed; }    pad_button;
    } u;
} sparc_input_event;

/*
 * Open the requested device set. Devices that fail to open are silently
 * skipped (e.g. no mouse attached); only a hard allocation failure returns
 * non-zero. *out is set on success.
 */
int  sparc_input_init(sparc_input_context **out, unsigned flags);

/*
 * Restore device modes (keyboard back to TR_ASCII, etc.) and free.
 * Safe to call with NULL.
 */
void sparc_input_shutdown(sparc_input_context *ctx);

/*
 * Drain one event into *ev. Returns:
 *   1  — event filled
 *   0  — no events pending
 *  -1  — fatal error (device disappeared, etc.)
 */
int  sparc_input_poll(sparc_input_context *ctx, sparc_input_event *ev);

/*
 * Fill fds[] with the file descriptors sparc_input is reading, up to max.
 * Returns the count written. Lets callers select()/poll() to sleep
 * efficiently instead of busy-polling.
 */
int  sparc_input_get_fds(const sparc_input_context *ctx, int *fds, int max);

#ifdef __cplusplus
}
#endif

#endif /* SPARC_INPUT_H */
