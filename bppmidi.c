/*
 * bppmidi — Solaris DDI/DKI character device driver for the SPARC
 *           bidirectional parallel port (SUNW,bpp).
 *
 * Provides /dev/bppmidi0 as a raw MIDI device supporting read(),
 * write(), and poll().  Applications write raw MIDI bytes which are
 * bit-banged out on the parallel port at 31250 baud; incoming MIDI
 * bytes received on nError are buffered and returned via read().
 *
 * Pin assignments (matching sparc-midi-adapter hardware):
 *   Data register (offset 0x14):
 *     D0 (DB-25 pin 2)  — MIDI OUT serial data
 *     D1 (DB-25 pin 3)  — MIDI OUT/THRU +5V reference (held high)
 *     D2 (DB-25 pin 4)  — MIDI THRU serial data (echoes MIDI IN)
 *     D7 (DB-25 pin 9)  — MIDI IN opto VCC (held high)
 *   Input pins register (offset 0x17):
 *     ERR (bit 0)        — MIDI IN serial data (opto output via nError)
 *
 * Data register idle state: 0x87 (D7 | D2 | D1 | D0 high = MIDI idle)
 *
 * Same register layout on all SPARC platforms with SUNW,bpp.
 *
 * The legacy ioctl interface (peek/poke registers) is preserved for
 * backward compatibility with bppmidi_test.
 */

#include <sys/types.h>
#include <sys/param.h>
#include <sys/conf.h>
#include <sys/file.h>
#include <sys/open.h>
#include <sys/stat.h>
#include <sys/modctl.h>
#include <sys/errno.h>
#include <sys/ddi.h>
#include <sys/sunddi.h>
#include <sys/uio.h>
#include <sys/poll.h>
#include <sys/thread.h>
#include <sys/proc.h>

/*
 * minclsyspri lives in <sys/disp.h>, but pulling that header in via the
 * libsolcompat-overlay sysroot transitively includes <sys/auxv.h> →
 * <stdint.h>, whose int8_t typedef ('signed char') conflicts with
 * <sys/int_types.h>'s ('char') under -D_KERNEL.  Forward-declare the
 * one symbol we actually need here so the build doesn't have to force
 * -include <sys/disp.h>.
 */
extern pri_t minclsyspri;

#include "bppmidi.h"

#define BPPMIDI_NAME "bppmidi"

/*
 * Minor-node layout:
 *
 *   raw node        = instance                     → /dev/bppmidi{instance}
 *   sequencer node  = instance | SEQ_MINOR_FLAG    → /dev/sequencer
 *
 * The raw node accepts a bare MIDI byte stream; the sequencer node
 * accepts OSS SEQ_MIDIPUTC-wrapped packets (4 bytes each, the MIDI
 * byte at offset 1) so OSS-aware apps (ScummVM's seq backend, older
 * timidity, playmidi, midish, ...) work unchanged.
 */
#define BPPMIDI_SEQ_MINOR_FLAG   0x80
#define BPPMIDI_MINOR_TO_INSTANCE(m) ((m) & ~BPPMIDI_SEQ_MINOR_FLAG)
#define BPPMIDI_MINOR_IS_SEQ(m)      (((m) & BPPMIDI_SEQ_MINOR_FLAG) != 0)

/* OSS SEQ_MIDIPUTC opcode, 4-byte packet: {5, midi_byte, port, 0} */
#define BPPMIDI_OSS_SEQ_MIDIPUTC 0x05

extern proc_t p0;

typedef struct bppmidi_state {
    dev_info_t              *dip;
    volatile unsigned char  *regs8;
    volatile unsigned short *regs16;
    volatile unsigned int   *regs32;
    ddi_iblock_cookie_t      iblock_cookie;
    kmutex_t                 lock;
    unsigned int             intr_count;
    int                      instance;
    int                      is_open;

    /* MIDI IN ring buffer */
    unsigned char            in_ring[MIDI_RING_SIZE];
    int                      in_head;       /* write index (receiver) */
    int                      in_tail;       /* read index  (reader)   */
    kcondvar_t               in_data_cv;    /* signaled when data arrives */
    struct pollhead          pollhd;

    /* Receiver thread */
    kthread_t               *recv_thread;
    volatile int             recv_stop;     /* set to 1 to kill thread */
} bppmidi_state_t;

static void *bppmidi_softstate;

