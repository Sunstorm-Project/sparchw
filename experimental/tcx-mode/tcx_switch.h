#ifndef TCX_SWITCH_H
#define TCX_SWITCH_H
/* Solaris 7 compatible driver core. No kernel ABI assumptions. */
struct tcx_io {
 void *opaque;
 int (*read32)(void *, unsigned long, unsigned int *);
 int (*write32)(void *, unsigned long, unsigned int);
 int (*wait_ms)(void *, unsigned int);
};
struct tcx_saved {
 unsigned int timing[9];
 unsigned int misc;
 unsigned int fs;
 int valid;
};
struct tcx_target {
 unsigned int timing[9];
 unsigned int fs;
};
/* Caller must establish actual original FS independently, quiesce graphics,
 * and arrange an external restoration watchdog for real hardware testing.
 * An inferred mode name alone is not PLL/FS readback.
 */
int tcx_capture(struct tcx_io *, unsigned int original_fs, int fs_verified, struct tcx_saved *);
int tcx_apply(struct tcx_io *, const struct tcx_saved *, const struct tcx_target *);
int tcx_restore(struct tcx_io *, const struct tcx_saved *);
extern const unsigned int tcx_timing_offsets[9];
#endif
