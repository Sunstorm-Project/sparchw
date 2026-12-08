/*
 * tcx_unmap_probe.c — Probe undocumented TCX register sets.
 *
 * Maps four regions whose contents are not used by either Sun's tcx
 * driver or our sparc-fb library, samples them across a few VBlank
 * periods, and prints non-zero offsets + words that change between
 * samples.
 *
 *   - reg 5        SBus 0x38000000  (sized like STIP/BLIT, marked "reserved")
 *   - reg 10 DHC   SBus 0x70080000  (Display Hardware Controller, untouched)
 *   - reg 11 ALT   SBus 0x700A0000  (128 KB of alternate registers)
 *   - sw ctrl pl   SBus 0x7000E000  (kmem-backed; tcx_intr increments a counter)
 *
 * READ ONLY. PROT_READ on every mmap. SIGBUS handler installed so a faulting
 * read prints the offset and bails on that region instead of killing us.
 *
 * Run from the SS4 console (no X needed). Output is human-readable.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <setjmp.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <sys/fbio.h>

/* Match the existing sparc_fb.c offset namespace.  /dev/fb mmap takes
 * SBus offsets directly and Solaris's tcx_mmap walks the tcx_map[]
 * table to translate. */
#define TCX_OFFSET_REG5         0x38000000u
#define TCX_OFFSET_DHC          0x70080000u
#define TCX_OFFSET_ALT          0x700A0000u
#define TCX_OFFSET_CTRLPLANE    0x7000E000u

#define SIZE_REG5_PROBE         0x4000u    /* sample first 16 KB only — full aperture is 8*fb_size */
#define SIZE_DHC                0x1000u
#define SIZE_ALT                0x20000u   /* 128 KB */
#define SIZE_CTRLPLANE          0x1000u

#define NUM_SAMPLES             4

static sigjmp_buf bus_jmp;
static volatile int bus_caught;

static void sigbus_handler(int sig)
{
    (void)sig;
    bus_caught = 1;
    siglongjmp(bus_jmp, 1);
}

static void install_sigbus(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    /* Solaris 7 declares sa_handler as void (*)(void); cast through to
     * avoid an incompatible-pointer warning under modern GCC -Werror. */
    sa.sa_handler = (void (*)())sigbus_handler;
    sa.sa_flags = 0;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGSEGV, &sa, NULL);
}

static int safe_read32(volatile unsigned int *addr, unsigned int *out)
{
    bus_caught = 0;
    if (sigsetjmp(bus_jmp, 1) == 0) {
        *out = *addr;
        return 0;
    }
    return -1;
}

/* Sample a region into a heap-allocated buffer.  Faulting words are
 * recorded as 0xDEADBEEF and counted in *fault_count. */
static int sample_region(volatile unsigned int *base, size_t size_bytes,
                         unsigned int *snapshot, int *fault_count)
{
    size_t i;
    size_t words = size_bytes / sizeof(unsigned int);
    int faults = 0;

    for (i = 0; i < words; i++) {
        unsigned int v;
        if (safe_read32(base + i, &v) == 0) {
            snapshot[i] = v;
        } else {
            snapshot[i] = 0xDEADBEEFu;
            faults++;
            /* Bail early if the very first read faults — region is unreadable */
            if (i == 0) {
                *fault_count = faults;
                return -1;
            }
        }
    }
    *fault_count = faults;
    return 0;
}

static int wait_vsync(int fb_fd)
{
    return ioctl(fb_fd, FBIOVERTICAL, 0);
}

/* Print non-zero, non-fault words from the first snapshot. */
static void dump_nonzero(const char *tag, const unsigned int *snap,
                         size_t size_bytes, unsigned int sbus_offset)
{
    size_t i, words = size_bytes / sizeof(unsigned int);
    int printed = 0;

    printf("\n=== %s @ SBus 0x%08x, %lu bytes ===\n",
           tag, sbus_offset, (unsigned long)size_bytes);
    printf("Non-zero words on first sample (max 64 shown):\n");
    for (i = 0; i < words && printed < 64; i++) {
        if (snap[i] != 0 && snap[i] != 0xDEADBEEFu) {
            printf("  +0x%05lx = 0x%08x\n",
                   (unsigned long)(i * 4), snap[i]);
            printed++;
        }
    }
    if (printed == 0)
        printf("  (none — region reads back all zeros)\n");
    else if (printed == 64)
        printf("  ... (truncated at 64)\n");
}

/* Compare snapshots word by word and print any word that changes between
 * any pair of samples.  Caps output at 32 changing words to keep the
 * console readable. */