/* Forward declarations */
static int    bppmidi_getinfo(dev_info_t *, ddi_info_cmd_t, void *, void **);
static int    bppmidi_attach(dev_info_t *, ddi_attach_cmd_t);
static int    bppmidi_detach(dev_info_t *, ddi_detach_cmd_t);
static int    bppmidi_open(dev_t *, int, int, cred_t *);
static int    bppmidi_close(dev_t, int, int, cred_t *);
static int    bppmidi_read(dev_t, struct uio *, cred_t *);
static int    bppmidi_write(dev_t, struct uio *, cred_t *);
static int    bppmidi_ioctl(dev_t, int, intptr_t, int, cred_t *, int *);
static int    bppmidi_chpoll(dev_t, short, int, short *, struct pollhead **);
static uint_t bppmidi_intr(caddr_t arg);

static struct cb_ops bppmidi_cb_ops = {
    bppmidi_open,       /* open */
    bppmidi_close,      /* close */
    nodev,              /* strategy */
    nodev,              /* print */
    nodev,              /* dump */
    bppmidi_read,       /* read */
    bppmidi_write,      /* write */
    bppmidi_ioctl,      /* ioctl */
    nodev,              /* devmap */
    nodev,              /* mmap */
    nodev,              /* segmap */
    bppmidi_chpoll,     /* poll */
    ddi_prop_op,        /* prop_op */
    0,                  /* streamtab */
    D_NEW | D_MP        /* flags */
};

static struct dev_ops bppmidi_dev_ops = {
    DEVO_REV,
    0,
    bppmidi_getinfo,
    nulldev,            /* identify */
    nulldev,            /* probe */
    bppmidi_attach,
    bppmidi_detach,
    nodev,              /* reset */
    &bppmidi_cb_ops,
    (struct bus_ops *)0
};

static struct modldrv modldrv = {
    &mod_driverops,
    "SPARC bpp MIDI driver v1.0",
    &bppmidi_dev_ops
};

static struct modlinkage modlinkage = {
    MODREV_1,
    &modldrv,
    NULL
};

/* ================================================================== */
/*  Module entry points                                               */
/* ================================================================== */

int
_init(void)
{
    int return_code;

    return_code = ddi_soft_state_init(&bppmidi_softstate,
        sizeof (bppmidi_state_t), 1);
    if (return_code != 0)
        return (return_code);

    return_code = mod_install(&modlinkage);
    if (return_code != 0)
        ddi_soft_state_fini(&bppmidi_softstate);

    return (return_code);
}

int
_fini(void)
{
    int return_code;

    return_code = mod_remove(&modlinkage);
    if (return_code == 0)
        ddi_soft_state_fini(&bppmidi_softstate);

    return (return_code);
}

int
_info(struct modinfo *modinfop)
{
    return (mod_info(&modlinkage, modinfop));
}

/* ================================================================== */
/*  Autoconfiguration                                                 */
/* ================================================================== */

static int
bppmidi_getinfo(dev_info_t *dip, ddi_info_cmd_t cmd, void *arg, void **result)
{
    bppmidi_state_t *state;
    int instance = BPPMIDI_MINOR_TO_INSTANCE(getminor((dev_t)arg));

    switch (cmd) {
    case DDI_INFO_DEVT2DEVINFO:
        state = ddi_get_soft_state(bppmidi_softstate, instance);
        if (state == NULL)
            return (DDI_FAILURE);
        *result = state->dip;
        return (DDI_SUCCESS);

    case DDI_INFO_DEVT2INSTANCE:
        *result = (void *)(uintptr_t)instance;
        return (DDI_SUCCESS);
    }

    return (DDI_FAILURE);
}

