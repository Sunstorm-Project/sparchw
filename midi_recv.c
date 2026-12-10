/*
 * midi_recv — Listen for incoming MIDI messages from the bppmidi daemon.
 *
 * Connects to the bppmidi_bitbang daemon's Unix socket and displays
 * received MIDI data.  Useful for verifying MIDI IN hardware.
 *
 * Usage:
 *   midi_recv [-s socket] [-r] [-x]
 *     -s  Unix socket path (default: /tmp/bppmidi.sock)
 *     -r  raw hex dump mode (no message parsing)
 *     -x  exit after first complete message
 *
 * Build:
 *   cc -o midi_recv midi_recv.c -lsocket -lnsl
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/un.h>

#define SOCKET_PATH_DEFAULT "/tmp/bppmidi.sock"

/* MIDI status byte ranges */
#define MIDI_NOTE_OFF           0x80
#define MIDI_NOTE_ON            0x90
#define MIDI_POLY_AFTERTOUCH    0xA0
#define MIDI_CONTROL_CHANGE     0xB0
#define MIDI_PROGRAM_CHANGE     0xC0
#define MIDI_CHANNEL_AFTERTOUCH 0xD0
#define MIDI_PITCH_BEND         0xE0
#define MIDI_SYSTEM             0xF0

static volatile int running = 1;

static const char *note_names[] = {
    "C", "C#", "D", "D#", "E", "F",
    "F#", "G", "G#", "A", "A#", "B"
};

/* ------------------------------------------------------------------ */
/*  Signal handling                                                    */
/* ------------------------------------------------------------------ */

static void
signal_handler(int signal_number)
{
    running = 0;
}

/* ------------------------------------------------------------------ */
/*  Socket connection                                                  */
/* ------------------------------------------------------------------ */

static int
connect_to_daemon(const char *socket_path)
{
    struct sockaddr_un server_address;
    int socket_fd;

    socket_fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (socket_fd < 0) {
        perror("socket");
        return -1;
    }

    memset(&server_address, 0, sizeof(server_address));
    server_address.sun_family = AF_UNIX;
    strncpy(server_address.sun_path, socket_path,
        sizeof(server_address.sun_path) - 1);

    if (connect(socket_fd, (struct sockaddr *)&server_address,
        sizeof(server_address)) < 0) {
        fprintf(stderr, "midi_recv: cannot connect to %s: %s\n",
            socket_path, strerror(errno));
        close(socket_fd);
        return -1;
    }

    return socket_fd;
}

/* ------------------------------------------------------------------ */
/*  Note name formatting                                               */
/* ------------------------------------------------------------------ */

static void
format_note_name(int note_number, char *output_buffer, int buffer_size)
{
    int octave = (note_number / 12) - 1;
    int pitch_class = note_number % 12;

    snprintf(output_buffer, buffer_size, "%s%d",
        note_names[pitch_class], octave);
}

/* ------------------------------------------------------------------ */
/*  Message display                                                    */
/* ------------------------------------------------------------------ */

