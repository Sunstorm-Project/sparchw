/*
 * sparc_midi.c — thin wrapper around /dev/midi0.
 *
 * The bppmidi kernel driver (installed by this package) exposes
 * /dev/bppmidi0 (symlinked as /dev/midi0) as a raw MIDI byte stream
 * character device.  Apps can open the device directly and call
 * write(); this library just gives a typed C API for convenience.
 */
#include "sparc_midi.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>

struct sm_midi_s {
    int fd;
};

sm_midi_t *
sm_midi_open(const char *device_path)
{
    sm_midi_t *m;
    int fd;

    if (device_path == NULL) {
        device_path = SM_MIDI_DEFAULT_DEVICE;
    }

    fd = open(device_path, O_WRONLY);
    if (fd < 0) {
        return NULL;
    }

    m = (sm_midi_t *)malloc(sizeof(*m));
    if (m == NULL) {
        close(fd);
        errno = ENOMEM;
        return NULL;
    }
    m->fd = fd;
    return m;
}

void
sm_midi_close(sm_midi_t *m)
{
    if (m == NULL) {
        return;
    }
    if (m->fd >= 0) {
        close(m->fd);
    }
    free(m);
}

int
sm_midi_send_raw(sm_midi_t *m, const unsigned char *data, size_t len)
{
    size_t bytes_written = 0;
    ssize_t write_result;

    if (m == NULL || m->fd < 0 || data == NULL) {
        errno = EINVAL;
        return -1;
    }

    while (bytes_written < len) {
        write_result = write(m->fd,
            data + bytes_written, len - bytes_written);
        if (write_result < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (write_result == 0) {
            errno = EPIPE;
            return -1;
        }
        bytes_written += (size_t)write_result;
    }
    return (int)bytes_written;
}

static int
send3(sm_midi_t *m, int status, int data1, int data2)
{
    unsigned char buffer[3];
    buffer[0] = (unsigned char)(status & 0xFF);
    buffer[1] = (unsigned char)(data1 & 0x7F);
    buffer[2] = (unsigned char)(data2 & 0x7F);
    return sm_midi_send_raw(m, buffer, 3) == 3 ? 0 : -1;
}

static int
send2(sm_midi_t *m, int status, int data1)
{
    unsigned char buffer[2];
    buffer[0] = (unsigned char)(status & 0xFF);
    buffer[1] = (unsigned char)(data1 & 0x7F);
    return sm_midi_send_raw(m, buffer, 2) == 2 ? 0 : -1;
}

int
sm_midi_note_on(sm_midi_t *m, int channel, int note, int velocity)
{
    return send3(m, 0x90 | (channel & 0x0F), note, velocity);
}

int
sm_midi_note_off(sm_midi_t *m, int channel, int note, int velocity)
{
    return send3(m, 0x80 | (channel & 0x0F), note, velocity);
}

int
sm_midi_control_change(sm_midi_t *m, int channel, int ctrl, int value)
{
    return send3(m, 0xB0 | (channel & 0x0F), ctrl, value);
}

int
sm_midi_program_change(sm_midi_t *m, int channel, int program)
{
    return send2(m, 0xC0 | (channel & 0x0F), program);
}

int
sm_midi_pitch_bend(sm_midi_t *m, int channel, int value14)
{
    int lsb = value14 & 0x7F;
    int msb = (value14 >> 7) & 0x7F;
    return send3(m, 0xE0 | (channel & 0x0F), lsb, msb);
}

int
sm_midi_all_notes_off(sm_midi_t *m, int channel)
{
    return sm_midi_control_change(m, channel, 123, 0);
}