static int
bppmidi_attach(dev_info_t *dip, ddi_attach_cmd_t cmd)
{
    bppmidi_state_t *state;
    int instance;
    int return_code;
    caddr_t register_base;

    if (cmd != DDI_ATTACH)
        return (DDI_FAILURE);

    instance = ddi_get_instance(dip);

    return_code = ddi_soft_state_zalloc(bppmidi_softstate, instance);
    if (return_code != DDI_SUCCESS)
        return (DDI_FAILURE);

    state = ddi_get_soft_state(bppmidi_softstate, instance);
    if (state == NULL)
        return (DDI_FAILURE);

    state->dip = dip;
    state->instance = instance;
    state->intr_count = 0;
    state->is_open = 0;
    state->regs8 = NULL;
    state->regs16 = NULL;
    state->regs32 = NULL;
    state->in_head = 0;
    state->in_tail = 0;
    state->recv_thread = NULL;
    state->recv_stop = 0;

    /*
     * Get the interrupt block cookie BEFORE mutex_init so the
     * mutex is initialized at the correct interrupt priority level.
     */
    return_code = ddi_get_iblock_cookie(dip, 0, &state->iblock_cookie);
    if (return_code != DDI_SUCCESS) {
        cmn_err(CE_WARN, "%s%d: ddi_get_iblock_cookie failed",
            BPPMIDI_NAME, instance);
        goto fail;
    }

    mutex_init(&state->lock, NULL, MUTEX_DRIVER,
        (void *)state->iblock_cookie);
    cv_init(&state->in_data_cv, NULL, CV_DRIVER, NULL);

    return_code = ddi_map_regs(dip, 0, &register_base, 0, BPP_REG_SIZE);
    if (return_code != DDI_SUCCESS) {
        cmn_err(CE_WARN, "%s%d: ddi_map_regs failed",
            BPPMIDI_NAME, instance);
        goto fail_mutex;
    }

    state->regs8 = (volatile unsigned char *)register_base;
    state->regs16 = (volatile unsigned short *)register_base;
    state->regs32 = (volatile unsigned int *)register_base;

    /*
     * Pure PIO bit-bang driver — we never need a real interrupt.  Mask
     * the BPP's per-pin interrupt enables and clear any latched DMA
     * CSR interrupt bits left over from POST/OBP, so nothing on the
     * BPP can raise an SBus IRQ while we're running.  Without this
     * (and without acknowledging in an ISR) any latched TC/ERR bit
     * caused an interrupt storm the moment we enabled IPL handling.
     */
    state->regs16[BPP_INT_CNTL_OFF >> 1] = 0;
    state->regs32[BPP_DMA_CSR_OFF >> 2] =
        state->regs32[BPP_DMA_CSR_OFF >> 2] & ~BPP_CSR_INT_MASK;

    /*
     * Force the BPP into output (write) direction.  bpp_reg.h defines
     * the trans_cntl bits:
     *   bit 0 (DS_PIN)   — data strobe pin
     *   bit 1 (ACK_PIN)  — acknowledge pin
     *   bit 2 (BUSY_PIN) — busy pin (active low)
     *   bit 3 (DIRECTION) — 0 = write, 1 = read
     * Post-OBP the DIRECTION bit can be set, leaving the data lines
     * tristated.  Subsequent writes to the data register hit a latch
     * but the external pull-ups hold DB-25 D0..D7 high regardless,
     * which is exactly what we observed: D0 stuck at 5.15 V even
     * while we streamed 100 KB of 0x00.  Clear the byte to put the
     * direction in write mode and put DS/ACK/BUSY in their inactive
     * (high) state, which is what we need for the bit-bang topology.
     */
    state->regs8[BPP_TRANS_CNTL_OFF] = 0;

    if (ddi_create_minor_node(dip, "bppmidi", S_IFCHR, instance,
        NULL, 0) != DDI_SUCCESS) {
        cmn_err(CE_WARN, "%s%d: ddi_create_minor_node (raw) failed",
            BPPMIDI_NAME, instance);
        goto fail_unmap;
    }

    /*
     * Second minor node for OSS /dev/sequencer compatibility.  The
     * minor number has BPPMIDI_SEQ_MINOR_FLAG set; bppmidi_write()
     * unwraps 4-byte SEQ_MIDIPUTC packets into raw MIDI bytes.
     */
    if (ddi_create_minor_node(dip, "sequencer", S_IFCHR,
        instance | BPPMIDI_SEQ_MINOR_FLAG, NULL, 0) != DDI_SUCCESS) {
        cmn_err(CE_WARN, "%s%d: ddi_create_minor_node (sequencer) failed",
            BPPMIDI_NAME, instance);
        ddi_remove_minor_node(dip, "bppmidi");
        goto fail_unmap;
    }

    ddi_report_dev(dip);
    return (DDI_SUCCESS);

fail_unmap:
    {
        caddr_t unmap_address = (caddr_t)state->regs8;
        ddi_unmap_regs(dip, 0, &unmap_address, 0, BPP_REG_SIZE);
    }
fail_mutex:
    cv_destroy(&state->in_data_cv);
    mutex_destroy(&state->lock);
fail:
    ddi_soft_state_free(bppmidi_softstate, instance);
    return (DDI_FAILURE);
}

