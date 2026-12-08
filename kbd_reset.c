/*
 * kbd_reset — restore /dev/kbd routing after a SIGKILLed sparc_input client.
 *
 * sparc_input puts /dev/kbd into KIOCSDIRECT(1) + KIOCTRANS(TR_UNTRANS_EVENT)
 * so it sees raw Firm_events instead of the kernel-routed conskbd → console
 * stream.  A clean exit (or any catchable signal) restores the prior state
 * via the recovery handlers in sparc_input.c.  SIGKILL skips the handlers
 * and leaves the keyboard wedged — no characters reach the console
 * login prompt or any tty until something puts /dev/kbd back into
 * KIOCSDIRECT(0) + KIOCTRANS(TR_ASCII).
 *
 * This program does exactly that.  Run it via rsh from another machine
 * after `pkill -9 scummvm` (or any sparc_input client) on the SS-4
 * console wedges the keyboard.
 *
 * Part of the Sunstorm Project.
 */

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>

#include <sys/kbd.h>
#include <sys/kbio.h>

int main(int argc, char *argv[])
{
    const char *path = "/dev/kbd";
    int quiet = 0;
    int i;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-q") == 0) {
            quiet = 1;
        } else if (argv[i][0] != '-') {
            path = argv[i];
        } else {
            fprintf(stderr,
                    "usage: kbd_reset [-q] [/dev/kbd]\n"
                    "  Restores KIOCSDIRECT(0) + KIOCTRANS(TR_ASCII) on the\n"
                    "  given /dev/kbd device, recovering from a sparc_input\n"
                    "  client that exited via SIGKILL or a similar uncatch-\n"
                    "  able signal.\n");
            return 2;
        }
    }

    int fd = open(path, O_RDWR);
    if (fd < 0) {
        perror(path);
        return 1;
    }

    /* KIOCSDIRECT(0) returns the kbd to the conskbd → /dev/console route. */
    int direct = 0;
    if (ioctl(fd, KIOCSDIRECT, &direct) < 0) {
        perror("KIOCSDIRECT");
        close(fd);
        return 1;
    }

    /* TR_ASCII is the kernel default the console login expects. */
    int mode = TR_ASCII;
    if (ioctl(fd, KIOCTRANS, &mode) < 0) {
        perror("KIOCTRANS");
        close(fd);
        return 1;
    }

    close(fd);

    if (!quiet) {
        printf("kbd_reset: %s restored to KIOCSDIRECT(0) + KIOCTRANS(TR_ASCII)\n",
               path);
    }
    return 0;
}
