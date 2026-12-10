/*
 * midi_send — Send MIDI messages through the bppmidi daemon.
 *
 * Connects to the bppmidi_bitbang daemon's Unix socket and sends
 * MIDI data.  Useful for verifying MIDI OUT hardware.
 *
 * Usage:
 *   midi_send [-s socket] note <channel> <note> <velocity>
 *   midi_send [-s socket] cc <channel> <controller> <value>
 *   midi_send [-s socket] raw <hex bytes...>
 *   midi_send [-s socket] scale [channel]
 *
 * Examples:
 *   midi_send note 1 60 100       # Note On C4, velocity 100, channel 1
 *   midi_send cc 1 7 64           # CC#7 (volume) = 64, channel 1
 *   midi_send raw 90 3C 64        # Raw Note On C4
 *   midi_send scale                # Play C major scale on channel 1
 *
 * Build:
 *   cc -o midi_send midi_send.c -lsocket -lnsl
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/time.h>

#define SOCKET_PATH_DEFAULT "/tmp/bppmidi.sock"

/* MIDI status bytes */
#define MIDI_NOTE_OFF       0x80
#define MIDI_NOTE_ON        0x90
#define MIDI_CONTROL_CHANGE 0xB0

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
        fprintf(stderr, "midi_send: cannot connect to %s: %s\n",
            socket_path, strerror(errno));
        close(socket_fd);
        return -1;
    }

    return socket_fd;
}

/* ------------------------------------------------------------------ */
/*  Send helpers                                                       */
/* ------------------------------------------------------------------ */

static int
send_bytes(int socket_fd, const unsigned char *data, int data_length)
{
    int bytes_written;

    bytes_written = write(socket_fd, data, data_length);
    if (bytes_written != data_length) {
        perror("write");
        return -1;
    }
    return 0;
}

static void
delay_milliseconds(unsigned int milliseconds)
{
    struct timeval start_time, current_time;
    unsigned int elapsed_microseconds;
    unsigned int target_microseconds = milliseconds * 1000;

    gettimeofday(&start_time, NULL);
    for (;;) {
        gettimeofday(&current_time, NULL);
        elapsed_microseconds =
            (current_time.tv_sec - start_time.tv_sec) * 1000000 +
            (current_time.tv_usec - start_time.tv_usec);
        if (elapsed_microseconds >= target_microseconds)
            break;
    }
}

/* ------------------------------------------------------------------ */
/*  Commands                                                           */
/* ------------------------------------------------------------------ */

static int
command_note(int socket_fd, int channel, int note_number, int velocity)
{
    unsigned char note_on_message[3];
    unsigned char note_off_message[3];

    if (channel < 1 || channel > 16) {
        fprintf(stderr, "midi_send: channel must be 1-16\n");
        return 1;
    }
    if (note_number < 0 || note_number > 127) {
        fprintf(stderr, "midi_send: note must be 0-127\n");
        return 1;
    }
    if (velocity < 0 || velocity > 127) {
        fprintf(stderr, "midi_send: velocity must be 0-127\n");
        return 1;
    }

    note_on_message[0] = MIDI_NOTE_ON | (channel - 1);
    note_on_message[1] = note_number;
    note_on_message[2] = velocity;

    printf("Note On:  ch=%d note=%d vel=%d [%02X %02X %02X]\n",
        channel, note_number, velocity,
        note_on_message[0], note_on_message[1], note_on_message[2]);

    if (send_bytes(socket_fd, note_on_message, 3) != 0)
        return 1;

    /* Hold for 500 ms, then send Note Off */
    delay_milliseconds(500);

    note_off_message[0] = MIDI_NOTE_OFF | (channel - 1);
    note_off_message[1] = note_number;
    note_off_message[2] = 0;

    printf("Note Off: ch=%d note=%d [%02X %02X %02X]\n",
        channel, note_number,
        note_off_message[0], note_off_message[1], note_off_message[2]);

    return send_bytes(socket_fd, note_off_message, 3);
}

static int
command_cc(int socket_fd, int channel, int controller_number, int value)
{
    unsigned char cc_message[3];

    if (channel < 1 || channel > 16) {
        fprintf(stderr, "midi_send: channel must be 1-16\n");
        return 1;
    }
    if (controller_number < 0 || controller_number > 127) {
        fprintf(stderr, "midi_send: controller must be 0-127\n");
        return 1;
    }
    if (value < 0 || value > 127) {
        fprintf(stderr, "midi_send: value must be 0-127\n");
        return 1;
    }

    cc_message[0] = MIDI_CONTROL_CHANGE | (channel - 1);
    cc_message[1] = controller_number;
    cc_message[2] = value;

    printf("CC: ch=%d cc=%d val=%d [%02X %02X %02X]\n",
        channel, controller_number, value,
        cc_message[0], cc_message[1], cc_message[2]);

    return send_bytes(socket_fd, cc_message, 3);
}

