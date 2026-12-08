/* Include-only ROM1024 helper; no standalone apply entry point. */
/* PROPOSED ONLY: new reg12 mapping and first physical FS selection.
 * Requires explicit coordinated approval. No serial PLL programming.
 * Restore FS10 is inferred from original timing/measured frequency + ROM;
 * it is NOT direct readback of original FS or loaded PLL contents.
 */
#define main unused_native_main
#include "native_trial.c"
#undef main
#define MAP_TCX (('K'<<8)|3)
static unsigned int clockbase;
static const unsigned int mode1024[9]={0x3,0x23,0x4b,0x12f,0x14b,0x1,0x7,0x24,0x324};
static int select_slot(struct state *s,unsigned int slot) {
 struct req r;struct timeval t;
 if(slot!=4 && slot!=10)return -1;
 r.address=clockbase;r.value=slot<<24;
 if(ioctl(s->fd,WRITE32,&r))return -1;
 t.tv_sec=0;t.tv_usec=50000;return select(0,0,0,0,&t)<0?-1:0;
}
static int restore_clock_trial(struct state *s) {
 unsigned int i,v;int failed=0;
 if(restore(s))failed=1;
 if(select_slot(s,10))failed=1;
 for(i=0;i<9;i++)if(readword(s,offs[i],&v)||v!=expected[i])failed=1;
 if(readword(s,0x818,&v)||(v&0x0f000400U)!=0x03000000U)failed=1;
 return failed?-1:0;
}
static int measure(struct state *s,unsigned int maxline,double expected_us,const char *label) {
 double start=usec(),now,first=0,lasttime=0,mean;unsigned int line=0,last=0,reads=0,wraps=0;
 while(reads<48000 && wraps<12 && usec()-start<1200000.0) {
  now=usec();if(readword(s,0x9c,&line)||line>maxline){printf("%s invalid_counter=%u max=%u\n",label,line,maxline);return -1;}
  if(reads && line<last) {
   if(last<maxline-64 || line>=64){printf("%s counter_gap last=%u line=%u; restart capture\n",label,last,line);wraps=0;last=line;reads++;continue;}
   if(!wraps)first=now;
   lasttime=now;wraps++;
  }
  last=line;reads++;
 }
 if(wraps<8){printf("%s insufficient_wraps=%u reads=%u\n",label,wraps,reads);return -1;}
 mean=(lasttime-first)/(wraps-1);
 printf("%s intervals=%u period_us=%.3f expected_us=%.3f\n",label,wraps-1,mean,expected_us);
 return mean<expected_us*0.97||mean>expected_us*1.03?-1:0;
}
