/*
 * sparc_input — raw input device library for Solaris 7 SPARC.
 *
 * Keyboard path implemented via /dev/kbd in TR_UNTRANS_EVENT mode so the
 * kernel delivers raw Firm_event structs (Sun key station numbers, no
 * ASCII translation). The caller's parent tty layer is untouched; we
 * restore the prior translate mode in sparc_input_shutdown() so the
 * login shell isn't left with a dead keyboard if the app crashes after
 * a clean shutdown.
 *
 * Mouse and serial-gamepad paths are still stubbed.
 */

#include "sparc_input.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

#include <sys/kbd.h>
#include <sys/kbio.h>
#include <sys/vuid_event.h>
#include <termios.h>

#define KBD_DEVICE       "/dev/kbd"
#define MOUSE_DEVICE     "/dev/mouse"
#define GAMEPAD_DEFAULT  "/dev/ttyb"
#define GAMEPAD_ENV      "SPARC_INPUT_GAMEPAD_DEVICE"

/* Sun Type 4/5 keystation numbers for the lock keys (used by the
 * KIOCSLED toggle in kbd_poll).  Caps Lock keystation on Sun Type 5
 * is TBD — physical layout differs from PC; needs on-hardware capture
 * before we wire LED_CAPS_LOCK toggling. */
#define SPARC_KBD_KS_NUM_LOCK    0x62

struct sparc_input_context {
    unsigned flags;

    int      kbd_fd;
    int      kbd_saved_translate;   /* prior KIOCGTRANS value, for restore */
    int      kbd_translate_saved;   /* 1 once we've captured it */
    int      kbd_saved_direct;      /* prior KIOCGDIRECT value, for restore */
    int      kbd_direct_saved;      /* 1 once we've captured it */
    char     kbd_saved_leds;        /* prior KIOCGLED value, for restore */
    int      kbd_leds_saved;        /* 1 once we've captured it */
    char     kbd_leds;              /* current LED state we've programmed */

    int      mouse_fd;

    int      gamepad_fd;
    struct termios gamepad_saved_tio;
    int      gamepad_tio_saved;
    unsigned char gamepad_last_state;   /* last full byte seen */
    unsigned char gamepad_pending_diff; /* bits still to emit */
    unsigned char gamepad_pending_new;  /* new state for those bits */
};

static unsigned int firm_event_timestamp_ms(const Firm_event *fe)
{
    return (unsigned int)(fe->time.tv_sec * 1000u +
                          fe->time.tv_usec / 1000u);
}

static int kbd_open(sparc_input_context *ctx)
{
    /* O_SYNC matches what Xsun opens /dev/kbd with; some driver paths
     * only publish events to synchronous openers. */
    int fd = open(KBD_DEVICE, O_RDWR | O_SYNC | O_NONBLOCK);
    if (fd < 0) {
        return -1;
    }

    int saved_direct = 0;
    if (ioctl(fd, KIOCGDIRECT, &saved_direct) == 0) {
        ctx->kbd_saved_direct = saved_direct;
        ctx->kbd_direct_saved = 1;
    }

    /* KIOCSDIRECT(1) is the step the Solaris 7 Xsun does that sparc_input
     * was missing — without it, /dev/kbd reads return zero events even
     * after KIOCTRANS(TR_UNTRANS_EVENT). The default path routes kbd
     * events through conskbd to /dev/console; direct mode sends them
     * straight to the opener of /dev/kbd. */
    int direct = 1;
    if (ioctl(fd, KIOCSDIRECT, &direct) < 0) {
        /* Not fatal — older Solaris may not need this. */
    }

    int saved = 0;
    if (ioctl(fd, KIOCGTRANS, &saved) == 0) {
        ctx->kbd_saved_translate = saved;
        ctx->kbd_translate_saved = 1;
    }

    int mode = TR_UNTRANS_EVENT;
    if (ioctl(fd, KIOCTRANS, &mode) < 0) {
        close(fd);
        return -1;
    }

    /* Snapshot the current LED state so we can restore it on shutdown,
     * and use it as the starting value for our KIOCSLED-driven toggle.
     * In TR_UNTRANS_EVENT mode the kernel no longer auto-updates Num/
     * Caps/Scroll/Compose LEDs on key press — we own LED state until
     * we put translate mode back. */
    char saved_leds = 0;
    if (ioctl(fd, KIOCGLED, &saved_leds) == 0) {
        ctx->kbd_saved_leds = saved_leds;
        ctx->kbd_leds_saved = 1;
        ctx->kbd_leds       = saved_leds;
    }

    ctx->kbd_fd = fd;
    return 0;
}

