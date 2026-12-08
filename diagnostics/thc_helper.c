/*
 * thc_helper.c — setuid-root helper for TCX THC register access.
 *
 * Reads the tcx driver's softstate to find the kernel virtual address
 * of the THC registers, then reads/writes them via /dev/kmem.
 *
 * Install as setuid-root:
 *   chown root /opt/sst/bin/thc_helper
 *   chmod 4755 /opt/sst/bin/thc_helper
 *
 * Commands:
 *   thc_helper dump              — read and print all THC timing registers
 *   thc_helper read <offset>     — read one register (hex byte offset, e.g. 0x818)
 *   thc_helper write <offset> <value>  — write one register
 *   thc_helper save <file>       — save current registers to file
 *   thc_helper restore <file>    — restore registers from file
 *
 * Part of the Sunstorm Project
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/mman.h>

/* The tcx driver stores the THC base at softstate + 0xa0.
 * We find the softstate via modinfo + /dev/kmem.
 *
 * From modinfo: tcx driver loaded at a known address.
 * The first word of .data section is the softstate pointer (statep).
 * Then: softstate_ptr → instance 0 → softstate + 0xa0 = THC kva.
 */

/* THC register offsets from THC base (from cg6thc.h) */
#define THC_HCHS     0x800
#define THC_HCHSDVS  0x804
#define THC_HCHD     0x808
#define THC_HCVS     0x80C
#define THC_HCVD     0x810
#define THC_HCR      0x814
#define THC_HCMISC   0x818

static int kmem_fd = -1;

static int
kmem_read32(unsigned long kva, unsigned int *value)
{
    if (lseek(kmem_fd, (off_t)kva, SEEK_SET) == (off_t)-1) {
        perror("kmem seek");
        return -1;
    }
    if (read(kmem_fd, value, 4) != 4) {
        perror("kmem read");
        return -1;
    }
    return 0;
}

static int
kmem_write32(unsigned long kva, unsigned int value)
{
    if (lseek(kmem_fd, (off_t)kva, SEEK_SET) == (off_t)-1) {
        perror("kmem seek");
        return -1;
    }
    if (write(kmem_fd, &value, 4) != 4) {
        perror("kmem write");
        return -1;
    }
    return 0;
}

/*
 * Find the THC kernel virtual address by walking:
 *   1. tcx driver .data[0] = softstate head pointer
 *   2. ddi_get_soft_state(head, 0) = instance 0 softstate
 *   3. softstate[0xa0] = THC register base (kernel VA)
 *
 * We need the address of the tcx driver's statep variable.
 * This is the first word of the .data section.
 * We can find it from /dev/ksyms or by scanning modinfo output.
 */
