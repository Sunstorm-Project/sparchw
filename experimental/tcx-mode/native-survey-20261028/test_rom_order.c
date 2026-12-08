#define ioctl fake_ioctl
#define TCX_ROM_ORDER_TEST
#include "visible_rom_order_trial.c"
#include <assert.h>
#include <stdarg.h>
static unsigned int writes,fail_at;
int fake_ioctl(int fd,unsigned long command,...) {
 va_list ap;struct req *r;
 (void)fd;va_start(ap,command);r=va_arg(ap,struct req *);va_end(ap);
 assert(command==WRITE32);writes++;
 if(writes<=9) {
  assert(r->address==0xf2000000U+offs[order[writes-1]]);
  assert(r->value==mode1024[order[writes-1]]);
 } else {assert(writes==10);assert(r->address==clockbase);assert(r->value==4U<<24);}
 return writes==fail_at?-1:0;
}
int main(void) {
 struct state s;unsigned int f;
 memset(&s,0,sizeof(s));s.fd=-1;s.writebase=0xf2000000U;clockbase=0xf3000000U;
 for(f=0;f<=10;f++) {
  writes=0;fail_at=f;
  if(!f){assert(apply_rom_order(&s)==0);assert(writes==10);}
  else {assert(apply_rom_order(&s)<0);assert(writes==f);}
 }
 /* These functions are included for the real transaction, not invoked by
  * this transport harness. Keep their references for strict host builds. */
 (void)misc_write;(void)visible_restore;(void)measure;
 puts("PASS: exact nine timing writes before FS4; every failed write aborts transaction. No hardware accessed.");return 0;
}