static void kbd_close(sparc_input_context *ctx)
{
    /* Optional diagnostic — gated by SPARC_INPUT_DEBUG=1 so the
     * default path is silent (otherwise these lines land on the LCD
     * console as garbage when stderr isn't redirected to a file). */
    if (getenv("SPARC_INPUT_DEBUG") && !strcmp(getenv("SPARC_INPUT_DEBUG"), "1")) {
        fprintf(stderr, "sparc_input: kbd_close called, fd=%d, "
                        "saved_translate=%d, saved_direct=%d\n",
                ctx->kbd_fd, ctx->kbd_saved_translate, ctx->kbd_saved_direct);
        fflush(stderr);
    }
    if (ctx->kbd_fd < 0) {
        return;
    }
    /* The "saved" values are what the kbd looked like when we opened it.
     * If a prior client crashed (or exited via a path that skipped our
     * recovery handlers), the kbd was inherited in our own grabbed
     * state — KIOCSDIRECT(1) + KIOCTRANS(TR_UNTRANS_EVENT) — and
     * "restoring" that on close just leaves the next session locked out
     * of the console.  TR_UNTRANS_EVENT is exclusively ours; nothing
     * else on Solaris 7 sets it.  When we detect that signature, fall
     * back to the kernel defaults instead of the inherited values
     * (matches what kbd_reset writes manually). */
    int restore_translate = ctx->kbd_translate_saved
                            ? ctx->kbd_saved_translate : TR_ASCII;
    int restore_direct    = ctx->kbd_direct_saved
                            ? ctx->kbd_saved_direct : 0;
    if (ctx->kbd_translate_saved
        && ctx->kbd_saved_translate == TR_UNTRANS_EVENT) {
        restore_translate = TR_ASCII;
        restore_direct    = 0;
    }
    (void)ioctl(ctx->kbd_fd, KIOCTRANS,  &restore_translate);
    (void)ioctl(ctx->kbd_fd, KIOCSDIRECT, &restore_direct);
    if (ctx->kbd_leds_saved) {
        char leds = ctx->kbd_saved_leds;
        (void)ioctl(ctx->kbd_fd, KIOCSLED, &leds);
    }
    close(ctx->kbd_fd);
    ctx->kbd_fd = -1;
    ctx->kbd_translate_saved = 0;
    ctx->kbd_direct_saved = 0;
    ctx->kbd_leds_saved = 0;
}

static int mouse_open(sparc_input_context *ctx)
{
    int fd = open(MOUSE_DEVICE, O_RDONLY | O_NONBLOCK);
    if (fd < 0) {
        return -1;
    }

    /* /dev/mouse returns Firm_events by default on Solaris, but be explicit
     * in case a previous consumer left it in a different VUID format. */
    int format = VUID_FIRM_EVENT;
    (void)ioctl(fd, VUIDSFORMAT, &format);

    ctx->mouse_fd = fd;
    return 0;
}

static void mouse_close(sparc_input_context *ctx)
{
    if (ctx->mouse_fd < 0) {
        return;
    }
    close(ctx->mouse_fd);
    ctx->mouse_fd = -1;
}

