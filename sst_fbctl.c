/*
 * sst_fbctl.c — Sunstorm TCX privileged register-access helper.
 * The legacy root-only raw-address ioctl ABI is retained for existing tools.
 *
 * Creates /dev/sst_fbctl — a character device that accepts ioctls
 * to read or write a 32-bit value at any kernel virtual address.
 * Used by thc_helper to access TCX THC timing registers that
 * /dev/kmem and /dev/mem cannot reach (device register space).
 *
 * THIS IS A DANGEROUS MODULE — it allows arbitrary kernel memory
 * access.  Install as root-only (chmod 600 /dev/sst_fbctl).
 *
 * Install:
 *   cp sst_fbctl /kernel/drv/sst_fbctl
 *   cp sst_fbctl.conf /kernel/drv/sst_fbctl.conf
 *   add_drv sst_fbctl
 *
 * Part of the Sunstorm Project
 */

#include <sys/types.h>
#include <sys/param.h>
#include <sys/conf.h>
#include <sys/file.h>
#include <sys/open.h>
#include <sys/stat.h>
#include <sys/modctl.h>
#include <sys/errno.h>
#include <sys/ddi.h>
#include <sys/sunddi.h>

#define SST_FBCTL_NAME    "sst_fbctl"

/* ioctl commands */
#define SST_FBCTL_IOC     ('K' << 8)
#define SST_FBCTL_READ32  (SST_FBCTL_IOC | 1)
#define SST_FBCTL_WRITE32 (SST_FBCTL_IOC | 2)
#define SST_FBCTL_MAP_REGISTERS (SST_FBCTL_IOC | 3)
#define SST_FBCTL_READ8   (SST_FBCTL_IOC | 4)
#define SST_FBCTL_WRITE8  (SST_FBCTL_IOC | 5)
#define SST_FBCTL_DRIVER_MAPPING (SST_FBCTL_IOC | 6)  /* get TCX driver's own KVA */

/* ioctl argument structures */
struct sst_fbctl_req {
    unsigned int address;    /* kernel virtual address */
    unsigned int value;      /* value read or to write */
};

struct sst_fbctl_map_req {
    unsigned int reg_set;    /* register set number */
    unsigned int address;    /* returned: kernel virtual address */
    unsigned int size;       /* returned: mapping size */
};

/* Cached TCX register mappings (up to 4 extra sets) */
#define MAX_TCX_MAPS 4
static struct {
    int reg_set;
    caddr_t kva;
    int size;
} tcx_maps[MAX_TCX_MAPS];
static int tcx_map_count = 0;

static dev_info_t *sst_fbctl_dip;

static int sst_fbctl_attach(dev_info_t *, ddi_attach_cmd_t);
static int sst_fbctl_detach(dev_info_t *, ddi_detach_cmd_t);
static int sst_fbctl_open(dev_t *, int, int, cred_t *);
static int sst_fbctl_close(dev_t, int, int, cred_t *);
static int sst_fbctl_ioctl(dev_t, int, intptr_t, int, cred_t *, int *);
static int sst_fbctl_getinfo(dev_info_t *, ddi_info_cmd_t, void *, void **);

static struct cb_ops sst_fbctl_cb_ops = {
    sst_fbctl_open,
    sst_fbctl_close,
    nodev,              /* strategy */
    nodev,              /* print */
    nodev,              /* dump */
    nodev,              /* read */
    nodev,              /* write */
    sst_fbctl_ioctl,       /* ioctl */
    nodev,              /* devmap */
    nodev,              /* mmap */
    nodev,              /* segmap */
    nochpoll,
    ddi_prop_op,
    NULL,               /* streamtab */
    D_NEW | D_MP,
};

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wincompatible-pointer-types"

static struct dev_ops sst_fbctl_ops = {
    DEVO_REV,
    0,
    sst_fbctl_getinfo,
    nulldev,            /* identify */
    nulldev,            /* probe */
    sst_fbctl_attach,
    sst_fbctl_detach,
    nodev,              /* reset */
    &sst_fbctl_cb_ops,
    NULL,               /* bus_ops */
    NULL,               /* power */
};

#pragma GCC diagnostic pop

static struct modldrv modldrv = {
    &mod_driverops,
    "Sunstorm FB control/TCX 1.1",
    &sst_fbctl_ops,
};

static struct modlinkage modlinkage = {
    MODREV_1,
    { &modldrv, NULL }
};

int
_init(void)
{
    return (mod_install(&modlinkage));
}

int
_fini(void)
{
    return (mod_remove(&modlinkage));
}

int
_info(struct modinfo *modinfop)
{
    return (mod_info(&modlinkage, modinfop));
}

