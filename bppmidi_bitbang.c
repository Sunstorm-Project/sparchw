/*
 * bppmidi_bitbang — MIDI bit-bang daemon for the SPARC bpp parallel port.
 *
 * Provides a /tmp/bppmidi.sock Unix domain socket that higher-level MIDI
 * applications (playmidi, midish, etc.) connect to for sending and
 * receiving MIDI messages.
 *
 * Protocol over the socket is raw MIDI bytes — no framing.  The daemon
 * handles the 31.25 kbaud bit-bang timing on the parallel port.
 *
 * Pin assignments (matching sparc-midi-adapter hardware):
 *   D0 (DB-25 pin 2)  — MIDI OUT serial data
 *   D1 (DB-25 pin 3)  — MIDI OUT/THRU +5V reference (held high)
 *   D2 (DB-25 pin 4)  — MIDI THRU serial data
 *   D7 (DB-25 pin 9)  — MIDI IN opto VCC (held high)
 *   nError (pin 15)    — MIDI IN serial data (opto output)
 *
 * Data register idle state: 0x86 (D7 | D2 | D1 high, D0 high = MIDI idle)
 *
 * MIDI serial format: 1 start bit (low), 8 data bits (LSB first), 1 stop bit (high)
 * Baud rate: 31250 bps → 32 µs per bit
 *
 * Build:
 *   cc -o bppmidi_bitbang bppmidi_bitbang.c -lsocket -lnsl
 *
 * Usage:
 *   bppmidi_bitbang [-d /dev/bppmidi0] [-s /tmp/bppmidi.sock] [-f]
 *     -d  device path (default: /dev/bppmidi0)
 *     -s  socket path (default: /tmp/bppmidi.sock)
 *     -f  run in foreground (default: daemonize)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/ioctl.h>
#include <sys/time.h>

#include "bppmidi.h"

/* ------------------------------------------------------------------ */
/*  Constants                                                         */
/* ------------------------------------------------------------------ */

#define MIDI_BAUD           31250
#define BIT_PERIOD_USEC     32          /* 1000000 / 31250 = 32 µs */
#define BYTE_PERIOD_USEC    320         /* 10 bits × 32 µs */

/* Data register bit positions */
#define DATA_D0             0x01        /* MIDI OUT data */
#define DATA_D1             0x02        /* MIDI OUT/THRU +5V ref (held high) */
#define DATA_D2             0x04        /* MIDI THRU data */
#define DATA_D7             0x80        /* MIDI IN opto VCC (held high) */

/* Idle state: D7, D2, D1, D0 all high (MIDI idle = mark = high) */
#define DATA_IDLE           (DATA_D7 | DATA_D2 | DATA_D1 | DATA_D0)

/* Power pins that must always stay high */
#define DATA_POWER_MASK     (DATA_D7 | DATA_D2 | DATA_D1)

/*
 * BPP register offsets — from sys/bpp_reg.h.
 * Same layout on all SPARC platforms with SUNW,bpp.
 */
#define BPP_DATA_REG_OFF    0x14        /* parallel port data byte       */
#define BPP_IN_PINS_OFF     0x17        /* input pins register           */
#define BPP_IN_ERR_PIN      0x01        /* ERR/nError bit in in_pins     */

#define MAX_CLIENTS         4
#define RECV_BUF_SIZE       256
#define SOCKET_PATH_DEFAULT "/tmp/bppmidi.sock"
#define DEVICE_PATH_DEFAULT "/dev/bppmidi0"

/* ------------------------------------------------------------------ */
/*  Global state                                                      */
/* ------------------------------------------------------------------ */

static int device_fd = -1;
static int listen_fd = -1;
static int client_fds[MAX_CLIENTS];
static int client_count = 0;
static volatile int running = 1;
static int foreground_mode = 0;

/* ------------------------------------------------------------------ */
/*  Low-level register access via bppmidi ioctls                      */
/* ------------------------------------------------------------------ */

static int
write_data_register(unsigned char value)
{
    struct bppmidi_regop regop;

    regop.offset = BPP_DATA_REG_OFF;
    regop.value = value;
    return ioctl(device_fd, BPPMIDI_IOC_POKE8, &regop);
}