static int
bppmidi_detach(dev_info_t *dip, ddi_detach_cmd_t cmd)
{
    bppmidi_state_t *state;
    int instance;

    if (cmd != DDI_DETACH)
        return (DDI_FAILURE);

    instance = ddi_get_instance(dip);
    state = ddi_get_soft_state(bppmidi_softstate, instance);
    if (state == NULL)
        return (DDI_FAILURE);

    /* Device must not be open */
    if (state->is_open)
        return (DDI_FAILURE);

    ddi_remove_minor_node(dip, NULL);

    if (state->regs8 != NULL) {
        caddr_t register_base = (caddr_t)state->regs8;
        ddi_unmap_regs(dip, 0, &register_base, 0, BPP_REG_SIZE);
    }

    cv_destroy(&state->in_data_cv);
    mutex_destroy(&state->lock);
    ddi_soft_state_free(bppmidi_softstate, instance);

    return (DDI_SUCCESS);
}

/* ================================================================== */
/*  MIDI OUT — bit-bang one byte on D0 (32 µs per bit)                */
/* ================================================================== */

/*
 * Transmit a single MIDI byte on D0.  D1, D2, D7 are held in their
 * required states throughout.
 *
 * MIDI serial format (31250 baud, 8N1):
 *   - Start bit: D0 low for 32 µs
 *   - 8 data bits: LSB first, D0 high/low for 32 µs each
 *   - Stop bit: D0 high for 32 µs
 *
 * Caller must hold state->lock.
 *
 * INTERRUPT MASKING: drv_usecwait(9F) is "wait at least N µs" — if an
 * interrupt fires mid-wait, the bit is held longer than 32 µs, and
 * every subsequent bit starts late.  The MT-32 receiver samples at
 * fixed 32 µs intervals from the start-bit edge, so a single stretch
 * shifts every later sample into the wrong bit window — corrupting
 * the byte and consequently the sysex checksum.  We mask interrupts
 * for the entire byte (320 µs) via ddi_enter_critical(); this is at
 * the upper edge of acceptable critical-section length but is the
 * only way to guarantee a clean 8-N-1 frame on this hardware.  The
 * inter-byte gap (uiomove + mutex_enter between bytes in
 * bppmidi_write) is plenty of time for clock/audio interrupts to be
 * serviced — sysex throughput is bounded by the MIDI line rate, not
 * by the masked-interrupt windows.
 */
static void
midi_out_byte(bppmidi_state_t *state, unsigned char midi_byte)
{
    unsigned char data_value;
    int bit_index;
    unsigned int saved_pl;

    saved_pl = ddi_enter_critical();

    /* Start bit — pull D0 low */
    state->regs8[BPP_DATA_REG_OFF] = BPP_DATA_POWER_MASK;
    drv_usecwait(MIDI_BIT_USEC);

    /* 8 data bits, LSB first */
    for (bit_index = 0; bit_index < 8; bit_index++) {
        if (midi_byte & (1 << bit_index))
            data_value = BPP_DATA_POWER_MASK | BPP_DATA_D0;
        else
            data_value = BPP_DATA_POWER_MASK;
        state->regs8[BPP_DATA_REG_OFF] = data_value;
        drv_usecwait(MIDI_BIT_USEC);
    }

    /* Stop bit — D0 high (idle) */
    state->regs8[BPP_DATA_REG_OFF] = BPP_DATA_IDLE;
    drv_usecwait(MIDI_BIT_USEC);

    ddi_exit_critical(saved_pl);
}

/* ================================================================== */
/*  MIDI THRU — bit-bang one byte on D2 (echo of MIDI IN)             */
/* ================================================================== */

static void
midi_thru_byte(bppmidi_state_t *state, unsigned char midi_byte)
{
    unsigned char data_value;
    int bit_index;

    /* Start bit — pull D2 low, keep D0 idle */
    state->regs8[BPP_DATA_REG_OFF] =
        (BPP_DATA_D7 | BPP_DATA_D1 | BPP_DATA_D0);
    drv_usecwait(MIDI_BIT_USEC);

    /* 8 data bits, LSB first */
    for (bit_index = 0; bit_index < 8; bit_index++) {
        if (midi_byte & (1 << bit_index))
            data_value = BPP_DATA_IDLE;
        else
            data_value = (BPP_DATA_D7 | BPP_DATA_D1 | BPP_DATA_D0);
        state->regs8[BPP_DATA_REG_OFF] = data_value;
        drv_usecwait(MIDI_BIT_USEC);
    }

    /* Stop bit — D2 high (idle) */
    state->regs8[BPP_DATA_REG_OFF] = BPP_DATA_IDLE;
    drv_usecwait(MIDI_BIT_USEC);
}

