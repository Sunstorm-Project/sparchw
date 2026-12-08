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
static const unsigned int mode800[9]={9,0x29,0x3f,0xf1,0x107,0,4,0x1b,0x273};
static int select_slot(struct state *s,unsigned int slot) {
 struct req r;struct timeval t;
 if(slot!=2 && slot!=10)return -1;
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
#ifndef TCX_CLOCK_TRIAL_TEST
int main(int argc,char **argv) {
 struct state s;struct mapreq map;unsigned int i,v;int p[2],status=0,rc=1;pid_t child;
 if(argc!=2||strcmp(argv[1],"--apply-clock-test")){puts("No device opened. New clock mapping/FS writes require coordination.");return 2;}
 setbuf(stdout,0);s.fd=open(DEVICE,O_RDONLY);if(s.fd<0){perror("open helper");return 1;}
 if(existing(s.fd,9,&s.readbase)||existing(s.fd,7,&s.writebase)){perror("existing mappings");goto done;}
 for(i=0;i<9;i++)if(readword(&s,offs[i],&v)||v!=expected[i])goto done;
 if(readword(&s,0x818,&v)||(v&0x0f000400U)!=0x03000000U)goto done;
 if(measure(&s,expected[8],15150.364,"original"))goto done;
 map.reg_set=12;map.address=0;map.size=0;
 if(ioctl(s.fd,MAP_TCX,&map)){perror("map clock reg12");goto done;}
 if(map.address<0xf0000000U||map.address>0xfffff000U||(map.address&0xfffU)){printf("Invalid clock mapping 0x%x\n",map.address);goto done;}
 clockbase=map.address;
 if(pipe(p))goto done;
 child=fork();if(child<0){close(p[0]);close(p[1]);goto done;}
 if(child==0) {
  fd_set r;struct timeval t;int fail;
  close(p[1]);signal(SIGINT,SIG_IGN);signal(SIGTERM,SIG_IGN);signal(SIGHUP,SIG_IGN);
  FD_ZERO(&r);FD_SET(p[0],&r);t.tv_sec=5;t.tv_usec=0;
  (void)select(p[0]+1,&r,0,0,&t);
  fail=restore_clock_trial(&s);close(p[0]);close(s.fd);_exit(fail?1:0);
 }
 close(p[0]);setbuf(stdout,0);
 if(select_slot(&s,10)||measure(&s,expected[8],15150.364,"slot10_baseline"))goto finish;
 if(select_slot(&s,2)||measure(&s,expected[8],15150.364*322/136.5,"slot2_original_timing"))goto finish;
 for(i=0;i<9;i++)if(writeword(&s,offs[order[i]],mode800[order[i]]))goto finish;
 for(i=0;i<9;i++)if(readword(&s,offs[i],&v)||v!=mode800[i])goto finish;
 if(measure(&s,mode800[8],15150.364*322/136.5*(1056.0*628)/(1528.0*937),"slot2_800x600"))goto finish;
 rc=0;
finish:
 close(p[1]);while(waitpid(child,&status,0)<0)if(errno!=EINTR){rc=1;break;}
 if(!WIFEXITED(status)||WEXITSTATUS(status))rc=1;
 if(measure(&s,expected[8],15150.364,"restored"))rc=1;
 printf("clock_trial=%s\n",rc?"FAILED_CHECK_STATE":"TIMING_AND_FREQUENCY_RESTORED");
done:
 close(s.fd);return rc;
}

#endif