static int
read_in_pins(unsigned char *value_out)
{
    struct bppmidi_regop regop;
    int result;

    regop.offset = BPP_IN_PINS_OFF;
    regop.value = 0;
    result = ioctl(device_fd, BPPMIDI_IOC_PEEK8, &regop);
    if (result == 0)
        *value_out = (unsigned char)regop.value;
    return result;
}

/* ------------------------------------------------------------------ */
/*  Microsecond timing                                                */
/* ------------------------------------------------------------------ */

static void
delay_microseconds(unsigned int microseconds)
{
    struct timeval start_time, current_time;
    unsigned int elapsed_microseconds;

    gettimeofday(&start_time, NULL);
    for (;;) {
        gettimeofday(&current_time, NULL);
        elapsed_microseconds =
            (current_time.tv_sec - start_time.tv_sec) * 1000000 +
            (current_time.tv_usec - start_time.tv_usec);
        if (elapsed_microseconds >= microseconds)
            break;
    }
}

/* ------------------------------------------------------------------ */
/*  MIDI OUT — transmit one byte on D0                                */
/* ------------------------------------------------------------------ */

/*
 * Transmit a single MIDI byte on D0.  D1, D2, D7 are held in their
 * required states throughout.
 *
 * MIDI serial format (31250 baud, 8N1):
 *   - Start bit: D0 low for 32 µs
 *   - 8 data bits: LSB first, D0 high/low for 32 µs each
 *   - Stop bit: D0 high for 32 µs
 */
static void
midi_out_send_byte(unsigned char midi_byte)
{
    unsigned char data_register_value;
    int bit_index;

    /* Start bit — pull D0 low */
    data_register_value = DATA_POWER_MASK;   /* D0 = 0 */
    write_data_register(data_register_value);
    delay_microseconds(BIT_PERIOD_USEC);

    /* 8 data bits, LSB first */
    for (bit_index = 0; bit_index < 8; bit_index++) {
        if (midi_byte & (1 << bit_index))
            data_register_value = DATA_POWER_MASK | DATA_D0;
        else
            data_register_value = DATA_POWER_MASK;
        write_data_register(data_register_value);
        delay_microseconds(BIT_PERIOD_USEC);
    }

    /* Stop bit — D0 high (idle) */
    write_data_register(DATA_IDLE);
    delay_microseconds(BIT_PERIOD_USEC);
}

/* ------------------------------------------------------------------ */
/*  MIDI THRU — transmit one byte on D2                               */
/* ------------------------------------------------------------------ */

static void
midi_thru_send_byte(unsigned char midi_byte)
{
    unsigned char data_register_value;
    int bit_index;

    /* Start bit — pull D2 low, keep D0 idle high */
    data_register_value = (DATA_D7 | DATA_D1 | DATA_D0);  /* D2 = 0 */
    write_data_register(data_register_value);
    delay_microseconds(BIT_PERIOD_USEC);

    /* 8 data bits, LSB first */
    for (bit_index = 0; bit_index < 8; bit_index++) {
        if (midi_byte & (1 << bit_index))
            data_register_value = (DATA_D7 | DATA_D2 | DATA_D1 | DATA_D0);
        else
            data_register_value = (DATA_D7 | DATA_D1 | DATA_D0);
        write_data_register(data_register_value);
        delay_microseconds(BIT_PERIOD_USEC);
    }

    /* Stop bit — D2 high (idle) */
    write_data_register(DATA_IDLE);
    delay_microseconds(BIT_PERIOD_USEC);
}

/* ------------------------------------------------------------------ */
/*  MIDI IN — receive one byte from nError                            */
/* ------------------------------------------------------------------ */

/*
 * Poll for and receive a single MIDI byte from the nError input.
 * Returns 1 if a byte was received, 0 if no start bit detected.
 *
 * The optocoupler inverts the signal, so:
 *   nError low  = MIDI mark (idle/1)
 *   nError high = MIDI space (start/0)
 */
