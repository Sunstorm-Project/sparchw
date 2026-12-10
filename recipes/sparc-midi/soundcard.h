/*
 * sys/soundcard.h — OSS sequencer API shim for Solaris 7.
 *
 * Provides enough of the OSS /dev/sequencer interface for ScummVM's
 * seq music driver and other OSS-era MIDI apps to compile.  The
 * bppmidi kernel driver handles the actual /dev/sequencer device.
 *
 * We don't implement /dev/dsp or /dev/mixer — just the MIDI/sequencer
 * subset.
 */
#ifndef _SYS_SOUNDCARD_H_SPARC_MIDI_SHIM
#define _SYS_SOUNDCARD_H_SPARC_MIDI_SHIM

/* ── SEQ_* packet opcodes ─────────────────────────────────────── */
#define SEQ_NOTEOFF        0
#define SEQ_NOTEON         1
#define SEQ_WAIT           2
#define SEQ_PGMCHANGE      3
#define SEQ_SYNCTIMER      4
#define SEQ_MIDIPUTC       5
#define SEQ_DRUMON         6
#define SEQ_DRUMOFF        7
#define SEQ_ECHO           8
#define SEQ_AFTERTOUCH     9
#define SEQ_CONTROLLER     10

/* Channel voice event opcodes */
#define EV_SEQ_LOCAL       0x80
#define EV_TIMING          0x81
#define EV_CHN_COMMON      0x92
#define EV_CHN_VOICE       0x93
#define EV_SYSEX           0x94

/* ── SNDCTL_* ioctls ─────────────────────────────────────────── */
#define SNDCTL_SEQ_RESET       0x00005100
#define SNDCTL_SEQ_SYNC        0x00005101
#define SNDCTL_SEQ_NRMIDIS     0xc004510b
#define SNDCTL_SEQ_NRSYNTHS    0xc004510a
#define SNDCTL_MIDI_INFO       0xc074510c
#define SNDCTL_SYNTH_ID        0xc0045114

/* ── Synth types ──────────────────────────────────────────────── */
#define SYNTH_TYPE_FM          0
#define SYNTH_TYPE_SAMPLE      1
#define SYNTH_TYPE_MIDI        2

/* ── Device info structs (used by ScummVM device enumeration) ── */
struct midi_info {
    char name[30];
    int  device;
    unsigned int capabilities;
    int  dev_type;
    int  pad[4];
};

struct synth_info {
    char name[30];
    int  device;
    int  synth_type;
    int  synth_subtype;
    int  perc_mode;
    int  nr_voices;
    int  nr_drums;
    int  instr_bank_size;
    unsigned int capabilities;
    int  pad[4];
};

/* ── seq_event_rec ────────────────────────────────────────────── */
struct seq_event_rec {
    unsigned char arr[8];
};

#endif /* _SYS_SOUNDCARD_H_SPARC_MIDI_SHIM */
