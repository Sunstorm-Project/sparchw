/*
 * vsync_test.c — exercise sparc_fb_int_counter() and sparc_fb_vsync_fast()
 * from libsparc_fb.  Compares them to FBIOVERTICAL.
 *
 * Run as root (after killing Xsun) on real SS-4 hardware.
 */
#include "sparc_fb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/time.h>

static long usec_diff(struct timeval *t0, struct timeval *t1)
{
    return (t1->tv_sec  - t0->tv_sec)  * 1000000L
         + (t1->tv_usec - t0->tv_usec);
}

int main(void)
{
    sparc_fb_context ctx;
    int i, rounds = 200;
    struct timeval t0, t1;
    long us_ioctl, us_fast;
    unsigned int c0, c1;

    setbuf(stdout, NULL);

    if (sparc_fb_init(&ctx) != 0) {
        fprintf(stderr, "sparc_fb_init failed\n");
        return 1;
    }
    printf("sparc_fb initialized: %dx%d %dbpp, have_ctrlplane=%d, ticks/vsync=%u\n",
           ctx.fb_width, ctx.fb_height, ctx.fb_depth,
           ctx.have_ctrlplane, ctx.ctrlplane_ticks_per_vsync);

    if (!ctx.have_ctrlplane) {
        printf("Control plane not available — cheap vsync inactive.\n");
        printf("(Was Xsun running at init time?)\n");
        sparc_fb_shutdown(&ctx);
        return 0;
    }

    /* Show counter ticks over 1 sec for sanity. */
    c0 = sparc_fb_int_counter(&ctx);
    sleep(1);
    c1 = sparc_fb_int_counter(&ctx);
    printf("\nCounter rate: %u ticks/sec (expect ~76 * %u = %u)\n",
           c1 - c0, ctx.ctrlplane_ticks_per_vsync,
           76 * ctx.ctrlplane_ticks_per_vsync);

    /* Time FBIOVERTICAL */
    gettimeofday(&t0, NULL);
    for (i = 0; i < rounds; i++) sparc_fb_vsync(&ctx);
    gettimeofday(&t1, NULL);
    us_ioctl = usec_diff(&t0, &t1);

    /* Time sparc_fb_vsync_fast (counter-based) */
    gettimeofday(&t0, NULL);
    for (i = 0; i < rounds; i++) sparc_fb_vsync_fast(&ctx);
    gettimeofday(&t1, NULL);
    us_fast = usec_diff(&t0, &t1);

    printf("\n%d rounds:\n", rounds);
    printf("  sparc_fb_vsync()      : %ld us total, %ld us/call\n",
           us_ioctl, us_ioctl / rounds);
    printf("  sparc_fb_vsync_fast() : %ld us total, %ld us/call\n",
           us_fast,  us_fast  / rounds);
    printf("  Speedup: %.2fx\n", (double)us_ioctl / (double)us_fast);

    sparc_fb_shutdown(&ctx);
    return 0;
}
