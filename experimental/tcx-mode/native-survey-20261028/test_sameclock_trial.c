/* Inject failures into every timing write and check full restoration. */
#define ioctl fake_ioctl
#define main unused_trial_main
#include "sameclock_trial.c"
#undef main
#include <assert.h>
#include <stdarg.h>
static unsigned int words[9],writes,fail_write,calls;
int fake_ioctl(int fd,unsigned long command,...) {
 va_list ap;struct req *r;unsigned int off,i;
 (void)fd;va_start(ap,command);r=va_arg(ap,struct req *);va_end(ap);calls++;
 off=r->address-(command==READ32?0xf1000000U:0xf2000000U);
 for(i=0;i<9;i++)if(offs[i]==off)break;
 assert(i<9);
 if(command==READ32){r->value=words[i];return 0;}
 assert(command==WRITE32);writes++;
 if(writes==fail_write){errno=EIO;return -1;}
 words[i]=r->value;return 0;
}
int main(void) {
 struct state s;unsigned int f,i,n;
 memset(&s,0,sizeof(s));s.fd=-1;s.readbase=0xf1000000U;s.writebase=0xf2000000U;
 for(f=0;f<=9;f++) {
  writes=calls=0;fail_write=f;memcpy(words,expected,sizeof(words));
  if(!f){assert(shiftblank(&s)==0);assert(!memcmp(words,target,sizeof(words)));}
  else assert(shiftblank(&s)!=0);
  fail_write=0;assert(restore(&s)==0);assert(!memcmp(words,expected,sizeof(words)));
 }
 for(f=1;f<=9;f++) {
  writes=calls=0;fail_write=f;memcpy(words,target,sizeof(words));
  assert(restore(&s)!=0);assert(writes==9);
  fail_write=0;assert(restore(&s)==0);
 }
 n=calls;for(i=0;i<3;i++)assert(writeword(&s,i==0?0x9c:i==1?0x98:0x40,0)!=0);
 assert(calls==n);
 puts("PASS: nine-word apply/restore, all 18 write-failure positions, forbidden offsets. No hardware accessed.");return 0;
}