static void
display_message(const unsigned char *message_bytes, int message_length)
{
    unsigned char status_byte;
    int channel;
    char note_name_buffer[8];
    int byte_index;

    if (message_length < 1)
        return;

    status_byte = message_bytes[0];

    /* Print raw hex first */
    printf("[");
    for (byte_index = 0; byte_index < message_length; byte_index++) {
        if (byte_index > 0) printf(" ");
        printf("%02X", message_bytes[byte_index]);
    }
    printf("] ");

    /* System messages */
    if (status_byte >= MIDI_SYSTEM) {
        switch (status_byte) {
        case 0xF0: printf("SysEx Start\n"); break;
        case 0xF1: printf("MTC Quarter Frame\n"); break;
        case 0xF2: printf("Song Position\n"); break;
        case 0xF3: printf("Song Select\n"); break;
        case 0xF6: printf("Tune Request\n"); break;
        case 0xF7: printf("SysEx End\n"); break;
        case 0xF8: printf("Clock\n"); break;
        case 0xFA: printf("Start\n"); break;
        case 0xFB: printf("Continue\n"); break;
        case 0xFC: printf("Stop\n"); break;
        case 0xFE: printf("Active Sensing\n"); break;
        case 0xFF: printf("System Reset\n"); break;
        default:   printf("System 0x%02X\n", status_byte); break;
        }
        fflush(stdout);
        return;
    }

    channel = (status_byte & 0x0F) + 1;

    switch (status_byte & 0xF0) {
    case MIDI_NOTE_OFF:
        if (message_length >= 3) {
            format_note_name(message_bytes[1], note_name_buffer,
                sizeof(note_name_buffer));
            printf("Note Off  ch=%-2d  note=%-3d (%s)  vel=%d\n",
                channel, message_bytes[1], note_name_buffer,
                message_bytes[2]);
        }
        break;

    case MIDI_NOTE_ON:
        if (message_length >= 3) {
            format_note_name(message_bytes[1], note_name_buffer,
                sizeof(note_name_buffer));
            if (message_bytes[2] == 0)
                printf("Note Off  ch=%-2d  note=%-3d (%s)  vel=0\n",
                    channel, message_bytes[1], note_name_buffer);
            else
                printf("Note On   ch=%-2d  note=%-3d (%s)  vel=%d\n",
                    channel, message_bytes[1], note_name_buffer,
                    message_bytes[2]);
        }
        break;

    case MIDI_POLY_AFTERTOUCH:
        if (message_length >= 3) {
            format_note_name(message_bytes[1], note_name_buffer,
                sizeof(note_name_buffer));
            printf("Poly AT   ch=%-2d  note=%-3d (%s)  pressure=%d\n",
                channel, message_bytes[1], note_name_buffer,
                message_bytes[2]);
        }
        break;

    case MIDI_CONTROL_CHANGE:
        if (message_length >= 3)
            printf("CC        ch=%-2d  cc=%-3d  val=%d\n",
                channel, message_bytes[1], message_bytes[2]);
        break;

    case MIDI_PROGRAM_CHANGE:
        if (message_length >= 2)
            printf("Program   ch=%-2d  prog=%d\n",
                channel, message_bytes[1]);
        break;

    case MIDI_CHANNEL_AFTERTOUCH:
        if (message_length >= 2)
            printf("Chan AT   ch=%-2d  pressure=%d\n",
                channel, message_bytes[1]);
        break;

    case MIDI_PITCH_BEND:
        if (message_length >= 3) {
            int bend_value =
                (message_bytes[2] << 7) | message_bytes[1];
            printf("Bend      ch=%-2d  val=%d (center=%d)\n",
                channel, bend_value, bend_value - 8192);
        }
        break;

    default:
        printf("Unknown status 0x%02X\n", status_byte);
        break;
    }

    fflush(stdout);
}

/* ------------------------------------------------------------------ */
/*  MIDI message parser (running status aware)                         */
/* ------------------------------------------------------------------ */

/*
 * Returns the expected data byte count for a given status byte.
 * Returns -1 for system exclusive (variable length) or unknown.
 */
static int
expected_data_bytes(unsigned char status_byte)
{
    if (status_byte < 0x80)
        return -1;

    switch (status_byte & 0xF0) {
    case MIDI_NOTE_OFF:
    case MIDI_NOTE_ON:
    case MIDI_POLY_AFTERTOUCH:
    case MIDI_CONTROL_CHANGE:
    case MIDI_PITCH_BEND:
        return 2;
    case MIDI_PROGRAM_CHANGE:
    case MIDI_CHANNEL_AFTERTOUCH:
        return 1;
    }

    /* System messages */
    switch (status_byte) {
    case 0xF1: return 1;  /* MTC Quarter Frame */
    case 0xF2: return 2;  /* Song Position */
    case 0xF3: return 1;  /* Song Select */
    case 0xF6:            /* Tune Request */
    case 0xF8:            /* Clock */
    case 0xFA:            /* Start */
    case 0xFB:            /* Continue */
    case 0xFC:            /* Stop */
    case 0xFE:            /* Active Sensing */
    case 0xFF:            /* System Reset */
        return 0;
    default:
        return -1;        /* SysEx or unknown */
    }
}

