#ifndef TCX_ADDRESS_PATTERN_H
#define TCX_ADDRESS_PATTERN_H
#include <stddef.h>
/* Pure memory generator. No device, palette or timing access.
 * First128px: 16 cells of8px encoding source row; next128px inverse copy.
 * cell0=1,cell1=0,cells2..11=row bits9..0,cell12=parity,
 * cell13=inverse parity,cell14=1,cell15=0. Four-pixel border overlays tags.
 */
int tcx_address_pattern(unsigned char *dst,size_t capacity,unsigned int width,
                        unsigned int height,unsigned int stride);
int tcx_decode_row(const unsigned char *row,unsigned int *number);
#endif