/* ================================================================== */
/*  MIDI IN — receive one byte from nError                            */
/* ================================================================== */

/*
 * Try to receive a MIDI byte from the nError input pin.
 * Returns 1 if a byte was received into *byte_out, 0 otherwise.
 *
 * The optocoupler inverts the signal:
 *   nError high = MIDI space (start bit / data 0)
 *   nError low  = MIDI mark  (idle / data 1)
 *
 * Must NOT hold state->lock (drv_usecwait is not safe under mutex
 * at interrupt priority).
 */
static int
midi_in_try_receive(bppmidi_state_t *state, unsigned char *byte_out)
{
    unsigned char status_value;
    unsigned char received_byte = 0;
    int bit_index;

    /* Check for start bit (nError goes high) */
    status_value = state->regs8[BPP_IN_PINS_OFF];
    if (!(status_value & BPP_IN_ERR_PIN))
        return (0);     /* Still idle — no start bit */

    /* Wait to the middle of the start bit for sampling alignment */
    drv_usecwait(MIDI_BIT_USEC / 2);

    /* Verify start bit still present (debounce) */
    status_value = state->regs8[BPP_IN_PINS_OFF];
    if (!(status_value & BPP_IN_ERR_PIN))
        return (0);     /* False trigger */

    /* Advance to middle of first data bit */
    drv_usecwait(MIDI_BIT_USEC);

    /* Read 8 data bits, LSB first */
    for (bit_index = 0; bit_index < 8; bit_index++) {
        status_value = state->regs8[BPP_IN_PINS_OFF];
        /*
         * Optocoupler inverts: nError high = space = 0 in MIDI logic.
         * But MIDI LSB-first means nError high = the bit is 0?
         * No — re-check: the opto inverts the electrical signal but
         * we want the MIDI data value.  nError high means the opto
         * is ON, which means the MIDI transmitter pulled the line
         * LOW (current flowing through the opto), which is a SPACE
         * (logic 0).  Wait — actually in the daemon code:
         *   if (status_value & BPP_IN_ERR_PIN)
         *       received_byte |= (1 << bit_index);
         * So nError high = 1.  The inversion is already accounted for
         * in the adapter circuit (two inversions = identity).
         */
        if (status_value & BPP_IN_ERR_PIN)
            received_byte |= (1 << bit_index);
        drv_usecwait(MIDI_BIT_USEC);
    }

    /* Wait through stop bit */
    drv_usecwait(MIDI_BIT_USEC);

    *byte_out = received_byte;
    return (1);
}

/* ================================================================== */
/*  Receiver thread — polls nError and fills the IN ring buffer       */
/* ================================================================== */

/*
 * Kernel thread that continuously polls the nError pin for incoming
 * MIDI data.  Uses adaptive polling: tight loop during active
 * reception, backs off to MIDI_IDLE_POLL_USEC when no data is
 * flowing (saving CPU on single-processor systems).
 *
 * Received bytes are echoed to MIDI THRU on D2.
 */
static void
midi_in_receiver(void *arg)
{
    bppmidi_state_t *state = (bppmidi_state_t *)arg;
    unsigned char received_byte;
    int active_countdown = 0;
    int next_head;

    while (!state->recv_stop) {
        if (midi_in_try_receive(state, &received_byte)) {
            /* Echo to MIDI THRU */
            midi_thru_byte(state, received_byte);

            /* Store in ring buffer */
            mutex_enter(&state->lock);
            next_head = (state->in_head + 1) & MIDI_RING_MASK;
            if (next_head != state->in_tail) {
                state->in_ring[state->in_head] = received_byte;
                state->in_head = next_head;
            }
            /* else: ring full — drop byte */
            cv_signal(&state->in_data_cv);
            mutex_exit(&state->lock);
            pollwakeup(&state->pollhd, POLLIN);

            /* Stay in tight-poll mode after receiving data */
            active_countdown = MIDI_ACTIVE_POLLS;
        } else {
            /*
             * No data.  If we recently received data, keep polling
             * tightly to catch subsequent bytes in the burst.
             * Otherwise, back off to save CPU.
             */
            if (active_countdown > 0) {
                active_countdown--;
                /* Tight poll — just a few µs between checks */
                drv_usecwait(4);
            } else {
                /*
                 * Idle — let the scheduler run other things.  delay()
                 * sleeps in the kernel; drv_usecwait() pure-spins and
                 * starved userland on this single-CPU SS-4 enough to
                 * make the system feel wedged under playmidi load.
                 * drv_usectohz() rounds up to at least 1 tick (10 ms),
                 * which is fine for idle MIDI IN — first byte after
                 * silence may slip but subsequent bytes are caught by
                 * the active_countdown tight-poll path.
                 */
                delay(drv_usectohz(MIDI_IDLE_POLL_USEC));
            }
        }
    }

    thread_exit();
}

