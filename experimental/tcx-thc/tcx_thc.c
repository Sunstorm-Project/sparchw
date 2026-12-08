/*
 * tcx_thc.c — Solaris DDI/DKI character device driver to expose TCX
 *              THC timing registers to userland.
 *
 * The stock Solaris tcx driver does NOT export the THC registers
 * through its mmap handler.  This companion driver attaches to the
 * same hardware via the "SUNW,tcx" nexus, maps register set 4 (THC),
 * and provides /dev/tcx_thc0 which userland can mmap to read/write
 * the timing registers directly.
 *
 * This enables runtime video mode switching from userland without
 * rebooting or modifying the stock tcx driver.
 *
 * Usage from userland:
 *   int fd = open("/dev/tcx_thc0", O_RDWR);
 *   volatile uint32_t *thc = mmap(0, 4096, PROT_READ|PROT_WRITE,
 *                                  MAP_SHARED, fd, 0);
 *   // THC registers at thc[0x800/4], thc[0x808/4], etc.
 *   // (same offsets as documented in sys/cg6thc.h)
 *
 * Part of the Sunstorm Project — https://github.com/Sunstorm-Project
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

#define TCX_THC_NAME      "tcx_thc"

/* The THC is register set index 4 in the TCX device tree.
 * This matches what the stock tcx driver uses internally. */
#define TCX_THC_REG_INDEX  4
#define TCX_THC_REG_SIZE   0x1000    /* 4KB covers all THC registers */

typedef struct tcx_thc_state {
    dev_info_t          *dip;
    caddr_t              thc_regs;       /* kernel virtual address of THC */
    ddi_acc_handle_t     thc_handle;
    int                  instance;
    int                  is_open;
    unsigned int         thc_phys_pfn;   /* physical page frame for mmap */
} tcx_thc_state_t;

static void *tcx_thc_softstate;

/* Forward declarations */
static int    tcx_thc_attach(dev_info_t *, ddi_attach_cmd_t);
static int    tcx_thc_detach(dev_info_t *, ddi_detach_cmd_t);
static int    tcx_thc_open(dev_t *, int, int, cred_t *);
static int    tcx_thc_close(dev_t, int, int, cred_t *);
static int    tcx_thc_mmap(dev_t, off_t, int);
static int    tcx_thc_getinfo(dev_info_t *, ddi_info_cmd_t, void *, void **);

static struct cb_ops tcx_thc_cb_ops = {
    tcx_thc_open,       /* open */
    tcx_thc_close,      /* close */
    nodev,              /* strategy */
    nodev,              /* print */
    nodev,              /* dump */
    nodev,              /* read */
    nodev,              /* write */
    nodev,              /* ioctl */
    nodev,              /* devmap */
    tcx_thc_mmap,       /* mmap */
    nodev,              /* segmap */
    nochpoll,           /* chpoll */
    ddi_prop_op,        /* prop_op */
    NULL,               /* streamtab */
    D_NEW | D_MP,       /* flags */
};

/* Suppress GCC 15 strict function-pointer-type warnings for DDI stubs */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wincompatible-pointer-types"

static struct dev_ops tcx_thc_ops = {
    DEVO_REV,           /* rev */
    0,                  /* refcnt */
    tcx_thc_getinfo,    /* getinfo */
    nulldev,            /* identify (obsolete) */
    nulldev,            /* probe */
    tcx_thc_attach,     /* attach */
    tcx_thc_detach,     /* detach */
    nodev,              /* reset */
    &tcx_thc_cb_ops,    /* cb_ops */
    NULL,               /* bus_ops */
    NULL,               /* power */
};

#pragma GCC diagnostic pop

static struct modldrv modldrv = {
    &mod_driverops,
    "TCX THC timing register access v1.0",
    &tcx_thc_ops,
};

static struct modlinkage modlinkage = {
    MODREV_1,
    { &modldrv, NULL }
};

/* ================================================================
 * Module load/unload
 * ================================================================ */

int
_init(void)
{
    int error_code;

    error_code = ddi_soft_state_init(&tcx_thc_softstate,
                                      sizeof(tcx_thc_state_t), 1);
    if (error_code != 0)
        return (error_code);

    error_code = mod_install(&modlinkage);
    if (error_code != 0)
        ddi_soft_state_fini(&tcx_thc_softstate);

    return (error_code);
}

int
_fini(void)
{
    int error_code;

    error_code = mod_remove(&modlinkage);
    if (error_code == 0)
        ddi_soft_state_fini(&tcx_thc_softstate);

    return (error_code);
}

int
_info(struct modinfo *modinfop)
{
    return (mod_info(&modlinkage, modinfop));
}

/* ================================================================
 * Attach / detach
 * ================================================================ */