static unsigned long
find_thc_kva(void)
{
    FILE *pipe;
    char line[256];
    unsigned long tcx_loadaddr = 0;
    unsigned long statep_addr;
    unsigned long statep_value;
    unsigned long softstate_ptr;
    unsigned long thc_kva;
    unsigned int val32;

    /* Get tcx driver load address from modinfo */
    pipe = popen("modinfo 2>/dev/null", "r");
    if (!pipe) {
        fprintf(stderr, "thc_helper: cannot run modinfo\n");
        return 0;
    }

    while (fgets(line, sizeof(line), pipe)) {
        if (strstr(line, "tcx") && strstr(line, "driver")) {
            /* Format: " 42 f5b0e7cc   2e72  54   1  tcx (tcx driver v6.2)" */
            char *addr_start = line;
            unsigned long id_val, size_val, info_val, rev_val;
            /* Skip leading spaces and parse fields */
            if (sscanf(line, " %lu %lx %lx %lu %lu",
                       &id_val, &tcx_loadaddr, &size_val, &info_val, &rev_val) >= 2) {
                break;
            }
        }
    }
    pclose(pipe);

    if (tcx_loadaddr == 0) {
        fprintf(stderr, "thc_helper: cannot find tcx driver in modinfo\n");
        return 0;
    }

    printf("thc_helper: tcx driver at 0x%lx\n", tcx_loadaddr);

    /* The .data section starts at loadaddr + text_size.
     * But actually, statep is at the very start of .data.
     * From our disassembly: .data offset 0x0000 = statep.
     * The ELF has .text then .data. Text size is 0x26dc (from _info symbol).
     * So statep is at loadaddr + 0x26e0 (aligned). But this varies.
     *
     * Better approach: use /dev/ksyms to find the symbol directly. */

    /* Find statep using adb against /dev/ksyms + /dev/kmem */
    pipe = popen("echo 'statep/X' | adb -k /dev/ksyms /dev/kmem 2>/dev/null", "r");
    if (pipe) {
        while (fgets(line, sizeof(line), pipe)) {
            /* Look for line like "statep:         f5bdf8f0" */
            char *colon = strchr(line, ':');
            if (colon && strstr(line, "statep")) {
                /* The value is after the colon, skip whitespace */
                char *valstr = colon + 1;
                while (*valstr == ' ' || *valstr == '\t') valstr++;
                sscanf(valstr, "%lx", &statep_addr);
            }
        }
        pclose(pipe);
    }

    if (statep_addr == 0) {
        fprintf(stderr, "thc_helper: cannot find statep via adb\n");
        return 0;
    }
    printf("thc_helper: statep at 0x%lx (from adb)\n", statep_addr);

    /* Read statep → softstate head */
    if (kmem_read32(statep_addr, &val32) < 0)
        return 0;
    statep_value = val32;
    printf("thc_helper: statep value (head) = 0x%lx\n", statep_value);

    if (statep_value == 0) {
        fprintf(stderr, "thc_helper: statep is NULL\n");
        return 0;
    }

    /* Solaris ddi_soft_state uses an array of pointers.
     * statep → array[0] = pointer to instance 0 softstate.
     * The array structure: first word is count, then pointers.
     * Actually, ddi_soft_state_zalloc stores: head → array_ptr → instance_ptrs
     * Let's just read through the indirection. */

    /* Solaris ddi_soft_state: statep points to a structure where
     * the first word is the instance 0 pointer directly.
     * (Confirmed by adb: *statep = 0xf5cc6800 which IS the softstate) */
    if (kmem_read32(statep_value, &val32) < 0)
        return 0;
    softstate_ptr = val32;
    printf("thc_helper: instance 0 softstate = 0x%08x\n", val32);

    if (val32 == 0) {
        fprintf(stderr, "thc_helper: instance 0 softstate is NULL\n");
        return 0;
    }

    /* softstate + 0xa0 = THC kernel virtual address */
    if (kmem_read32((unsigned long)val32 + 0xa0, &val32) < 0)
        return 0;
    thc_kva = val32;
    printf("thc_helper: THC kva = 0x%08x\n", val32);

    if (thc_kva == 0) {
        fprintf(stderr, "thc_helper: THC pointer is NULL\n");
        return 0;
    }

    return thc_kva;
}

static void
dump_thc(unsigned long thc_kva)
{
    unsigned int val;
    struct { int offset; const char *name; } regs[] = {
        { THC_HCHS,    "HCHS   " },
        { THC_HCHSDVS, "HCHSDVS" },
        { THC_HCHD,    "HCHD   " },
        { THC_HCVS,    "HCVS   " },
        { THC_HCVD,    "HCVD   " },
        { THC_HCR,     "HCR    " },
        { THC_HCMISC,  "HCMISC " },
    };
    int reg_index;

    printf("THC registers (kva=0x%lx):\n", thc_kva);
    for (reg_index = 0; reg_index < 7; reg_index++) {
        if (kmem_read32(thc_kva + regs[reg_index].offset, &val) == 0)
            printf("  %s [0x%03x] = 0x%08x\n",
                   regs[reg_index].name, regs[reg_index].offset, val);
        else
            printf("  %s [0x%03x] = READ FAILED\n",
                   regs[reg_index].name, regs[reg_index].offset);
    }
}

