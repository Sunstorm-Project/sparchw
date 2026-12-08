#define ioctl fake_ioctl
#define TCX_CLOCK_TRIAL_TEST
#include "clock_trial.c"
#include <assert.h>
#include <stdarg.h>
static unsigned int words[9],writes,fail_write,slot;
int fake_ioctl(int fd,unsigned long command,...) {
 va_list ap;struct req *r;unsigned int off,i;
 (void)fd;va_start(ap,command);r=va_arg(ap,struct req *);va_end(ap);
 if(r->address==clockbase) {
  assert(command==WRITE32);writes++;
  if(writes==fail_write)return -1;
  slot=r->value>>24;return 0;
 }
 off=r->address-(command==READ32?0xf1000000U:0xf2000000U);
 if(command==READ32&&off==0x818){r->value=0x03000090;return 0;}
 for(i=0;i<9;i++)if(offs[i]==off)break;assert(i<9);
 if(command==READ32){r->value=words[i];return 0;}
 assert(command==WRITE32);writes++;
 if(writes==fail_write)return -1;
 words[i]=r->value;return 0;
}
int main(void) {
 struct state s;unsigned int f,n;
 memset(&s,0,sizeof(s));s.fd=-1;s.readbase=0xf1000000U;s.writebase=0xf2000000U;clockbase=0xf3000000U;
 assert((mode800[4]-mode800[2])*4==800&&mode800[8]-mode800[7]==600);
 assert((mode800[4]+1)*4==1056&&mode800[8]+1==628);
 for(f=0;f<=10;f++) {
  memcpy(words,mode800,sizeof(words));slot=2;writes=0;fail_write=f;
  if(f)assert(restore_clock_trial(&s)!=0);else assert(restore_clock_trial(&s)==0);
  assert(writes==10); /* nine timing attempts AND clock attempt */
  fail_write=0;assert(restore_clock_trial(&s)==0);
  assert(!memcmp(words,expected,sizeof(words))&&slot==10);
 }
 n=writes;assert(select_slot(&s,0)!=0);assert(select_slot(&s,15)!=0);assert(writes==n);
 /* Keep sampling helper linked in this standalone host harness. */
 if(s.fd==0)assert(measure(&s,936,15150,"unreachable")!=0);
 puts("PASS: 800x600 dimensions/totals, all10 restore failure positions, slot whitelist. No hardware accessed.");return 0;
}