static int
sst_fbctl_attach(dev_info_t *dip, ddi_attach_cmd_t cmd)
{
    if (cmd != DDI_ATTACH)
        return (DDI_FAILURE);

    sst_fbctl_dip = dip;

    if (ddi_create_minor_node(dip, SST_FBCTL_NAME, S_IFCHR, 0,
                               DDI_PSEUDO, 0) != DDI_SUCCESS) {
        return (DDI_FAILURE);
    }

    ddi_report_dev(dip);
    return (DDI_SUCCESS);
}

static int
sst_fbctl_detach(dev_info_t *dip, ddi_detach_cmd_t cmd)
{
    if (cmd != DDI_DETACH)
        return (DDI_FAILURE);

    ddi_remove_minor_node(dip, NULL);
    sst_fbctl_dip = NULL;
    return (DDI_SUCCESS);
}

static int
sst_fbctl_open(dev_t *devp, int flag, int otyp, cred_t *credp)
{
    /* Only allow root */
    if (drv_priv(credp) != 0)
        return (EPERM);
    return (0);
}

static int
sst_fbctl_close(dev_t dev, int flag, int otyp, cred_t *credp)
{
    return (0);
}

static int
sst_fbctl_ioctl(dev_t dev, int cmd, intptr_t arg, int mode,
              cred_t *credp, int *rvalp)
{
    struct sst_fbctl_req req;
    volatile unsigned int *kva_ptr;
    volatile unsigned char *kva_byte_ptr;

    /* Only allow root */
    if (drv_priv(credp) != 0)
        return (EPERM);

    switch (cmd) {
    case SST_FBCTL_READ32:
        if (ddi_copyin((void *)arg, &req, sizeof(req), mode) != 0)
            return (EFAULT);
        if (req.address < 0xf0000000u) {
            cmn_err(CE_WARN, "%s: rejected address 0x%x (not kernel space)",
                    SST_FBCTL_NAME, req.address);
            return (EINVAL);
        }
        kva_ptr = (volatile unsigned int *)(uintptr_t)req.address;
        req.value = *kva_ptr;
        if (ddi_copyout(&req, (void *)arg, sizeof(req), mode) != 0)
            return (EFAULT);
        break;

    case SST_FBCTL_WRITE32:
        if (ddi_copyin((void *)arg, &req, sizeof(req), mode) != 0)
            return (EFAULT);
        if (req.address < 0xf0000000u) {
            cmn_err(CE_WARN, "%s: rejected address 0x%x (not kernel space)",
                    SST_FBCTL_NAME, req.address);
            return (EINVAL);
        }
        kva_ptr = (volatile unsigned int *)(uintptr_t)req.address;
        *kva_ptr = req.value;
        break;

    case SST_FBCTL_READ8:
        if (ddi_copyin((void *)arg, &req, sizeof(req), mode) != 0)
            return (EFAULT);
        if (req.address < 0xf0000000u) {
            cmn_err(CE_WARN, "%s: rejected address 0x%x (not kernel space)",
                    SST_FBCTL_NAME, req.address);
            return (EINVAL);
        }
        kva_byte_ptr = (volatile unsigned char *)(uintptr_t)req.address;
        req.value = *kva_byte_ptr;
        if (ddi_copyout(&req, (void *)arg, sizeof(req), mode) != 0)
            return (EFAULT);
        break;

    case SST_FBCTL_WRITE8:
        if (ddi_copyin((void *)arg, &req, sizeof(req), mode) != 0)
            return (EFAULT);
        if (req.address < 0xf0000000u) {
            cmn_err(CE_WARN, "%s: rejected address 0x%x (not kernel space)",
                    SST_FBCTL_NAME, req.address);
            return (EINVAL);
        }
        kva_byte_ptr = (volatile unsigned char *)(uintptr_t)req.address;
        *kva_byte_ptr = (unsigned char)(req.value & 0xFF);
        break;

    case SST_FBCTL_MAP_REGISTERS: {
        /* Map a TCX register set by finding the TCX dev_info and calling
         * ddi_map_regs.  Caches the mapping for subsequent read/write. */
        struct sst_fbctl_map_req mapreq;
        dev_info_t *tcx_dip;
        int map_index;
        caddr_t mapped_addr;
        int reg_size;

        if (ddi_copyin((void *)arg, &mapreq, sizeof(mapreq), mode) != 0)
            return (EFAULT);

        if (mapreq.reg_set > 12)
            return (EINVAL);

        /* Check if already mapped */
        for (map_index = 0; map_index < tcx_map_count; map_index++) {
            if (tcx_maps[map_index].reg_set == (int)mapreq.reg_set) {
                mapreq.address = (unsigned int)(uintptr_t)tcx_maps[map_index].kva;
                mapreq.size = tcx_maps[map_index].size;
                if (ddi_copyout(&mapreq, (void *)arg, sizeof(mapreq), mode) != 0)
                    return (EFAULT);
                return (0);
            }
        }

        if (tcx_map_count >= MAX_TCX_MAPS)
            return (ENOMEM);

        /* Find the TCX device */
        tcx_dip = ddi_find_devinfo("SUNW,tcx", -1, 0);
        if (tcx_dip == NULL) {
            cmn_err(CE_WARN, "%s: cannot find SUNW,tcx device", SST_FBCTL_NAME);
            return (ENXIO);
        }

        /* Map the requested register set */
        mapped_addr = NULL;
        if (ddi_map_regs(tcx_dip, mapreq.reg_set, &mapped_addr, 0, 0) != 0) {
            cmn_err(CE_WARN, "%s: ddi_map_regs(%d) failed", SST_FBCTL_NAME,
                    mapreq.reg_set);
            return (EIO);
        }

        /* Cache the mapping */
        tcx_maps[tcx_map_count].reg_set = mapreq.reg_set;
        tcx_maps[tcx_map_count].kva = mapped_addr;
        /* Size from the reg property — for now just return the mapped addr */
        tcx_maps[tcx_map_count].size = 0;  /* caller can probe */
        tcx_map_count++;

        mapreq.address = (unsigned int)(uintptr_t)mapped_addr;
        mapreq.size = 0;
        /* (silenced) — used to log "mapped TCX reg %d at KVA 0x%x" via
         * CE_NOTE here, but every successful map painted a NOTICE: line
         * on /dev/console which corrupts the framebuffer for raw-FB tests.
         * Reinstate behind a debug flag if needed. */

        if (ddi_copyout(&mapreq, (void *)arg, sizeof(mapreq), mode) != 0)
            return (EFAULT);
        break;
    }

    case SST_FBCTL_DRIVER_MAPPING: {
        /*
         * Get the TCX driver's OWN KVA for a register set.
         * The driver stores KVAs at softstate + (reg_index * 16) + 0x10.
         * We use ddi_get_driver_private() to get the softstate pointer,
         * then read the KVA from the correct offset.
         *
         * This avoids creating a second ddi_map_regs mapping (which
         * appears to be read-only on SBus).
         */
        struct sst_fbctl_map_req mapreq;
        dev_info_t *tcx_dip;
        caddr_t softstate;
        caddr_t driver_kva;

        if (ddi_copyin((void *)arg, &mapreq, sizeof(mapreq), mode) != 0)
            return (EFAULT);

        if (mapreq.reg_set > 12)
            return (EINVAL);

        /* Find the TCX device */
        tcx_dip = ddi_find_devinfo("SUNW,tcx", -1, 0);
        if (tcx_dip == NULL) {
            cmn_err(CE_WARN, "%s: cannot find SUNW,tcx", SST_FBCTL_NAME);
            return (ENXIO);
        }

        /* Get the driver's private softstate */
        softstate = ddi_get_driver_private(tcx_dip);
        if (softstate == NULL) {
            cmn_err(CE_WARN, "%s: TCX softstate is NULL", SST_FBCTL_NAME);
            return (ENXIO);
        }

        /* Read the KVA from softstate + (reg_set * 16) + 0x10 */
        driver_kva = *(caddr_t *)(softstate + (mapreq.reg_set * 16) + 0x10);

        /* (silenced) — used to CE_NOTE softstate / driver_kva here, but
         * each call to SST_FBCTL_DRIVER_MAPPING painted a NOTICE: line on
         * /dev/console which corrupts the framebuffer for raw-FB tests. */

        mapreq.address = (unsigned int)(uintptr_t)driver_kva;
        mapreq.size = 0;

        if (ddi_copyout(&mapreq, (void *)arg, sizeof(mapreq), mode) != 0)
            return (EFAULT);
        break;
    }

    default:
        return (ENOTTY);
    }

    *rvalp = 0;
    return (0);
}

static int
sst_fbctl_getinfo(dev_info_t *dip, ddi_info_cmd_t infocmd,
                void *arg, void **result)
{
    switch (infocmd) {
    case DDI_INFO_DEVT2DEVINFO:
        *result = (void *)sst_fbctl_dip;
        return (DDI_SUCCESS);
    case DDI_INFO_DEVT2INSTANCE:
        *result = (void *)0;
        return (DDI_SUCCESS);
    }
    return (DDI_FAILURE);
}