static int mouse_poll(sparc_input_context *ctx, sparc_input_event *ev)
{
    if (ctx->mouse_fd < 0) {
        return 0;
    }

    Firm_event fe;
    ssize_t n = read(ctx->mouse_fd, &fe, sizeof(fe));
    {
        static int mp_debug = -1;
        if (mp_debug < 0) {
            const char *e = getenv("SPARCFB_DEBUG_MOUSE");
            mp_debug = (e && !strcmp(e, "1")) ? 1 : 0;
        }
        if (mp_debug && n > 0) {
            static int mp_n = 0;
            if (mp_n < 30 || (mp_n % 50) == 0)
                fprintf(stderr, "sparc_input mouse_poll #%d: id=0x%x value=%d n=%zd\n",
                        mp_n, (unsigned)fe.id, (int)fe.value, n);
            mp_n++;
        }
    }
    if (n == (ssize_t)sizeof(fe)) {
        ev->timestamp_ms = firm_event_timestamp_ms(&fe);

        switch (fe.id) {
        case LOC_X_DELTA:
            ev->type        = SPARC_INPUT_EV_MOUSE_MOTION;
            ev->u.motion.dx = fe.value;
            ev->u.motion.dy = 0;
            return 1;
        case LOC_Y_DELTA:
            ev->type        = SPARC_INPUT_EV_MOUSE_MOTION;
            ev->u.motion.dx = 0;
            /* Sun firm_event LOC_Y_DELTA is positive when the mouse
             * moves AWAY from the user (OpenWindows "Y-up" convention).
             * Every modern toolkit (SDL, Qt, X11 XInput2) uses Y-down
             * screen coordinates; flip here so callers don't have to. */
            ev->u.motion.dy = -fe.value;
            return 1;
        case BUT(1): case BUT(2): case BUT(3):
        case BUT(4): case BUT(5): case BUT(6):
        case BUT(7): case BUT(8):
            ev->type              = SPARC_INPUT_EV_MOUSE_BUTTON;
            /* 0-based button index: BUT(1) (Sun left)   -> 0,
             *                      BUT(2) (Sun middle) -> 1,
             *                      BUT(3) (Sun right)  -> 2.
             * Matches SDL_BUTTON_LEFT=1/MIDDLE=2/RIGHT=3 after the
             * caller adds 1, or direct-indexes a 0-based table. */
            ev->u.button.button   = (int)(fe.id - BUT(1));
            ev->u.button.pressed  = (fe.value != 0);
            return 1;
        default:
            /* Unknown event id — skip by reporting "no event" so the
             * caller loops and we drain the next one next tick. */
            return 0;
        }
    }
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
        return 0;
    }
    if (n == 0) {
        return 0;
    }
    return -1;
}

static int gamepad_open(sparc_input_context *ctx)
{
    const char *path = getenv(GAMEPAD_ENV);
    if (!path || !*path) {
        path = GAMEPAD_DEFAULT;
    }

    int fd = open(path, O_RDONLY | O_NONBLOCK | O_NOCTTY);
    if (fd < 0) {
        return -1;
    }

    struct termios tio;
    if (tcgetattr(fd, &tio) == 0) {
        ctx->gamepad_saved_tio = tio;
        ctx->gamepad_tio_saved = 1;
    }

    struct termios raw;
    memset(&raw, 0, sizeof(raw));
    raw.c_cflag = CS8 | CREAD | CLOCAL;  /* 8N1, ignore modem lines */
    raw.c_iflag = IGNBRK | IGNPAR;
    raw.c_oflag = 0;
    raw.c_lflag = 0;                      /* raw: no ICANON, no ECHO */
    cfsetispeed(&raw, B9600);
    cfsetospeed(&raw, B9600);
    raw.c_cc[VMIN]  = 0;
    raw.c_cc[VTIME] = 0;                  /* non-blocking reads */

    if (tcsetattr(fd, TCSANOW, &raw) < 0) {
        close(fd);
        return -1;
    }

    ctx->gamepad_fd           = fd;
    ctx->gamepad_last_state   = 0;
    ctx->gamepad_pending_diff = 0;
    ctx->gamepad_pending_new  = 0;
    return 0;
}

static void gamepad_close(sparc_input_context *ctx)
{
    if (ctx->gamepad_fd < 0) {
        return;
    }
    if (ctx->gamepad_tio_saved) {
        (void)tcsetattr(ctx->gamepad_fd, TCSANOW, &ctx->gamepad_saved_tio);
    }
    close(ctx->gamepad_fd);
    ctx->gamepad_fd        = -1;
    ctx->gamepad_tio_saved = 0;
}