static int
midi_in_receive_byte(unsigned char *byte_out)
{
    unsigned char status_value;
    unsigned char received_byte = 0;
    int bit_index;

    /* Check for start bit (nError goes high = space) */
    if (read_in_pins(&status_value) != 0)
        return 0;
    if (!(status_value & BPP_IN_ERR_PIN))
        return 0;   /* Still idle (low = mark) — no start bit */

    /* Wait half a bit period to sample in the middle of each bit */
    delay_microseconds(BIT_PERIOD_USEC / 2);

    /* Verify start bit is still there (debounce) */
    if (read_in_pins(&status_value) != 0)
        return 0;
    if (!(status_value & BPP_IN_ERR_PIN))
        return 0;   /* False start */

    /* Wait to the middle of the first data bit */
    delay_microseconds(BIT_PERIOD_USEC);

    /* Read 8 data bits, LSB first */
    for (bit_index = 0; bit_index < 8; bit_index++) {
        if (read_in_pins(&status_value) != 0)
            return 0;
        if (status_value & BPP_IN_ERR_PIN)
            received_byte |= (1 << bit_index);  /* high = 1 (inverted: space = data 1) */
        delay_microseconds(BIT_PERIOD_USEC);
    }

    /* Wait through stop bit */
    delay_microseconds(BIT_PERIOD_USEC);

    *byte_out = received_byte;
    return 1;
}

/* ------------------------------------------------------------------ */
/*  Socket server                                                     */
/* ------------------------------------------------------------------ */

static int
create_listen_socket(const char *socket_path)
{
    struct sockaddr_un server_address;
    int socket_fd;

    unlink(socket_path);

    socket_fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (socket_fd < 0) {
        perror("socket");
        return -1;
    }

    memset(&server_address, 0, sizeof(server_address));
    server_address.sun_family = AF_UNIX;
    strncpy(server_address.sun_path, socket_path,
        sizeof(server_address.sun_path) - 1);

    if (bind(socket_fd, (struct sockaddr *)&server_address,
        sizeof(server_address)) < 0) {
        perror("bind");
        close(socket_fd);
        return -1;
    }

    chmod(socket_path, 0666);

    if (listen(socket_fd, 4) < 0) {
        perror("listen");
        close(socket_fd);
        return -1;
    }

    return socket_fd;
}

static void
accept_client(void)
{
    int new_fd;

    new_fd = accept(listen_fd, NULL, NULL);
    if (new_fd < 0)
        return;

    if (client_count >= MAX_CLIENTS) {
        close(new_fd);
        return;
    }

    /* Set non-blocking */
    fcntl(new_fd, F_SETFL, O_NONBLOCK);
    client_fds[client_count++] = new_fd;

    if (foreground_mode)
        fprintf(stderr, "bppmidi: client connected (fd=%d, total=%d)\n",
            new_fd, client_count);
}

static void
remove_client(int index)
{
    if (foreground_mode)
        fprintf(stderr, "bppmidi: client disconnected (fd=%d)\n",
            client_fds[index]);

    close(client_fds[index]);
    /* Shift remaining clients down */
    for (int shift_index = index; shift_index < client_count - 1; shift_index++)
        client_fds[shift_index] = client_fds[shift_index + 1];
    client_count--;
}

/* ------------------------------------------------------------------ */
/*  Broadcast received MIDI IN bytes to all connected clients         */
/* ------------------------------------------------------------------ */

static void
broadcast_to_clients(unsigned char midi_byte)
{
    int client_index;

    for (client_index = client_count - 1; client_index >= 0; client_index--) {
        if (write(client_fds[client_index], &midi_byte, 1) <= 0) {
            if (errno != EAGAIN)
                remove_client(client_index);
        }
    }
}

/* ------------------------------------------------------------------ */
/*  Signal handling                                                   */
/* ------------------------------------------------------------------ */

static void
signal_handler(int signal_number)
{
    running = 0;
}

/* ------------------------------------------------------------------ */
/*  Main loop                                                         */
/* ------------------------------------------------------------------ */

