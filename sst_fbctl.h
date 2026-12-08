/*
 * sst_fbctl.h — ioctl definitions for the sst_fbctl kernel module.
 * Shared between kernel module and userland helper.
 */
#ifndef SST_FBCTL_H
#define SST_FBCTL_H

#define SST_FBCTL_IOC     ('K' << 8)
#define SST_FBCTL_READ32  (SST_FBCTL_IOC | 1)
#define SST_FBCTL_WRITE32 (SST_FBCTL_IOC | 2)
#define SST_FBCTL_MAP_REGISTERS (SST_FBCTL_IOC | 3)   /* map a TCX register set */
#define SST_FBCTL_READ8   (SST_FBCTL_IOC | 4)   /* byte-wide read (ldub) */
#define SST_FBCTL_WRITE8  (SST_FBCTL_IOC | 5)   /* byte-wide write (stb) */
#define SST_FBCTL_DRIVER_MAPPING (SST_FBCTL_IOC | 6)  /* get TCX driver's own KVA */

struct sst_fbctl_req {
    unsigned int address;    /* kernel virtual address */
    unsigned int value;      /* value read or to write */
};

/* Map a TCX register set. Returns the KVA in the address field. */
struct sst_fbctl_map_req {
    unsigned int reg_set;    /* register set number (0-12) */
    unsigned int address;    /* returned: kernel virtual address */
    unsigned int size;       /* returned: mapping size */
};

#define SST_FBCTL_DEVICE  "/devices/pseudo/sst_fbctl@0:sst_fbctl"

#endif /* SST_FBCTL_H */
