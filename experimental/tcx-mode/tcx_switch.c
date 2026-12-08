#include "tcx_switch.h"
#define READ_BASE 0x70004000UL
#define WRITE_BASE 0x70000000UL
#define CLOCK_PORT 0x7000a000UL
#define VIDEO 0x400U
#define SYNC 0x80U
const unsigned int tcx_timing_offsets[9]={0xa0,0xa4,0xa8,0xac,0xb0,0xc0,0xc4,0xc8,0xcc};
static const unsigned int write_order[9]={5,6,7,8,0,1,2,4,3};
static int io_valid(const struct tcx_io *io) {
 return io && io->read32 && io->write32 && io->wait_ms;
}
int tcx_capture(struct tcx_io *io,unsigned int fs,int verified,struct tcx_saved *s) {
 unsigned int i;
 if(!io_valid(io)||!s)return -1;
 s->valid=0;
 if(!verified||fs>15U)return -1;
 for(i=0;i<9;i++)if(io->read32(io->opaque,READ_BASE+tcx_timing_offsets[i],&s->timing[i]))return -1;
 if(io->read32(io->opaque,READ_BASE+0x818UL,&s->misc))return -1;
 s->fs=fs;s->valid=1;return 0;
}
int tcx_restore(struct tcx_io *io,const struct tcx_saved *s) {
 unsigned int i,k;int failed=0;
 if(!io_valid(io)||!s||!s->valid)return -1;
 /* Best effort: continue restoration if one write fails. */
 if(io->write32(io->opaque,WRITE_BASE+0x98UL,s->misc&~VIDEO))failed=1;
 for(i=0;i<9;i++) {
  k=write_order[i];
  if(io->write32(io->opaque,WRITE_BASE+tcx_timing_offsets[k],s->timing[k]))failed=1;
 }
 if(io->write32(io->opaque,CLOCK_PORT,s->fs<<24))failed=1;
 if(io->wait_ms(io->opaque,50))failed=1;
 if(io->write32(io->opaque,WRITE_BASE+0x98UL,s->misc))failed=1;
 return failed?-1:0;
}
int tcx_apply(struct tcx_io *io,const struct tcx_saved *s,const struct tcx_target *t) {
 unsigned int i,k;
 if(!io_valid(io)||!s||!s->valid||!t||t->fs>15U)return -1;
 /* Timing field widths come from ROM diagnostics: H=9 bits, V=11 bits. */
 for(i=0;i<9;i++)if(t->timing[i]>(i<5?0x1ffU:0x7ffU))return -1;
 if(io->write32(io->opaque,WRITE_BASE+0x98UL,s->misc&~VIDEO))goto fail;
 for(i=0;i<9;i++) {
  k=write_order[i];
  if(io->write32(io->opaque,WRITE_BASE+tcx_timing_offsets[k],t->timing[k]))goto fail;
 }
 if(io->write32(io->opaque,CLOCK_PORT,t->fs<<24))goto fail;
 if(io->wait_ms(io->opaque,50))goto fail;
 if(io->write32(io->opaque,WRITE_BASE+0x98UL,s->misc|SYNC))goto fail;
 return 0;
fail:
 return tcx_restore(io,s)?-2:-1;
}