static void
main_loop(void)
{
    struct pollfd poll_fds[1 + MAX_CLIENTS];
    unsigned char receive_buffer[RECV_BUF_SIZE];
    unsigned char midi_in_byte;
    int poll_count, poll_result;
    int client_index;
    ssize_t bytes_read;
    int byte_index;

    while (running) {
        /* Check for MIDI IN data (non-blocking) */
        if (midi_in_receive_byte(&midi_in_byte)) {
            /* Send to all clients */
            broadcast_to_clients(midi_in_byte);
            /* Echo to THRU */
            midi_thru_send_byte(midi_in_byte);
        }

        /* Build poll set: listen socket + all clients */
        poll_count = 0;
        poll_fds[poll_count].fd = listen_fd;
        poll_fds[poll_count].events = POLLIN;
        poll_count++;

        for (client_index = 0; client_index < client_count; client_index++) {
            poll_fds[poll_count].fd = client_fds[client_index];
            poll_fds[poll_count].events = POLLIN;
            poll_count++;
        }

        /* Short poll — we need to keep checking MIDI IN */
        poll_result = poll(poll_fds, poll_count, 1 /* 1 ms timeout */);
        if (poll_result < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (poll_result == 0)
            continue;

        /* New connection? */
        if (poll_fds[0].revents & POLLIN)
            accept_client();

        /* Data from clients → MIDI OUT */
        for (client_index = client_count - 1; client_index >= 0; client_index--) {
            if (!(poll_fds[1 + client_index].revents & POLLIN))
                continue;

            bytes_read = read(client_fds[client_index], receive_buffer,
                RECV_BUF_SIZE);
            if (bytes_read <= 0) {
                remove_client(client_index);
                continue;
            }

            /* Transmit each byte on MIDI OUT */
            for (byte_index = 0; byte_index < bytes_read; byte_index++)
                midi_out_send_byte(receive_buffer[byte_index]);
        }
    }
}

/* ------------------------------------------------------------------ */
/*  Entry point                                                       */
/* ------------------------------------------------------------------ */

static void
usage(const char *program_name)
{
    fprintf(stderr,
        "usage: %s [-d device] [-s socket] [-f]\n"
        "  -d  bppmidi device path (default: %s)\n"
        "  -s  Unix socket path (default: %s)\n"
        "  -f  run in foreground\n",
        program_name, DEVICE_PATH_DEFAULT, SOCKET_PATH_DEFAULT);
}

int
main(int argc, char **argv)
{
    const char *device_path = DEVICE_PATH_DEFAULT;
    const char *socket_path = SOCKET_PATH_DEFAULT;
    int option;

    while ((option = getopt(argc, argv, "d:s:fh")) != -1) {
        switch (option) {
        case 'd':
            device_path = optarg;
            break;
        case 's':
            socket_path = optarg;
            break;
        case 'f':
            foreground_mode = 1;
            break;
        case 'h':
        default:
            usage(argv[0]);
            return 1;
        }
    }

    /* Open the bppmidi device */
    device_fd = open(device_path, O_RDWR);
    if (device_fd < 0) {
        fprintf(stderr, "bppmidi_bitbang: cannot open %s: %s\n",
            device_path, strerror(errno));
        return 1;
    }

    /* Set idle state — power pins + D0 high */
    if (write_data_register(DATA_IDLE) != 0) {
        fprintf(stderr, "bppmidi_bitbang: cannot write data register: %s\n",
            strerror(errno));
        close(device_fd);
        return 1;
    }

    /* Create the listen socket */
    listen_fd = create_listen_socket(socket_path);
    if (listen_fd < 0) {
        close(device_fd);
        return 1;
    }

    /* Daemonize unless -f */
    if (!foreground_mode) {
        pid_t child_pid = fork();
        if (child_pid < 0) {
            perror("fork");
            close(listen_fd);
            close(device_fd);
            return 1;
        }
        if (child_pid > 0) {
            printf("bppmidi_bitbang: daemon started (pid %d)\n",
                (int)child_pid);
            return 0;
        }
        setsid();
        close(STDIN_FILENO);
        close(STDOUT_FILENO);
        close(STDERR_FILENO);
    } else {
        fprintf(stderr, "bppmidi_bitbang: listening on %s (device %s)\n",
            socket_path, device_path);
    }

    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    signal(SIGPIPE, SIG_IGN);

    main_loop();

    /* Clean up */
    write_data_register(0x00);  /* Power down adapter */

    for (int client_index = 0; client_index < client_count; client_index++)
        close(client_fds[client_index]);
    close(listen_fd);
    unlink(socket_path);
    close(device_fd);

    return 0;
}
