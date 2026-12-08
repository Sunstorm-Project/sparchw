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
static const unsigned int mode640[9]={3,19,49,197,209,0,3,19,499};
#include "pll315_packets.h"
static int wait_clock_ms(unsigned int ms){struct timeval t;t.tv_sec=ms/1000;t.tv_usec=(ms%1000)*1000;return select(0,0,0,0,&t)<0?-1:0;}
static int clock_nibble(struct state *s,unsigned int n){struct req r;r.address=clockbase;r.value=n<<24;return ioctl(s->fd,WRITE32,&r);}
static int clock_packet(struct state *s,const unsigned char *v){unsigned int i;
 if(wait_clock_ms(60))return -1;
 for(i=0;i<43;i++)if(clock_nibble(s,v[i])||wait_clock_ms(1))return -1;
 return wait_clock_ms(60);
}
static int select_slot(struct state *s,unsigned int slot){
 if(slot==1){if(clock_packet(s,pll315))return -1;}
 else if(slot==10){
  if(clock_nibble(s,10)||wait_clock_ms(60)||clock_packet(s,pll1_original))return -1;
 }else return -1;
 return clock_nibble(s,slot)||wait_clock_ms(60)?-1:0;
}
static int restore_clock_trial(struct state *s) {
 unsigned int i,v;int failed=0;
 if(restore(s))failed=1;
 if(select_slot(s,10))failed=1;
 for(i=0;i<9;i++)if(readword(s,offs[i],&v)||v!=expected[i])failed=1;
 if(readword(s,0x818,&v)||(v&0x0f000400U)!=0x03000000U)failed=1;
 return failed?-1:0;
}
static double baseline_usec(void){return (double)gethrtime()/1000.0;}
static int measure(struct state *s,unsigned int maxline,double expected_us,const char *label) {
 double start=baseline_usec(),now,first=0,lasttime=0,mean;unsigned int line=0,last=0,reads=0,wraps=0;
 while(reads<180000 && wraps<12 && baseline_usec()-start<5000000.0) {
  now=baseline_usec();if(readword(s,0x9c,&line)||line>maxline){printf("%s invalid_counter=%u max=%u\n",label,line,maxline);return -1;}
  if(reads && line<last) {
   if(last<maxline-64 || line>=64){wraps=0;last=line;reads++;continue;}
   if(wraps && (now-lasttime<expected_us*0.8 || now-lasttime>expected_us*1.2)){
    wraps=0;
   }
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