static int gamepad_poll(sparc_input_context *ctx, sparc_input_event *ev)
{
    if (ctx->gamepad_fd < 0) {
        return 0;
    }

    /* Drain any pending per-bit transitions from the previous byte first,
     * one event per poll call, so a single byte can fan out to up to 8
     * button events across successive calls. */
    if (ctx->gamepad_pending_diff != 0) {
        int bit = 0;
        while (bit < 8 &&
               (ctx->gamepad_pending_diff & (1u << bit)) == 0) {
            bit++;
        }
        ctx->gamepad_pending_diff &= (unsigned char)~(1u << bit);
        ev->type                 = SPARC_INPUT_EV_GAMEPAD_BUTTON;
        ev->u.pad_button.button  = bit;   /* 0=A, 1=B, ... 7=Right */
        ev->u.pad_button.pressed =
            (ctx->gamepad_pending_new & (1u << bit)) ? 1 : 0;
        return 1;
    }

    /* Drain to the newest byte — the adapter streams at ~60Hz, we don't
     * want stale state if the app loop was briefly slow. */
    unsigned char byte;
    unsigned char newest = ctx->gamepad_last_state;
    int           got    = 0;
    for (;;) {
        ssize_t n = read(ctx->gamepad_fd, &byte, 1);
        if (n == 1) {
            newest = byte;
            got    = 1;
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            break;
        }
        if (n == 0) {
            break;
        }
        return -1;
    }

    if (!got) {
        return 0;
    }

    unsigned char diff = newest ^ ctx->gamepad_last_state;
    ctx->gamepad_last_state = newest;
    if (diff == 0) {
        return 0;
    }
    ctx->gamepad_pending_diff = diff;
    ctx->gamepad_pending_new  = newest;

    /* Recurse once to emit the first transition from what we just latched. */
    return gamepad_poll(ctx, ev);
}

static int kbd_poll(sparc_input_context *ctx, sparc_input_event *ev)
{
    if (ctx->kbd_fd < 0) {
        return 0;
    }

    Firm_event fe;
    ssize_t n = read(ctx->kbd_fd, &fe, sizeof(fe));
    if (n == (ssize_t)sizeof(fe)) {
        ev->type = (fe.value == VKEY_UP)
                   ? SPARC_INPUT_EV_KEY_UP
                   : SPARC_INPUT_EV_KEY_DOWN;
        ev->timestamp_ms      = firm_event_timestamp_ms(&fe);
        ev->u.key.sun_keycode = fe.id;

        /* Toggle the keyboard LED on lock-key press.  TR_UNTRANS_EVENT
         * mode disables the kernel's auto-toggle, and SDL2 has no Sun
         * /dev/kbd LED path, so we drive it here.  Only Num Lock is
         * wired today (its keystation 0x62 is confirmed); Caps Lock,
         * Scroll Lock, Compose toggles will land once their Sun Type
         * 5 keystations are captured. */
        if (ev->type == SPARC_INPUT_EV_KEY_DOWN &&
            fe.id == SPARC_KBD_KS_NUM_LOCK) {
            ctx->kbd_leds ^= LED_NUM_LOCK;
            (void)ioctl(ctx->kbd_fd, KIOCSLED, &ctx->kbd_leds);
        }
        return 1;
    }
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
        return 0;
    }
    if (n == 0) {
        return 0;
    }
    /* Partial read or hard error — treat as fatal for this device. */
    return -1;
}

