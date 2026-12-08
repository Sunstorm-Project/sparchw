/* Blanked serial-clock proof only. No framebuffer, timing or palette writes.
 * Restores ROM slot1 tuple and selects original FS10. */
#define main unused_baseline_main
#include "native_trial.c"
#undef main
#define MAP_TCX (('K'<<8)|3)
#include "pll126_packets.h"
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

static unsigned int port;
static int pause_ms(unsigned int ms){struct timeval t;t.tv_sec=ms/1000;t.tv_usec=(ms%1000)*1000;return select(0,0,0,0,&t)<0?-1:0;}
static int put_nibble(struct state *s,unsigned int n){struct req r;r.address=port;r.value=n<<24;return ioctl(s->fd,WRITE32,&r);}
static int packet(struct state *s,const unsigned char *v){unsigned int i;double start;
 if(pause_ms(60))return -1;
 start=baseline_usec();
 for(i=0;i<43;i++){if(put_nibble(s,v[i])||pause_ms(1))return -1;}
 printf("serial_packet_43writes_us=%.0f\n",baseline_usec()-start);fflush(stdout);
 return pause_ms(60);
}
static int slot(struct state *s,unsigned int n){if(n!=1&&n!=10)return -1;return put_nibble(s,n)||pause_ms(60)?-1:0;}
int main(int argc,char **argv){
 struct state s;struct mapreq map;unsigned int i,v,misc;int p[2],status=0,rc=1;pid_t child;char c;fd_set r;struct timeval timeout;
 if(argc!=2||strcmp(argv[1],"--blanked-pll126")){puts("No device opened; requires coordinated clock experiment.");return 2;}
 s.fd=open(DEVICE,O_RDONLY);if(s.fd<0)return 1;
 if(existing(s.fd,9,&s.readbase))goto done;
 for(i=0;i<9;i++)if(readword(&s,offs[i],&v)||v!=expected[i])goto done;
 if(readword(&s,0x818,&misc)||(misc&0x0f000400U)!=0x03000000U)goto done;
 if(measure(&s,expected[8],15150.364,"original"))goto done;
 map.reg_set=12;map.address=0;map.size=0;
 if(ioctl(s.fd,MAP_TCX,&map)||map.address<0xf0000000U||map.address>0xfffff000U||(map.address&0xfffU))goto done;
 port=map.address;if(pipe(p))goto done;
 child=fork();if(child<0){close(p[0]);close(p[1]);goto done;}
 if(child==0){int bad=0;
  close(p[1]);signal(SIGINT,SIG_IGN);signal(SIGTERM,SIG_IGN);signal(SIGHUP,SIG_IGN);
  FD_ZERO(&r);FD_SET(p[0],&r);timeout.tv_sec=20;timeout.tv_usec=0;
  if(select(p[0]+1,&r,0,0,&timeout)>0)(void)read(p[0],&c,1);
  /* Restore active baseline before touching inactive slot1. */
  if(slot(&s,10))bad=1;
  if(packet(&s,pll1_original))bad=1;
  if(slot(&s,10))bad=1;
  close(p[0]);close(s.fd);_exit(bad?1:0);
 }
 close(p[0]);
 if(packet(&s,pll126)||slot(&s,1))goto finish;
 if(measure(&s,expected[8],15150.364*322.0/(343.0/8),"custom126_original_timings"))goto finish;
 rc=0;
finish:
 close(p[1]);while(waitpid(child,&status,0)<0)if(errno!=EINTR){rc=1;break;}
 if(!WIFEXITED(status)||WEXITSTATUS(status))rc=1;
 for(i=0;i<9;i++)if(readword(&s,offs[i],&v)||v!=expected[i])rc=1;
 if(readword(&s,0x818,&v)||(v&0x0f000400U)!=(misc&0x0f000400U))rc=1;
 if(measure(&s,expected[8],15150.364,"restored"))rc=1;
 printf("blanked_pll126=%s\n",rc?"FAILED":"PASS");
done:close(s.fd);return rc;
}