static int
tcx_thc_attach(dev_info_t *dip, ddi_attach_cmd_t cmd)
{
    tcx_thc_state_t *state;
    int instance;
    int return_code;

    if (cmd != DDI_ATTACH)
        return (DDI_FAILURE);

    instance = ddi_get_instance(dip);

    return_code = ddi_soft_state_zalloc(tcx_thc_softstate, instance);
    if (return_code != DDI_SUCCESS)
        return (DDI_FAILURE);

    state = ddi_get_soft_state(tcx_thc_softstate, instance);
    if (state == NULL)
        return (DDI_FAILURE);

    state->dip = dip;
    state->instance = instance;
    state->is_open = 0;

    /* Map register set 4 = THC registers */
    return_code = ddi_map_regs(dip, TCX_THC_REG_INDEX,
                                &state->thc_regs, 0, TCX_THC_REG_SIZE);
    if (return_code != DDI_SUCCESS) {
        cmn_err(CE_WARN, "%s%d: ddi_map_regs(reg %d) failed",
                TCX_THC_NAME, instance, TCX_THC_REG_INDEX);
        goto fail;
    }

    /* Get the physical page frame number for mmap */
    state->thc_phys_pfn = hat_getkpfnum(state->thc_regs);

    /* Create the device node: /dev/tcx_thc0 */
    return_code = ddi_create_minor_node(dip, TCX_THC_NAME,
                                         S_IFCHR, instance, DDI_PSEUDO, 0);
    if (return_code != DDI_SUCCESS) {
        cmn_err(CE_WARN, "%s%d: ddi_create_minor_node failed",
                TCX_THC_NAME, instance);
        goto fail_unmap;
    }

    ddi_report_dev(dip);


    return (DDI_SUCCESS);

fail_unmap:
    ddi_unmap_regs(dip, TCX_THC_REG_INDEX, &state->thc_regs, 0, TCX_THC_REG_SIZE);
fail:
    ddi_soft_state_free(tcx_thc_softstate, instance);
    return (DDI_FAILURE);
}

static int
tcx_thc_detach(dev_info_t *dip, ddi_detach_cmd_t cmd)
{
    tcx_thc_state_t *state;
    int instance;

    if (cmd != DDI_DETACH)
        return (DDI_FAILURE);

    instance = ddi_get_instance(dip);
    state = ddi_get_soft_state(tcx_thc_softstate, instance);
    if (state == NULL)
        return (DDI_FAILURE);

    if (state->is_open)
        return (DDI_FAILURE);  /* don't detach while open */

    ddi_remove_minor_node(dip, NULL);
    ddi_unmap_regs(dip, TCX_THC_REG_INDEX,
                    &state->thc_regs, 0, TCX_THC_REG_SIZE);
    ddi_soft_state_free(tcx_thc_softstate, instance);

    return (DDI_SUCCESS);
}

/* ================================================================
 * Open / close
 * ================================================================ */

static int
tcx_thc_open(dev_t *devp, int flag, int otyp, cred_t *credp)
{
    tcx_thc_state_t *state;
    int instance = getminor(*devp);

    state = ddi_get_soft_state(tcx_thc_softstate, instance);
    if (state == NULL)
        return (ENXIO);

    state->is_open = 1;
    return (0);
}

static int
tcx_thc_close(dev_t dev, int flag, int otyp, cred_t *credp)
{
    tcx_thc_state_t *state;
    int instance = getminor(dev);

    state = ddi_get_soft_state(tcx_thc_softstate, instance);
    if (state == NULL)
        return (ENXIO);

    state->is_open = 0;
    return (0);
}

/* ================================================================
 * mmap — export THC registers to userland
 * ================================================================ */

static int
tcx_thc_mmap(dev_t dev, off_t offset, int prot)
{
    tcx_thc_state_t *state;
    int instance = getminor(dev);

    state = ddi_get_soft_state(tcx_thc_softstate, instance);
    if (state == NULL)
        return (-1);

    /* Only allow mapping the first page (THC registers are within 4KB) */
    if (offset < 0 || offset >= TCX_THC_REG_SIZE)
        return (-1);

    /* Return the physical page frame number + page offset */
    return (state->thc_phys_pfn + btop(offset));
}

/* ================================================================
 * getinfo
 * ================================================================ */

static int
tcx_thc_getinfo(dev_info_t *dip, ddi_info_cmd_t infocmd,
                 void *arg, void **result)
{
    tcx_thc_state_t *state;
    int instance = getminor((dev_t)arg);
    int error_code = DDI_FAILURE;

    switch (infocmd) {
    case DDI_INFO_DEVT2DEVINFO:
        state = ddi_get_soft_state(tcx_thc_softstate, instance);
        if (state != NULL) {
            *result = (void *)state->dip;
            error_code = DDI_SUCCESS;
        }
        break;
    case DDI_INFO_DEVT2INSTANCE:
        *result = (void *)(uintptr_t)instance;
        error_code = DDI_SUCCESS;
        break;
    }

    return (error_code);
}
