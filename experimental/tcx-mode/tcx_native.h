#ifndef TCX_NATIVE_H
#define TCX_NATIVE_H
/* Offline native-active-area plan. No hardware access or validation claim.
 * Keeps pixel clock, sync positions and scan totals unchanged. Large blanking
 * intervals remain; this does not generate standard VGA/VESA monitor timings.
 */
struct tcx_native_plan {
 unsigned int timing[9];
 unsigned int width,height,stride;
};
int tcx_native_plan(const unsigned int original[9],unsigned int width,
                    unsigned int height,struct tcx_native_plan *out);
#endif
