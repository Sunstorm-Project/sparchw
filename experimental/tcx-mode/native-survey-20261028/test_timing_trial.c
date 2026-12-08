/* Exercise actual write policy and restoration through a fake ioctl transport. */
#define ioctl fake_ioctl
#define main unused_trial_main
#include "timing_trial.c"
#undef main
#include <assert.h>
#include <stdarg.h>
static unsigned int mock_vds,mock_vde,calls,writes,fail_write;
int fake_ioctl(int fd,unsigned long command,...) {
 va_list ap;struct req *r;unsigned int off;
 (void)fd;va_start(ap,command);r=va_arg(ap,struct req *);va_end(ap);calls++;
 if(command==READ32){off=r->address-0xf1000000U;r->value=off==0xc8?mock_vds:mock_vde;return 0;}
 assert(command==WRITE32);off=r->address-0xf2000000U;assert(off==0xc8||off==0xcc);
 writes++;if(writes==fail_write){errno=EIO;return -1;}
 if(off==0xc8)mock_vds=r->value;else mock_vde=r->value;return 0;
}
int main(void) {
 struct state s;unsigned int f,n;
 s.fd=-1;s.readbase=0xf1000000U;s.writebase=0xf2000000U;s.vds=0x24;s.vde=0x3a8;
 for(f=0;f<=2;f++){
  calls=writes=0;fail_write=f;mock_vds=s.vds;mock_vde=s.vde;
  if(!f){assert(shiftblank(&s)==0);assert(mock_vds==0x34&&mock_vde==0x3b8);assert(mock_vde-mock_vds==900);}
  else assert(shiftblank(&s)!=0);
  fail_write=0;assert(restore(&s)==0);assert(mock_vds==s.vds&&mock_vde==s.vde);
 }
 for(f=1;f<=2;f++){
  calls=writes=0;fail_write=f;mock_vds=0x34;mock_vde=0x3b8;
  assert(restore(&s)!=0);assert(writes==2); /* restoration continues after failure */
 }
 n=calls;assert(writeword(&s,0x9c,0)!=0);assert(writeword(&s,0x40,0)!=0);assert(writeword(&s,0x98,0)!=0);assert(calls==n);
 puts("PASS: real transaction/restore functions; both forward-write failures; both restoration failures; forbidden offsets rejected. No hardware accessed.");return 0;
}