/* ================================================================== */
/*  Character device operations                                       */
/* ================================================================== */

static int
bppmidi_open(dev_t *devp, int flag, int otyp, cred_t *cred_p)
{
    bppmidi_state_t *state;
    int instance = BPPMIDI_MINOR_TO_INSTANCE(getminor(*devp));

    if (otyp != OTYP_CHR)
        return (EINVAL);

    state = ddi_get_soft_state(bppmidi_softstate, instance);
    if (state == NULL)
        return (ENXIO);

    mutex_enter(&state->lock);
    if (state->is_open) {
        mutex_exit(&state->lock);
        return (EBUSY);
    }
    state->is_open = 1;

    /* Reset ring buffer */
    state->in_head = 0;
    state->in_tail = 0;
    state->recv_stop = 0;
    mutex_exit(&state->lock);

    /* Set idle state on all output pins */
    state->regs8[BPP_DATA_REG_OFF] = BPP_DATA_IDLE;

    /* Start the MIDI IN receiver thread */
    state->recv_thread = thread_create(NULL, 0,
        midi_in_receiver, (void *)state, 0, &p0, TS_RUN, minclsyspri);

    return (0);
}

static int
bppmidi_close(dev_t dev, int flag, int otyp, cred_t *cred_p)
{
    bppmidi_state_t *state;
    int instance = BPPMIDI_MINOR_TO_INSTANCE(getminor(dev));

    state = ddi_get_soft_state(bppmidi_softstate, instance);
    if (state == NULL)
        return (ENXIO);

    /* Stop the receiver thread */
    state->recv_stop = 1;
    if (state->recv_thread != NULL) {
        /*
         * The thread checks recv_stop on each poll cycle.  At worst
         * it takes MIDI_IDLE_POLL_USEC to notice.  We spin briefly
         * to give it time to exit before marking the device closed.
         */
        drv_usecwait(MIDI_IDLE_POLL_USEC * 3);
        state->recv_thread = NULL;
    }

    /* Power down adapter outputs */
    state->regs8[BPP_DATA_REG_OFF] = 0x00;

    mutex_enter(&state->lock);
    state->is_open = 0;
    cv_broadcast(&state->in_data_cv);
    mutex_exit(&state->lock);

    return (0);
}

/*
 * read(2) — return buffered MIDI IN bytes from the ring buffer.
 *
 * Blocks until at least one byte is available, unless O_NONBLOCK
 * (FNONBLOCK) is set on the file descriptor.
 */
static int
bppmidi_read(dev_t dev, struct uio *uiop, cred_t *cred_p)
{
    bppmidi_state_t *state;
    unsigned char midi_byte;
    int instance = BPPMIDI_MINOR_TO_INSTANCE(getminor(dev));
    int result;

    state = ddi_get_soft_state(bppmidi_softstate, instance);
    if (state == NULL)
        return (ENXIO);

    mutex_enter(&state->lock);

    /* Wait for at least one byte in the ring buffer */
    while (state->in_head == state->in_tail) {
        if (!state->is_open) {
            mutex_exit(&state->lock);
            return (0);     /* EOF */
        }
        if (uiop->uio_fmode & FNONBLOCK) {
            mutex_exit(&state->lock);
            return (EAGAIN);
        }
        if (cv_wait_sig(&state->in_data_cv, &state->lock) == 0) {
            mutex_exit(&state->lock);
            return (EINTR);
        }
    }

    /* Drain ring buffer into user buffer */
    while (uiop->uio_resid > 0 && state->in_head != state->in_tail) {
        midi_byte = state->in_ring[state->in_tail];
        state->in_tail = (state->in_tail + 1) & MIDI_RING_MASK;
        mutex_exit(&state->lock);

        result = uiomove(&midi_byte, 1, UIO_READ, uiop);
        if (result != 0)
            return (result);

        mutex_enter(&state->lock);
    }

    mutex_exit(&state->lock);
    return (0);
}