/* ================================================================
 * Crash-safe recovery
 *
 * /dev/kbd in TR_UNTRANS_EVENT mode isn't restored by kernel on process
 * death — a SIGKILL or unhandled fault leaves the console wedged (no
 * ASCII translation → sshd can't auth, dtlogin login prompt eats
 * keystrokes).  To make this usable in practice we:
 *
 *   1. stash a static pointer to the last-initialized context;
 *   2. register atexit(recovery_atexit) so normal exit, exit(3), and
 *      exit-from-SIGSEGV-via-abort() still restore;
 *   3. install SIGTERM/SIGINT/SIGHUP/SIGQUIT/SIGSEGV/SIGBUS/SIGABRT
 *      handlers that restore kbd mode before re-raising with the
 *      default action so the user sees a proper crash + recovered
 *      keyboard.
 *
 * SIGKILL (pkill -9 etc.) cannot be trapped — that path still wedges
 * the console and needs an external kbd-reset tool to recover.  But
 * this covers every normal exit + most crashes.
 * ================================================================ */

static sparc_input_context *g_recovery_ctx = NULL;

static void recovery_restore(void)
{
    sparc_input_context *ctx = g_recovery_ctx;
    if (!ctx) return;
    if (ctx->kbd_fd < 0) return;
    /* Same stuck-state escape as kbd_close — if we'd inherited a
     * crashed sparc_input client's state (DIRECT=1 + TR_UNTRANS_EVENT,
     * since TR_UNTRANS_EVENT is exclusively ours) and the saved value
     * is that signature, restoring it loops the keyboard back into the
     * grabbed state.  Fall back to the kernel defaults instead.
     * Async-signal-safe: ioctl is the only call, no fprintf here. */
    int restore_translate = ctx->kbd_translate_saved
                            ? ctx->kbd_saved_translate : TR_ASCII;
    int restore_direct    = ctx->kbd_direct_saved
                            ? ctx->kbd_saved_direct : 0;
    if (ctx->kbd_translate_saved
        && ctx->kbd_saved_translate == TR_UNTRANS_EVENT) {
        restore_translate = TR_ASCII;
        restore_direct    = 0;
    }
    (void)ioctl(ctx->kbd_fd, KIOCTRANS,  &restore_translate);
    (void)ioctl(ctx->kbd_fd, KIOCSDIRECT, &restore_direct);
    if (ctx->kbd_leds_saved) {
        char leds = ctx->kbd_saved_leds;
        (void)ioctl(ctx->kbd_fd, KIOCSLED, &leds);
    }
}

static void recovery_atexit(void)
{
    /* Optional diagnostic — gated like kbd_close's. */
    if (getenv("SPARC_INPUT_DEBUG") && !strcmp(getenv("SPARC_INPUT_DEBUG"), "1")) {
        sparc_input_context *ctx = g_recovery_ctx;
        fprintf(stderr, "sparc_input: recovery_atexit fired, ctx=%p%s\n",
                (void *)ctx, ctx ? "" : " (NULL — sparc_input_shutdown already ran)");
        fflush(stderr);
    }
    recovery_restore();
}

/* Stash the prior handler for each signal so we can chain to it after
 * doing our kbd-restore work.  The kbd-routing wedge is bad enough
 * that we install for *every* signal in the list — including ones
 * SDL/scummvm may have hooked first — and re-dispatch to the previous
 * handler so their own cleanup still runs. */
#define NUM_RECOVERY_SIGS 9
static struct sigaction g_prev_handlers[NUM_RECOVERY_SIGS];
static int g_prev_handler_valid[NUM_RECOVERY_SIGS];
static const int recovery_signals[NUM_RECOVERY_SIGS] = {
    SIGTERM, SIGINT, SIGHUP, SIGQUIT,
    SIGSEGV, SIGBUS, SIGABRT, SIGFPE, SIGILL,
};