static int
command_raw(int socket_fd, int argument_count, char **arguments)
{
    unsigned char raw_buffer[256];
    int byte_index;
    unsigned long parsed_value;
    char *end_pointer;

    if (argument_count > 256) {
        fprintf(stderr, "midi_send: too many bytes (max 256)\n");
        return 1;
    }

    printf("Raw:");
    for (byte_index = 0; byte_index < argument_count; byte_index++) {
        parsed_value = strtoul(arguments[byte_index], &end_pointer, 16);
        if (*end_pointer != '\0' || parsed_value > 0xFF) {
            fprintf(stderr, "\nmidi_send: invalid hex byte '%s'\n",
                arguments[byte_index]);
            return 1;
        }
        raw_buffer[byte_index] = (unsigned char)parsed_value;
        printf(" %02X", raw_buffer[byte_index]);
    }
    printf("\n");

    return send_bytes(socket_fd, raw_buffer, argument_count);
}

static int
command_scale(int socket_fd, int channel)
{
    /* C major scale: C4 D4 E4 F4 G4 A4 B4 C5 */
    static const int scale_notes[] = { 60, 62, 64, 65, 67, 69, 71, 72 };
    static const int scale_length = 8;
    int note_index;
    unsigned char message[3];

    printf("Playing C major scale on channel %d...\n", channel);

    for (note_index = 0; note_index < scale_length; note_index++) {
        /* Note On */
        message[0] = MIDI_NOTE_ON | (channel - 1);
        message[1] = scale_notes[note_index];
        message[2] = 100;

        printf("  %s [%02X %02X %02X]\n",
            (const char *[]){"C4","D4","E4","F4","G4","A4","B4","C5"}[note_index],
            message[0], message[1], message[2]);

        if (send_bytes(socket_fd, message, 3) != 0)
            return 1;

        delay_milliseconds(300);

        /* Note Off */
        message[0] = MIDI_NOTE_OFF | (channel - 1);
        message[1] = scale_notes[note_index];
        message[2] = 0;

        if (send_bytes(socket_fd, message, 3) != 0)
            return 1;

        delay_milliseconds(50);
    }

    printf("Done.\n");
    return 0;
}

/* ------------------------------------------------------------------ */
/*  Entry point                                                        */
/* ------------------------------------------------------------------ */

static void
usage(const char *program_name)
{
    fprintf(stderr,
        "usage: %s [-s socket] <command> [args...]\n"
        "\n"
        "Commands:\n"
        "  note <channel> <note> <velocity>  Send Note On/Off\n"
        "  cc <channel> <controller> <value>  Send Control Change\n"
        "  raw <hex bytes...>                 Send raw MIDI bytes\n"
        "  scale [channel]                    Play C major scale\n"
        "\n"
        "Options:\n"
        "  -s socket  Unix socket path (default: %s)\n",
        program_name, SOCKET_PATH_DEFAULT);
}

int
main(int argc, char **argv)
{
    const char *socket_path = SOCKET_PATH_DEFAULT;
    int socket_fd;
    int option;
    int result = 0;

    while ((option = getopt(argc, argv, "s:h")) != -1) {
        switch (option) {
        case 's':
            socket_path = optarg;
            break;
        case 'h':
        default:
            usage(argv[0]);
            return 1;
        }
    }

    argc -= optind;
    argv += optind;

    if (argc < 1) {
        usage(argv[-optind]);
        return 1;
    }

    socket_fd = connect_to_daemon(socket_path);
    if (socket_fd < 0)
        return 1;

    if (strcmp(argv[0], "note") == 0) {
        if (argc != 4) {
            fprintf(stderr, "usage: midi_send note <channel> <note> <velocity>\n");
            result = 1;
        } else {
            result = command_note(socket_fd,
                atoi(argv[1]), atoi(argv[2]), atoi(argv[3]));
        }
    } else if (strcmp(argv[0], "cc") == 0) {
        if (argc != 4) {
            fprintf(stderr, "usage: midi_send cc <channel> <controller> <value>\n");
            result = 1;
        } else {
            result = command_cc(socket_fd,
                atoi(argv[1]), atoi(argv[2]), atoi(argv[3]));
        }
    } else if (strcmp(argv[0], "raw") == 0) {
        if (argc < 2) {
            fprintf(stderr, "usage: midi_send raw <hex bytes...>\n");
            result = 1;
        } else {
            result = command_raw(socket_fd, argc - 1, argv + 1);
        }
    } else if (strcmp(argv[0], "scale") == 0) {
        int channel = (argc >= 2) ? atoi(argv[1]) : 1;
        result = command_scale(socket_fd, channel);
    } else {
        fprintf(stderr, "midi_send: unknown command '%s'\n", argv[0]);
        usage(argv[-optind]);
        result = 1;
    }

    close(socket_fd);
    return result;
}