/*
 * write(2) — transmit raw MIDI bytes on D0.
 *
 * Each byte is bit-banged synchronously at 31250 baud (320 µs per
 * byte).  The caller blocks for the duration of transmission.
 */
static int
bppmidi_write(dev_t dev, struct uio *uiop, cred_t *cred_p)
{
    bppmidi_state_t *state;
    unsigned char midi_byte;
    int instance = BPPMIDI_MINOR_TO_INSTANCE(getminor(dev));
    int is_sequencer = BPPMIDI_MINOR_IS_SEQ(getminor(dev));
    int result;

    state = ddi_get_soft_state(bppmidi_softstate, instance);
    if (state == NULL)
        return (ENXIO);

    if (is_sequencer) {
        /*
         * OSS SEQ_MIDIPUTC unwrap: caller sends 4-byte packets
         *   {SEQ_MIDIPUTC, midi_byte, port, 0}
         * We consume 4 bytes at a time.  If byte[0] is
         * SEQ_MIDIPUTC (0x05) we transmit byte[1]; any other
         * opcode is silently skipped (other SEQ_* commands we
         * don't handle — timing, channel setup, etc).
         */
        unsigned char packet[4];
        while (uiop->uio_resid >= 4) {
            result = uiomove((caddr_t)packet, 4, UIO_WRITE, uiop);
            if (result != 0)
                return (result);
            if (packet[0] == BPPMIDI_OSS_SEQ_MIDIPUTC) {
                mutex_enter(&state->lock);
                midi_out_byte(state, packet[1]);
                mutex_exit(&state->lock);
            }
        }
        /* Discard any trailing < 4-byte partial packet. */
        return (0);
    }

    while (uiop->uio_resid > 0) {
        result = uiomove(&midi_byte, 1, UIO_WRITE, uiop);
        if (result != 0)
            return (result);

        mutex_enter(&state->lock);
        midi_out_byte(state, midi_byte);
        mutex_exit(&state->lock);
    }

    return (0);
}

/*
 * chpoll(9E) ��� poll/select support.
 *
 * POLLIN:  data available in the ring buffer (MIDI IN bytes ready)
 * POLLOUT: always ready (we can always transmit)
 */
static int
bppmidi_chpoll(dev_t dev, short events, int anyyet,
    short *reventsp, struct pollhead **phpp)
{
    bppmidi_state_t *state;
    int instance = BPPMIDI_MINOR_TO_INSTANCE(getminor(dev));
    short ready_events = 0;

    state = ddi_get_soft_state(bppmidi_softstate, instance);
    if (state == NULL)
        return (ENXIO);

    if (events & (POLLIN | POLLRDNORM)) {
        mutex_enter(&state->lock);
        if (state->in_head != state->in_tail)
            ready_events |= events & (POLLIN | POLLRDNORM);
        mutex_exit(&state->lock);
    }

    if (events & (POLLOUT | POLLWRNORM))
        ready_events |= events & (POLLOUT | POLLWRNORM);

    *reventsp = ready_events;
    if (ready_events == 0 && !anyyet)
        *phpp = &state->pollhd;

    return (0);
}

/* ================================================================== */
/*  Legacy ioctl interface (register peek/poke for bppmidi_test)      */
/* ================================================================== */

