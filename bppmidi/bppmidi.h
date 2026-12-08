/*
 * bppmidi.h — Shared definitions for the bppmidi driver
 *
 * Used by both the kernel driver (bppmidi.c) and userland test
 * programs (bppmidi_test.c).
 */

#ifndef _BPPMIDI_H
#define _BPPMIDI_H

/* ioctl commands — 'M' namespace */
#define BPPMIDI_IOC_GETREGS   (('M' << 8) | 1)
#define BPPMIDI_IOC_PEEK8     (('M' << 8) | 2)
#define BPPMIDI_IOC_POKE8     (('M' << 8) | 3)
#define BPPMIDI_IOC_PEEK16    (('M' << 8) | 4)
#define BPPMIDI_IOC_POKE16    (('M' << 8) | 5)
#define BPPMIDI_IOC_PEEK32    (('M' << 8) | 6)
#define BPPMIDI_IOC_POKE32    (('M' << 8) | 7)
#define BPPMIDI_IOC_GETINTR   (('M' << 8) | 8)
#define BPPMIDI_IOC_CLRINTR   (('M' << 8) | 9)

/* BPP register space size — 0x1c (28) bytes mapped from SBus */
#define BPP_REG_SIZE          0x1c

/*
 * BPP DMA CSR (Control/Status Register) — offset 0x00, 32-bit
 * From disassembly of the Sun bpp driver (bpp_intr):
 *   ld [%l0], %o0; btst 1, %o0  — checks TC bit
 *   btst 2, %o0                  — checks ERR bit
 */
#define BPP_DMA_CSR_OFF       0x00
#define BPP_CSR_TC            0x01    /* Terminal Count / transfer done */
#define BPP_CSR_ERR           0x02    /* Error interrupt               */
#define BPP_CSR_INT_MASK      (BPP_CSR_TC | BPP_CSR_ERR)

/* BPP Interrupt Control Register — offset 0x18, 16-bit */
#define BPP_ICR_OFF           0x18

/*
 * BPP register map (from sys/bpp_reg.h):
 *
 *   0x00  dma_csr      (uint_t)    DMA control/status
 *   0x04  dma_addr     (uint_t)    DMA address
 *   0x08  dma_bcnt     (uint_t)    DMA byte count
 *   0x0C  unused       (uint_t)
 *   0x10  hw_config    (ushort_t)  DSS/DSW timing counters
 *   0x12  op_config    (ushort_t)  operation config
 *   0x14  data         (uchar_t)   parallel port data register
 *   0x15  trans_cntl   (uchar_t)   transfer control
 *   0x16  out_pins     (uchar_t)   output pins (SLCTIN, AFX, INIT)
 *   0x17  in_pins      (uchar_t)   input pins (ERR, SLCT, PE)
 *   0x18  int_cntl     (ushort_t)  per-pin interrupt enables
 *
 * Same layout on all SPARC platforms with SUNW,bpp.
 */
#define BPP_DATA_REG_OFF      0x14    /* parallel port data byte       */
#define BPP_TRANS_CNTL_OFF    0x15    /* transfer control register     */
#define BPP_OUT_PINS_OFF      0x16    /* output pins register          */
#define BPP_IN_PINS_OFF       0x17    /* input pins register           */
#define BPP_INT_CNTL_OFF      0x18    /* interrupt control register    */

/* in_pins register bits — nError/ERR is bit 0 */
#define BPP_IN_ERR_PIN        0x01    /* nError / ERR pin              */
#define BPP_IN_SLCT_PIN       0x02    /* Select pin                    */
#define BPP_IN_PE_PIN         0x04    /* Paper Empty pin               */

/* int_cntl register bits — per-pin interrupt enable and polarity */
#define BPP_ERR_IRQ_EN        0x0001  /* ERR interrupt enable          */
#define BPP_ERR_IRP           0x0002  /* ERR polarity: 1=rising edge   */
#define BPP_ERR_IRQ           0x0400  /* ERR interrupt pending         */

/* Data register bit positions (matching sparc-midi-adapter hardware) */
#define BPP_DATA_D0           0x01    /* MIDI OUT serial data          */
#define BPP_DATA_D1           0x02    /* MIDI OUT/THRU +5V ref (high)  */
#define BPP_DATA_D2           0x04    /* MIDI THRU serial data         */
#define BPP_DATA_D7           0x80    /* MIDI IN opto VCC (held high)  */

/* Idle state: D7, D2, D1, D0 all high (MIDI idle = mark = high) */
#define BPP_DATA_IDLE         (BPP_DATA_D7 | BPP_DATA_D2 | BPP_DATA_D1 | BPP_DATA_D0)

/* Power pins that must always stay high */
#define BPP_DATA_POWER_MASK   (BPP_DATA_D7 | BPP_DATA_D2 | BPP_DATA_D1)

/* MIDI serial timing — 31250 baud, 8N1 */
#define MIDI_BIT_USEC         32      /* 1000000 / 31250 = 32 µs       */
#define MIDI_BYTE_USEC        320     /* 10 bits × 32 µs               */

/* MIDI IN ring buffer size (must be power of 2) */
#define MIDI_RING_SIZE        256
#define MIDI_RING_MASK        (MIDI_RING_SIZE - 1)

/*
 * Receiver thread idle poll interval.  When no MIDI data is being
 * received, the thread sleeps this long between nError checks.
 * Must be shorter than a MIDI start bit (32 µs) to avoid missing
 * data — but in idle mode we accept the trade-off: the first byte
 * after silence may be lost.  Once a byte is received, the thread
 * switches to tight polling to catch subsequent bytes in the burst.
 */
#define MIDI_IDLE_POLL_USEC   500     /* 0.5 ms — ~2% idle CPU */
#define MIDI_ACTIVE_POLLS     10000   /* stay in tight mode this many polls */

/* Structures shared between kernel and userland (ioctl interface) */
struct bppmidi_regs_dump {
    unsigned char bytes[BPP_REG_SIZE];
};

struct bppmidi_regop {
    unsigned int offset;
    unsigned int value;
};

#endif /* _BPPMIDI_H */