static void recovery_signal(int signo)
{
    recovery_restore();
    /* Find the prior handler for this signal and chain to it, so SDL /
     * scummvm / app cleanup still runs after kbd routing is restored. */
    int i;
    for (i = 0; i < NUM_RECOVERY_SIGS; i++) {
        if (recovery_signals[i] == signo && g_prev_handler_valid[i]) {
            const struct sigaction *prev = &g_prev_handlers[i];
            if ((prev->sa_flags & SA_SIGINFO) && prev->sa_sigaction) {
                /* Old handler used sa_sigaction — minimal call without
                 * siginfo since we don't have the siginfo_t / context
                 * in a regular sa_handler callback.  Most callers will
                 * still get useful state. */
                prev->sa_sigaction(signo, NULL, NULL);
                return;
            }
            if (prev->sa_handler == SIG_DFL) {
                /* Default action — re-raise.  SA_RESETHAND flipped our
                 * handler to SIG_DFL already, so raise() lands on the
                 * default (terminate / core / etc.). */
                raise(signo);
                return;
            }
            if (prev->sa_handler == SIG_IGN) {
                /* Caller explicitly ignored the signal — respect that
                 * and just return.  The kbd is already restored. */
                return;
            }
            /* Custom handler — run it. */
            prev->sa_handler(signo);
            return;
        }
    }
    /* Signal not in our list (shouldn't happen) — re-raise default. */
    raise(signo);
}

static void install_recovery_handlers(sparc_input_context *ctx)
{
    g_recovery_ctx = ctx;
    atexit(recovery_atexit);

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = recovery_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESETHAND;  /* one-shot — avoids re-entry on re-raise */

    int i;
    for (i = 0; i < NUM_RECOVERY_SIGS; i++) {
        /* Capture the prior handler so recovery_signal can chain.
         * Force-install ours regardless of what SDL or the app put
         * there earlier — kbd-wedge recovery takes priority, and
         * chaining preserves their cleanup semantics. */
        struct sigaction old;
        if (sigaction(recovery_signals[i], &sa, &old) == 0) {
            g_prev_handlers[i] = old;
            g_prev_handler_valid[i] = 1;
        }
    }
}

int sparc_input_init(sparc_input_context **out, unsigned flags)
{
    if (!out) {
        return -1;
    }
    sparc_input_context *ctx = calloc(1, sizeof(*ctx));
    if (!ctx) {
        return -1;
    }
    ctx->flags      = flags;
    ctx->kbd_fd     = -1;
    ctx->mouse_fd   = -1;
    ctx->gamepad_fd = -1;

    if (flags & SPARC_INPUT_OPEN_KEYBOARD) {
        (void)kbd_open(ctx);   /* missing keyboard is non-fatal */
    }
    if (flags & SPARC_INPUT_OPEN_MOUSE) {
        (void)mouse_open(ctx); /* missing mouse is non-fatal */
    }
    if (flags & SPARC_INPUT_OPEN_GAMEPAD) {
        (void)gamepad_open(ctx); /* missing gamepad is non-fatal */
    }

    /* Install crash-safe recovery AFTER opening devices — so the saved
     * translate mode is captured before a handler could fire. */
    install_recovery_handlers(ctx);

    *out = ctx;
    return 0;
}

void sparc_input_shutdown(sparc_input_context *ctx)
{
    if (!ctx) {
        return;
    }
    /* Clear the recovery pointer before freeing — otherwise an atexit
     * firing after our caller's cleanup would dereference freed memory. */
    if (g_recovery_ctx == ctx) {
        g_recovery_ctx = NULL;
    }
    kbd_close(ctx);
    mouse_close(ctx);
    gamepad_close(ctx);
    free(ctx);
}

int sparc_input_poll(sparc_input_context *ctx, sparc_input_event *ev)
{
    if (!ctx || !ev) {
        return -1;
    }
    memset(ev, 0, sizeof(*ev));

    int r = kbd_poll(ctx, ev);
    if (r != 0) {
        return r;
    }
    r = mouse_poll(ctx, ev);
    if (r != 0) {
        return r;
    }
    r = gamepad_poll(ctx, ev);
    if (r != 0) {
        return r;
    }
    return 0;
}

int sparc_input_get_fds(const sparc_input_context *ctx, int *fds, int max)
{
    if (!ctx || !fds || max <= 0) {
        return 0;
    }
    int count = 0;
    if (ctx->kbd_fd     >= 0 && count < max) fds[count++] = ctx->kbd_fd;
    if (ctx->mouse_fd   >= 0 && count < max) fds[count++] = ctx->mouse_fd;
    if (ctx->gamepad_fd >= 0 && count < max) fds[count++] = ctx->gamepad_fd;
    return count;
}
