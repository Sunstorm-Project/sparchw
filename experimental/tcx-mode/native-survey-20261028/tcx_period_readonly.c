/* Existing sst_fbctl interface ONLY: no framebuffer open, mmap, module load,
 * map ioctl, raw writes, clock port, control plane, or graphics state change.
 * This assumes the loaded sst_fbctl module matches the audited ABI/source.
 * Review READONLY-PROCEDURE.md before running on physical hardware.
 */
#define _DEFAULT_SOURCE 1
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <sys/time.h>
#define READ32 (('K'<<8)|1)
#define DRIVER_KVA (('K'<<8)|6)
#define DEVICE "/devices/pseudo/sst_fbctl@0:sst_fbctl"
struct read_req {unsigned int address,value;};
struct kva_req {unsigned int reg_set,address,size;};
typedef char require_uint32[sizeof(unsigned int)==4?1:-1];
static const unsigned int offsets[]={0,0x40,0x80,0x9c,0xa0,0xa4,0xa8,0xac,0xb0,0xc0,0xc4,0xc8,0xcc,0x818};
struct transport {int (*call)(void *,int,void *);void *ctx;};
static int real_call(void *ctx,int cmd,void *arg) {return ioctl(*(int *)ctx,cmd,arg);}
static int get_base(struct transport *t,unsigned int *base) {
 struct kva_req q;q.reg_set=9;q.address=0;q.size=0;
 if(t->call(t->ctx,DRIVER_KVA,&q)<0)return -1;
 if(q.address<0xf0000000U || q.address>0xfffff000U || (q.address&0xfffU))return -1;
 *base=q.address;return 0;
}
static int read_offset(struct transport *t,unsigned int base,unsigned int off,unsigned int *out) {
 struct read_req r;size_t i;int allowed=0;
 for(i=0;i<sizeof(offsets)/sizeof(offsets[0]);i++)if(off==offsets[i])allowed=1;
 if(!allowed || base<0xf0000000U || base>0xfffff000U)return -1;
 r.address=base+off;r.value=0;
 if(t->call(t->ctx,READ32,&r)<0)return -1;
 *out=r.value;return 0;
}
struct fake {unsigned int calls;int invalid;};
static int fake_call(void *ctx,int cmd,void *arg) {
 struct fake *f=(struct fake *)ctx;f->calls++;
 if(cmd==DRIVER_KVA) {
  struct kva_req *q=(struct kva_req *)arg;
  if(q->reg_set!=9){f->invalid=1;return -1;}q->address=0xf5000000U;return 0;
 }
 if(cmd==READ32) {
  struct read_req *r=(struct read_req *)arg;size_t i;
  for(i=0;i<sizeof(offsets)/sizeof(offsets[0]);i++)if(r->address==0xf5000000U+offsets[i]){r->value=offsets[i]^0x12340000U;return 0;}
 }
 f->invalid=1;return -1;
}
static int selftest(void) {
 struct fake f;struct transport t;unsigned int base,v,n;size_t i;
 memset(&f,0,sizeof(f));t.call=fake_call;t.ctx=&f;
 if(get_base(&t,&base))return 1;
 for(i=0;i<sizeof(offsets)/sizeof(offsets[0]);i++)if(read_offset(&t,base,offsets[i],&v) || v!=(offsets[i]^0x12340000U))return 1;
 n=f.calls;
 if(read_offset(&t,base,0x7000e000U,&v)==0 || f.calls!=n)return 1;
 if(read_offset(&t,base,0x280000U,&v)==0 || f.calls!=n)return 1;
 if(read_offset(&t,base,0x900,&v)==0 || f.calls!=n)return 1;
 if(f.invalid)return 1;
 puts("PASS: existing reg9 KVA only; 14 whitelisted read offsets; clock, control-plane and cursor accesses refused before transport.");return 0;
}
static double now_us(void) {struct timeval tv;gettimeofday(&tv,0);return tv.tv_sec*1000000.0+tv.tv_usec;}
static int measure(struct transport *t,unsigned int base,const unsigned int *timing) {
 double before,after,previous=0,start=now_us();unsigned int line,last=0,wraps=0,reads=0,check;size_t i;
 puts("counter_period_units=microseconds; timestamps bracket each read; no clock port accessed");
 while(wraps<24 && reads<12000 && now_us()-start<2000000.0) {
  before=now_us();if(read_offset(t,base,0x9c,&line))return 1;after=now_us();
  if(line>timing[12]+1U){fputs("Unexpected counter range; reject timing estimate\n",stderr);return 1;}
  if(reads && line<last) {
   if(previous>0)printf("wrap=%u interval_us=%.0f read_start_us=%.0f read_end_us=%.0f line=%u previous_line=%u\n",wraps,before-previous,before-start,after-start,line,last);
   previous=before;wraps++;
  }
  last=line;reads++;
 }
 for(i=4;i<=12;i++){if(read_offset(t,base,offsets[i],&check)||check!=timing[i]){fputs("Timing changed; reject measurement\n",stderr);return 1;}}
 printf("measurement_reads=%u wraps=%u elapsed_us=%.0f stable_timings=true\n",reads,wraps,now_us()-start);
 return wraps==24?0:1;
}
int main(int argc,char **argv) {
 int fd,result=1,measure_mode=(argc==2 && strcmp(argv[1],"--measure-existing")==0);struct stat st;struct transport t;unsigned int base,v,first[14],after;size_t i;
 if(argc==2 && strcmp(argv[1],"--selftest")==0)return selftest();
 if(argc!=2 || (!measure_mode && strcmp(argv[1],"--read-existing")!=0)) {
  puts("No device opened. --selftest runs offline. --read-existing uses only an already-loaded, reviewed sst_fbctl module.");
  puts("Do not use the earlier /dev/fb survey: stock framebuffer open/close can change control state.");return argc==1?0:2;
 }
 if(stat(DEVICE,&st)<0){perror("Existing sst_fbctl node unavailable; stop without creating/loading anything");return 1;}
 if(!S_ISCHR(st.st_mode)){fputs("Unexpected node type; stop.\n",stderr);return 1;}
 fd=open(DEVICE,O_RDONLY);if(fd<0){perror("open existing sst_fbctl");return 1;}
 t.call=real_call;t.ctx=&fd;
 if(get_base(&t,&base)){fputs("Cannot obtain a valid existing reg9 KVA; stop without mapping a replacement.\n",stderr);goto done;}
 for(i=0;i<sizeof(offsets)/sizeof(offsets[0]);i++) {
  if(read_offset(&t,base,offsets[i],&first[i])){fputs("Read failed; stop without fallback probes.\n",stderr);goto done;}
  printf("reg9+0x%03x=0x%08x\n",offsets[i],first[i]);
 }
 if(measure_mode){result=measure(&t,base,first);goto done;}
 /* No timing/frequency estimate is inferred from slow per-ioctl samples. */
 for(i=0;i<16;i++) {
  if(read_offset(&t,base,0x9c,&v)){fputs("Counter read failed.\n",stderr);goto done;}
  printf("linecount_sample[%lu]=0x%08x\n",(unsigned long)i,v);
 }
 for(i=4;i<=12;i++) {
  if(read_offset(&t,base,offsets[i],&after)){fputs("Timing recheck failed.\n",stderr);goto done;}
  if(after!=first[i])printf("timing_changed_during_snapshot=0x%03x\n",offsets[i]);
 }
 puts("Snapshot complete. Active FS/PLL contents and runtime switching are not established by this read-only result.");result=0;
done:
 close(fd);return result;
}