static int
bppmidi_ioctl(dev_t dev, int cmd, intptr_t arg, int mode,
    cred_t *cred_p, int *rval_p)
{
    bppmidi_state_t *state;
    int instance = BPPMIDI_MINOR_TO_INSTANCE(getminor(dev));
    struct bppmidi_regs_dump dump;
    struct bppmidi_regop regop;
    int byte_index;

    state = ddi_get_soft_state(bppmidi_softstate, instance);
    if (state == NULL)
        return (ENXIO);

    switch (cmd) {
    case BPPMIDI_IOC_GETREGS:
        mutex_enter(&state->lock);
        for (byte_index = 0; byte_index < BPP_REG_SIZE; byte_index++)
            dump.bytes[byte_index] = state->regs8[byte_index];
        mutex_exit(&state->lock);
        if (ddi_copyout(&dump, (void *)arg, sizeof (dump), mode) != 0)
            return (EFAULT);
        return (0);

    case BPPMIDI_IOC_PEEK8:
        if (ddi_copyin((void *)arg, &regop, sizeof (regop), mode) != 0)
            return (EFAULT);
        if (regop.offset >= BPP_REG_SIZE)
            return (EINVAL);
        mutex_enter(&state->lock);
        regop.value = state->regs8[regop.offset];
        mutex_exit(&state->lock);
        if (ddi_copyout(&regop, (void *)arg, sizeof (regop), mode) != 0)
            return (EFAULT);
        return (0);

    case BPPMIDI_IOC_POKE8:
        if (ddi_copyin((void *)arg, &regop, sizeof (regop), mode) != 0)
            return (EFAULT);
        if (regop.offset >= BPP_REG_SIZE)
            return (EINVAL);
        mutex_enter(&state->lock);
        state->regs8[regop.offset] = (unsigned char)(regop.value & 0xff);
        mutex_exit(&state->lock);
        return (0);

    case BPPMIDI_IOC_PEEK16:
        if (ddi_copyin((void *)arg, &regop, sizeof (regop), mode) != 0)
            return (EFAULT);
        if (regop.offset > 0x1a || (regop.offset & 1))
            return (EINVAL);
        mutex_enter(&state->lock);
        regop.value = state->regs16[regop.offset >> 1];
        mutex_exit(&state->lock);
        if (ddi_copyout(&regop, (void *)arg, sizeof (regop), mode) != 0)
            return (EFAULT);
        return (0);

    case BPPMIDI_IOC_POKE16:
        if (ddi_copyin((void *)arg, &regop, sizeof (regop), mode) != 0)
            return (EFAULT);
        if (regop.offset > 0x1a || (regop.offset & 1))
            return (EINVAL);
        mutex_enter(&state->lock);
        state->regs16[regop.offset >> 1] =
            (unsigned short)(regop.value & 0xffff);
        mutex_exit(&state->lock);
        return (0);

    case BPPMIDI_IOC_PEEK32:
        if (ddi_copyin((void *)arg, &regop, sizeof (regop), mode) != 0)
            return (EFAULT);
        if (regop.offset > 0x18 || (regop.offset & 3))
            return (EINVAL);
        mutex_enter(&state->lock);
        regop.value = state->regs32[regop.offset >> 2];
        mutex_exit(&state->lock);
        if (ddi_copyout(&regop, (void *)arg, sizeof (regop), mode) != 0)
            return (EFAULT);
        return (0);

    case BPPMIDI_IOC_POKE32:
        if (ddi_copyin((void *)arg, &regop, sizeof (regop), mode) != 0)
            return (EFAULT);
        if (regop.offset > 0x18 || (regop.offset & 3))
            return (EINVAL);
        mutex_enter(&state->lock);
        state->regs32[regop.offset >> 2] = regop.value;
        mutex_exit(&state->lock);
        return (0);

    case BPPMIDI_IOC_GETINTR:
        regop.offset = 0;
        mutex_enter(&state->lock);
        regop.value = state->intr_count;
        mutex_exit(&state->lock);
        if (ddi_copyout(&regop, (void *)arg, sizeof (regop), mode) != 0)
            return (EFAULT);
        return (0);

    case BPPMIDI_IOC_CLRINTR:
        mutex_enter(&state->lock);
        state->intr_count = 0;
        mutex_exit(&state->lock);
        return (0);
    }

    return (ENOTTY);
}

/* ================================================================== */
/*  Interrupt handler                                                 */
/* ================================================================== */

/*
 * The bpp DMA interrupt is not used for MIDI I/O (we bit-bang via
 * register access, not DMA).  This handler exists only to properly
 * claim or unclaim the shared SBus interrupt.
 */
static uint_t
bppmidi_intr(caddr_t arg)
{
    bppmidi_state_t *state = (bppmidi_state_t *)arg;
    unsigned int csr_value;

    csr_value = state->regs32[BPP_DMA_CSR_OFF >> 2];
    if (!(csr_value & BPP_CSR_INT_MASK))
        return (DDI_INTR_UNCLAIMED);

    mutex_enter(&state->lock);
    state->intr_count++;
    mutex_exit(&state->lock);

    return (DDI_INTR_CLAIMED);
}
