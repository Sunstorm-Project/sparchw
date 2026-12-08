/*
 * sparc_midi.h — thin C API wrapper around /dev/midi0.
 *
 * The bppmidi kernel driver (shipped in this package) registers
 * /dev/bppmidi0 as a raw MIDI byte-stream character device and
 * bit-bangs outgoing bytes at 31.25 kbaud on the SPARC BPP parallel
 * port.  /dev/midi0 is a symlink created by this package's
 * postinstall.
 *
 * Apps can skip this library entirely and just open /dev/midi0 +
 * write() raw MIDI bytes.  This library is a convenience API for C
 * apps that want typed helpers.
 *
 * Application usage:
 *
 *   sm_midi_t *m = sm_midi_open(NULL);        // default /dev/midi0
 *   sm_midi_note_on(m, 0, 60, 100);           // ch 0, C4, velocity 100
 *   sm_midi_note_off(m, 0, 60, 0);
 *   sm_midi_close(m);
 */
#ifndef _SPARC_MIDI_H
#define _SPARC_MIDI_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SM_MIDI_DEFAULT_DEVICE "/dev/midi0"

typedef struct sm_midi_s sm_midi_t;

/* Open the MIDI output device.
 * device_path: NULL to use SM_MIDI_DEFAULT_DEVICE.
 * Returns NULL on failure (errno set). */
sm_midi_t *sm_midi_open(const char *device_path);

/* Close and free. */
void sm_midi_close(sm_midi_t *m);

/* Write raw MIDI bytes straight to the daemon.  Callers are
 * responsible for producing valid MIDI (no framing is added).
 * Returns bytes written, or -1 on error. */
int sm_midi_send_raw(sm_midi_t *m, const unsigned char *data, size_t len);

/* High-level helpers (channel is 0..15).  All return 0 on success. */
int sm_midi_note_on(sm_midi_t *m, int channel, int note, int velocity);
int sm_midi_note_off(sm_midi_t *m, int channel, int note, int velocity);
int sm_midi_control_change(sm_midi_t *m, int channel, int ctrl, int value);
int sm_midi_program_change(sm_midi_t *m, int channel, int program);
int sm_midi_pitch_bend(sm_midi_t *m, int channel, int value14);
int sm_midi_all_notes_off(sm_midi_t *m, int channel);

#ifdef __cplusplus
}
#endif

#endif /* _SPARC_MIDI_H */