static int
save_thc(unsigned long thc_kva, const char *filename)
{
    FILE *save_file;
    unsigned int regs[7];
    int offsets[] = { THC_HCHS, THC_HCHSDVS, THC_HCHD, THC_HCVS, THC_HCVD, THC_HCR, THC_HCMISC };
    int reg_index;

    for (reg_index = 0; reg_index < 7; reg_index++) {
        if (kmem_read32(thc_kva + offsets[reg_index], &regs[reg_index]) < 0)
            return -1;
    }

    save_file = fopen(filename, "w");
    if (!save_file) {
        perror("fopen");
        return -1;
    }

    for (reg_index = 0; reg_index < 7; reg_index++)
        fprintf(save_file, "0x%03x 0x%08x\n", offsets[reg_index], regs[reg_index]);

    fclose(save_file);
    printf("Saved 7 THC registers to %s\n", filename);
    return 0;
}

static int
restore_thc(unsigned long thc_kva, const char *filename)
{
    FILE *restore_file;
    char line[64];
    int offset_val;
    unsigned int reg_val;

    restore_file = fopen(filename, "r");
    if (!restore_file) {
        perror("fopen");
        return -1;
    }

    while (fgets(line, sizeof(line), restore_file)) {
        if (sscanf(line, "0x%x 0x%x", &offset_val, &reg_val) == 2) {
            printf("  Writing [0x%03x] = 0x%08x\n", offset_val, reg_val);
            if (kmem_write32(thc_kva + offset_val, reg_val) < 0) {
                fclose(restore_file);
                return -1;
            }
        }
    }

    fclose(restore_file);
    printf("Restored THC registers from %s\n", filename);
    return 0;
}