static void dump_changes(const char *tag,
                         unsigned int snap[][SIZE_ALT / 4],
                         size_t size_bytes,
                         int num_samples)
{
    size_t i, words = size_bytes / sizeof(unsigned int);
    int printed = 0;

    printf("Words that change across %d samples (max 32 shown):\n", num_samples);
    for (i = 0; i < words && printed < 32; i++) {
        int s;
        unsigned int first = snap[0][i];
        int changed = 0;
        if (first == 0xDEADBEEFu)
            continue;
        for (s = 1; s < num_samples; s++) {
            if (snap[s][i] != first) { changed = 1; break; }
        }
        if (changed) {
            printf("  +0x%05lx :", (unsigned long)(i * 4));
            for (s = 0; s < num_samples; s++) {
                if (snap[s][i] == 0xDEADBEEFu)
                    printf(" <fault>");
                else
                    printf(" %08x", snap[s][i]);
            }
            printf("\n");
            printed++;
        }
    }
    (void)tag;
    if (printed == 0)
        printf("  (none — region is static across samples)\n");
    else if (printed == 32)
        printf("  ... (truncated at 32)\n");
}

struct region {
    const char    *name;
    unsigned int   sbus_offset;
    size_t         size;
};

int main(void)
{
    static const struct region regions[] = {
        { "reg5",    TCX_OFFSET_REG5,      SIZE_REG5_PROBE },
        { "DHC",     TCX_OFFSET_DHC,       SIZE_DHC        },
        { "ALT",     TCX_OFFSET_ALT,       SIZE_ALT        },
        { "ctrlpl",  TCX_OFFSET_CTRLPLANE, SIZE_CTRLPLANE  }
    };
    int n_regions = sizeof(regions) / sizeof(regions[0]);
    int r, s, fb_fd;
    struct fbtype fbt;

    /* Solaris 7 libc doesn't reliably flush block-buffered stdout on
     * exit when running under rsh (no tty on fd 1).  Disable buffering
     * so each printf reaches the wire as it's called. */
    setbuf(stdout, NULL);

    install_sigbus();

    fb_fd = open("/dev/fb", O_RDWR);
    if (fb_fd < 0) { perror("open /dev/fb"); return 1; }

    if (ioctl(fb_fd, FBIOGTYPE, &fbt) < 0) {
        perror("FBIOGTYPE");
        close(fb_fd);
        return 1;
    }
    printf("TCX %dx%d %dbpp, fb_size=0x%x\n",
           fbt.fb_width, fbt.fb_height, fbt.fb_depth, fbt.fb_size);

    for (r = 0; r < n_regions; r++) {
        const struct region *rg = &regions[r];
        volatile unsigned int *base;
        unsigned int (*snaps)[SIZE_ALT / 4];
        int fault_count;

        printf("\n--------------------------------------------------\n");
        printf("Region %s: mmap SBus 0x%08x size %lu...\n",
               rg->name, rg->sbus_offset, (unsigned long)rg->size);

        base = (volatile unsigned int *)mmap(NULL, rg->size,
            PROT_READ, MAP_SHARED, fb_fd, rg->sbus_offset);
        if (base == (volatile unsigned int *)MAP_FAILED) {
            printf("  mmap FAILED: %s\n", strerror(errno));
            continue;
        }
        printf("  mmap OK at %p\n", (void *)base);

        /* Allocate snapshot buffers. We oversize per-sample to SIZE_ALT
         * so the 2D dump_changes signature can be shared across regions. */
        snaps = calloc(NUM_SAMPLES, sizeof(*snaps));
        if (!snaps) {
            printf("  calloc failed\n");
            munmap((void *)base, rg->size);
            continue;
        }

        for (s = 0; s < NUM_SAMPLES; s++) {
            if (s > 0) {
                /* Wait a few vsyncs between samples to let counters tick */
                int v;
                for (v = 0; v < 3; v++) wait_vsync(fb_fd);
            }
            if (sample_region(base, rg->size, snaps[s], &fault_count) < 0) {
                printf("  Sample %d: first-read fault — region unreadable\n", s);
                break;
            }
            if (fault_count > 0)
                printf("  Sample %d: %d faulting words (marked DEADBEEF)\n",
                       s, fault_count);
        }

        if (s > 0) {
            dump_nonzero(rg->name, snaps[0], rg->size, rg->sbus_offset);
            if (s == NUM_SAMPLES)
                dump_changes(rg->name, snaps, rg->size, NUM_SAMPLES);
        }

        free(snaps);
        munmap((void *)base, rg->size);
    }

    close(fb_fd);
    printf("\nDone. No writes performed.\n");
    return 0;
}