/* ------------------------------------------------------------------ */
/*  Main receive loop                                                  */
/* ------------------------------------------------------------------ */

static int
receive_loop(int socket_fd, int raw_mode, int exit_after_first)
{
    unsigned char read_byte;
    unsigned char message_buffer[256];
    int message_length = 0;
    int expected_length = 0;
    unsigned char running_status = 0;
    ssize_t bytes_read;
    int message_count = 0;

    printf("Listening for MIDI messages... (Ctrl-C to quit)\n");
    fflush(stdout);

    while (running) {
        bytes_read = read(socket_fd, &read_byte, 1);
        if (bytes_read <= 0) {
            if (bytes_read == 0) {
                printf("Daemon disconnected.\n");
                return 0;
            }
            if (errno == EINTR)
                continue;
            perror("read");
            return 1;
        }

        if (raw_mode) {
            printf("%02X ", read_byte);
            message_count++;
            if (message_count % 16 == 0)
                printf("\n");
            fflush(stdout);
            if (exit_after_first && (read_byte & 0x80))
                return 0;
            continue;
        }

        /* Status byte? */
        if (read_byte & 0x80) {
            /* Real-time messages can appear anywhere — display immediately */
            if (read_byte >= 0xF8) {
                unsigned char realtime_byte = read_byte;
                display_message(&realtime_byte, 1);
                if (exit_after_first)
                    return 0;
                continue;
            }

            /* New status byte — start fresh message */
            running_status = read_byte;
            message_buffer[0] = read_byte;
            message_length = 1;
            expected_length = expected_data_bytes(read_byte);

            /* Zero-data-byte messages — display immediately */
            if (expected_length == 0) {
                display_message(message_buffer, message_length);
                message_length = 0;
                if (exit_after_first)
                    return 0;
            }
        } else {
            /* Data byte */
            if (message_length == 0 && running_status != 0) {
                /* Running status — reuse previous status byte */
                message_buffer[0] = running_status;
                message_length = 1;
                expected_length = expected_data_bytes(running_status);
            }

            if (message_length > 0 && message_length < 256) {
                message_buffer[message_length++] = read_byte;

                if (expected_length > 0 &&
                    message_length == expected_length + 1) {
                    display_message(message_buffer, message_length);
                    message_length = 0;
                    if (exit_after_first)
                        return 0;
                }
            }
        }
    }

    printf("\n");
    return 0;
}

/* ------------------------------------------------------------------ */
/*  Entry point                                                        */
/* ------------------------------------------------------------------ */

static void
usage(const char *program_name)
{
    fprintf(stderr,
        "usage: %s [-s socket] [-r] [-x]\n"
        "  -s socket  Unix socket path (default: %s)\n"
        "  -r         raw hex dump mode (no parsing)\n"
        "  -x         exit after first complete message\n",
        program_name, SOCKET_PATH_DEFAULT);
}

int
main(int argc, char **argv)
{
    const char *socket_path = SOCKET_PATH_DEFAULT;
    int raw_mode = 0;
    int exit_after_first = 0;
    int socket_fd;
    int option;
    int result;

    while ((option = getopt(argc, argv, "s:rxh")) != -1) {
        switch (option) {
        case 's':
            socket_path = optarg;
            break;
        case 'r':
            raw_mode = 1;
            break;
        case 'x':
            exit_after_first = 1;
            break;
        case 'h':
        default:
            usage(argv[0]);
            return 1;
        }
    }

    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);

    socket_fd = connect_to_daemon(socket_path);
    if (socket_fd < 0)
        return 1;

    result = receive_loop(socket_fd, raw_mode, exit_after_first);

    close(socket_fd);
    return result;
}