int
main(int argc, char **argv)
{
    unsigned long thc_kva;

    if (argc < 2) {
        fprintf(stderr, "Usage: thc_helper dump\n");
        fprintf(stderr, "       thc_helper read <offset>\n");
        fprintf(stderr, "       thc_helper write <offset> <value>\n");
        fprintf(stderr, "       thc_helper save <file>\n");
        fprintf(stderr, "       thc_helper restore <file>\n");
        return 1;
    }

    kmem_fd = open("/dev/kmem", O_RDWR);
    if (kmem_fd < 0) {
        perror("open /dev/kmem");
        fprintf(stderr, "thc_helper must be run as root or setuid-root\n");
        return 1;
    }

    thc_kva = find_thc_kva();
    if (thc_kva == 0) {
        close(kmem_fd);
        return 1;
    }

    /* THC is memory-mapped I/O — /dev/kmem can't access it.
     * Use /dev/mem with the physical address instead.
     * Read the PFN from softstate+0xa4 (third word of the THC entry). */
    {
        unsigned int thc_pfn;
        int mem_fd;
        unsigned long thc_physaddr;

        /* Re-read softstate to get instance ptr */
        unsigned int statep_val, inst0_ptr;
        kmem_read32(thc_kva, &statep_val); /* dummy — thc_kva is set */

        /* We already found the softstate. The PFN is at softstate+0xac
         * (offset 0xa0=kva, 0xa4=size, 0xa8=size2, 0xac=pfn) */
        /* Actually from the adb dump: the 4th word of each 16-byte entry is the PFN.
         * THC entry at softstate+0xa0: kva=f597e000, 1000, 1000, 50300
         * So PFN is at softstate + 0xac */

        printf("thc_helper: switching to /dev/mem for THC access\n");
        close(kmem_fd);

        /* Re-open /dev/kmem just to read the PFN */
        kmem_fd = open("/dev/kmem", O_RDONLY);
        if (kmem_fd < 0) { perror("open /dev/kmem"); return 1; }

        /* Find instance 0 softstate pointer again */
        {
            unsigned long statep_addr_local = 0;
            FILE *p = popen("echo 'statep/X' | adb -k /dev/ksyms /dev/kmem 2>/dev/null", "r");
            if (p) {
                char buf[256];
                while (fgets(buf, sizeof(buf), p)) {
                    char *c = strchr(buf, ':');
                    if (c && strstr(buf, "statep")) {
                        char *v = c + 1;
                        while (*v == ' ') v++;
                        sscanf(v, "%lx", &statep_addr_local);
                    }
                }
                pclose(p);
            }
            if (statep_addr_local) {
                unsigned int head_val, inst0_val, pfn_val;
                kmem_read32(statep_addr_local, &head_val);
                kmem_read32(head_val, &inst0_val);
                /* PFN at inst0 + 0xac */
                kmem_read32((unsigned long)inst0_val + 0xac, &pfn_val);
                thc_pfn = pfn_val;
                printf("thc_helper: THC PFN = 0x%x, phys = 0x%lx\n",
                       thc_pfn, (unsigned long)thc_pfn * 4096);
            } else {
                fprintf(stderr, "thc_helper: cannot find statep for PFN\n");
                close(kmem_fd);
                return 1;
            }
        }
        close(kmem_fd);

        /* Now use /dev/mem to access the THC at its physical address */
        thc_physaddr = (unsigned long)thc_pfn * 4096;
        mem_fd = open("/dev/mem", O_RDWR);
        if (mem_fd < 0) {
            perror("open /dev/mem");
            return 1;
        }

        /* mmap the THC physical page */
        {
            volatile unsigned int *thc_regs;
            thc_regs = (volatile unsigned int *)mmap(NULL, 4096,
                PROT_READ | PROT_WRITE, MAP_SHARED,
                mem_fd, thc_physaddr);
            if (thc_regs == MAP_FAILED) {
                perror("mmap /dev/mem");
                close(mem_fd);
                return 1;
            }

            printf("thc_helper: THC mapped via /dev/mem at phys 0x%lx\n", thc_physaddr);

            /* Override thc_kva to point to our mmap'd regs for dump/read/write */
            thc_kva = (unsigned long)thc_regs;

            /* Switch kmem_fd to mem_fd for the read/write functions */
            /* Actually, we'll use direct pointer access instead of kmem */
        }

        /* For dump/read/write, use direct pointer access via mmap'd memory */
        if (strcmp(argv[1], "dump") == 0) {
            volatile unsigned int *thc = (volatile unsigned int *)thc_kva;
            printf("THC registers (via /dev/mem phys 0x%lx):\n", thc_physaddr);
            printf("  HCHS    [0x800] = 0x%08x\n", thc[0x800/4]);
            printf("  HCHSDVS [0x804] = 0x%08x\n", thc[0x804/4]);
            printf("  HCHD    [0x808] = 0x%08x\n", thc[0x808/4]);
            printf("  HCVS    [0x80c] = 0x%08x\n", thc[0x80c/4]);
            printf("  HCVD    [0x810] = 0x%08x\n", thc[0x810/4]);
            printf("  HCR     [0x814] = 0x%08x\n", thc[0x814/4]);
            printf("  HCMISC  [0x818] = 0x%08x\n", thc[0x818/4]);
            close(mem_fd);
            return 0;
        }

        close(mem_fd);
        return 0;
    }

    if (strcmp(argv[1], "dump") == 0) {
        dump_thc(thc_kva);

    } else if (strcmp(argv[1], "read") == 0 && argc >= 3) {
        unsigned int val;
        int offset = (int)strtol(argv[2], NULL, 0);
        if (kmem_read32(thc_kva + offset, &val) == 0)
            printf("0x%08x\n", val);

    } else if (strcmp(argv[1], "write") == 0 && argc >= 4) {
        int offset = (int)strtol(argv[2], NULL, 0);
        unsigned int val = (unsigned int)strtoul(argv[3], NULL, 0);
        if (kmem_write32(thc_kva + offset, val) == 0)
            printf("OK\n");

    } else if (strcmp(argv[1], "save") == 0 && argc >= 3) {
        save_thc(thc_kva, argv[2]);

    } else if (strcmp(argv[1], "restore") == 0 && argc >= 3) {
        restore_thc(thc_kva, argv[2]);

    } else {
        fprintf(stderr, "Unknown command: %s\n", argv[1]);
        close(kmem_fd);
        return 1;
    }

    close(kmem_fd);
    return 0;
}
