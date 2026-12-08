/* Solaris7 SS4-specific privileged hardware guardian; child runs as caller. Launch before application threads.
 * Owns last /dev/fb descriptor/mapping so crash cleanup precedes final restore.
 * Never opens control plane, programs reset/strapping, or runs full ROM init. */
#define __EXTENSIONS__ 1
#include <sys/types.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/fbio.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <sys/socket.h>
#include <stdio.h>
/* Use the Solaris libc ABI, even when a build SDK has compatibility
 * redirects in its headers. This privileged executable has no shim dependency. */
#undef fprintf
#undef snprintf
#undef sprintf
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <errno.h>
#include "../tcx_mode_client.h"
#include "mode_policy.h"
#include "clock_packets.h"
#include "period_tracker.h"
#include "session_privilege.h"
#include "opl_broker.h"
#define READ32 (('K'<<8)|1)
#define WRITE32 (('K'<<8)|2)
#define MAP_TCX (('K'<<8)|3)
#define EXISTING (('K'<<8)|6)
#define CONTROL 0x0f000400U
struct req{unsigned int address,value;};
struct mapreq{unsigned int reg_set,address,size;};
static const unsigned int offsets[9]={0xa0,0xa4,0xa8,0xac,0xb0,0xc0,0xc4,0xc8,0xcc};
static const unsigned int order[9]={5,6,7,8,0,1,2,4,3};
static int kfd=-1,fbfd=-1,current=3,mode_valid=1,native640_failed=0;
static unsigned int readbase,writebase,clockbase,original_misc;
static unsigned int dacbase, saved_mask, saved_address;
static int dac_saved,child_writes_mask;
static unsigned int current_mask=255;
static int dac_write(unsigned int off,unsigned int value){struct req r;r.address=dacbase+off;r.value=value<<24;return ioctl(kfd,WRITE32,&r);}
static int dac_read(unsigned int off,unsigned int *value){struct req r;r.address=dacbase+off;r.value=0;if(ioctl(kfd,READ32,&r))return -1;*value=r.value>>24;return 0;}
static volatile sig_atomic_t stopping;
static void stop_signal(int sig){stopping=sig;}
static int delay(unsigned int ms){struct timeval t;t.tv_sec=ms/1000;t.tv_usec=(ms%1000)*1000;return select(0,0,0,0,&t)<0?-1:0;}
static double now_us(void){return (double)gethrtime()/1000.0;}
static int rd(unsigned int off,unsigned int *v){struct req r;r.address=readbase+off;r.value=0;if(ioctl(kfd,READ32,&r))return -1;*v=r.value;return 0;}
static int wr(unsigned int base,unsigned int off,unsigned int v){struct req r;r.address=base+off;r.value=v;return ioctl(kfd,WRITE32,&r);}
static int mapping(unsigned int reg,unsigned int *v,int create){struct mapreq m;m.reg_set=reg;m.address=0;m.size=0;
 if(ioctl(kfd,create?MAP_TCX:EXISTING,&m)||m.address<0xf0000000U||m.address>0xfffff000U||(m.address&0xfffU))return -1;
 *v=m.address;return 0;
}
static int video(unsigned int control){unsigned int v;if(rd(0x818,&v))return -1;return wr(readbase,0x818,(v&~CONTROL)|(control&CONTROL));}
static int slot(unsigned int fs){if(fs!=1&&fs!=2&&fs!=4&&fs!=10)return -1;return wr(clockbase,0,fs<<24)||delay(60)?-1:0;}
static int packet(const unsigned char *data,unsigned int saved_fs){unsigned int i;
 if(delay(60))return -1;
 if(saved_fs!=1&&saved_fs!=2&&saved_fs!=4&&saved_fs!=10)return -1;
 for(i=0;i<43;i++)if(wr(clockbase,0,(unsigned int)(i==42?saved_fs:data[i])<<24)||delay(1))return -1;
 return delay(60);
}
static int timings(int index){unsigned int j,v;const struct tcx_mode *m=&tcx_modes[index];
 for(j=0;j<9;j++)if(wr(writebase,offsets[order[j]],m->timing[order[j]]))return -1;
 for(j=0;j<9;j++)if(rd(offsets[j],&v)||v!=m->timing[j])return -1;
 return 0;
}
static int period(int index){
 double start=now_us(),mean;unsigned int line=0;
 struct tcx_period_tracker tracker;
 const struct tcx_mode *m=&tcx_modes[index];
 memset(&tracker,0,sizeof(tracker));
 while(tracker.reads<250000&&tracker.intervals<11&&now_us()-start<5000000.0){
  if(rd(0x9c,&line)||tcx_period_sample(&tracker,line,m->timing[8],now_us(),m->period)){
   fprintf(stderr,"tcx-mode: invalid counter %u max %u\n",line,m->timing[8]);return -1;
  }
 }
 if(tracker.intervals<7){fprintf(stderr,"tcx-mode: insufficient intervals %u reads %u\n",tracker.intervals,tracker.reads);return -1;}
 mean=tracker.sum/tracker.intervals;
 if(tcx_debug)fprintf(stderr,"tcx-mode: %ux%u period %.3fus\n",m->w,m->h,mean);
 return mean<m->period*0.97||mean>m->period*1.03?-1:0;
}
/* Wait for the beginning of blanking; bounded poll, no scheduler guarantees.
 * This is experimental synchronization, not a proven tear-free latch. */
static int select_mask(unsigned int mask){
 unsigned int line,check;double deadline=now_us()+100000.0;int seen_active=0;
 if(!dac_saved || (mask!=15&&mask!=240&&mask!=255))return -1;
 /* The supervised child can flip the already-mapped DAC read mask. */
 if(mask==current_mask && !child_writes_mask)return 0;
 if(mask!=255){
  while(now_us()<deadline&&!stopping){
   if(rd(0x9c,&line))return -1;
   if(line>tcx_modes[current].timing[7]&&line<tcx_modes[current].timing[8])seen_active=1;
   if(seen_active&&line<tcx_modes[current].timing[7])break;
  }
  if(stopping||now_us()>=deadline)return -1;
 }
 if(dac_write(0,4)||dac_write(8,mask)||dac_read(8,&check)||check!=mask||dac_write(0,saved_address))return -1;
 current_mask=mask;
 return 0;
}
static int restore_hardware(void){int bad=0;unsigned int v;
 /* Continue best-effort restoration after any individual failure. */
 if(video(original_misc&~0x400U))bad=1;
 if(timings(3))bad=1;
 if(slot(10))bad=1;
 if(packet(pll1_original,10))bad=1;
 if(slot(10))bad=1;
 if(video(original_misc))bad=1;
 if(rd(0x818,&v)||(v&CONTROL)!=(original_misc&CONTROL))bad=1;
 if(period(3))bad=1;
 current=3;mode_valid=!bad;return bad?-1:0;
}
/* Preserve the existing display reconnect sequence from the installed
 * low-resolution guardian, including its bounded frame-start latch. */
static int wait_frame_start(int index){
 unsigned int line;int seen_end=0;double deadline=now_us()+200000.0;
 while(!stopping&&now_us()<deadline){
  if(rd(0x9c,&line)||line>tcx_modes[index].timing[8])return -1;
  if(line>=tcx_modes[index].timing[8]-8)seen_end=1;
  if(seen_end&&line<4)return 0;
 }
 fprintf(stderr,"tcx-mode: frame-start wait failed\n");return -1;
}
static int change_mode(int index,unsigned char *fb,unsigned int size){
 if(index==current&&mode_valid)return 0;
 mode_valid=0;
 if(video(0x03000000U)){fprintf(stderr,"tcx-mode: sync-disable failed\n");return -1;}
 if(delay(3000))return -1;
 if(timings(index)){fprintf(stderr,"tcx-mode: timing write/readback failed\n");return -1;}
 if((index==0||index==4)&&packet(index==4?pll_low:pll315,tcx_modes[current].fs)){fprintf(stderr,"tcx-mode: clock packet failed\n");return -1;}
 if(slot(tcx_modes[index].fs)){fprintf(stderr,"tcx-mode: clock selection failed\n");return -1;}
 if(delay(2000))return -1;
 memset(fb,0,size);
 if(wait_frame_start(index))return -1;
 if(video(0x400)){fprintf(stderr,"tcx-mode: video enable failed\n");return -1;}
 /* Measure with scanout enabled on a cleared screen. Some transitions leave
  * the line counter stopped while video is blanked. Never acknowledge the
  * new mode until the same bounded rate check succeeds. */
 if(period(index)){fprintf(stderr,"tcx-mode: rate check failed\n");return -1;}
 current=index;mode_valid=1;return 0;
}
int main(int argc,char **argv){
 unsigned char red[256],green[256],blue[256];struct fbcmap cmap;int palette_saved=0;
 int pair[2],status=0,rc=1,bad=0,opened=0,restore_bad=0;pid_t child=-1,got;
 unsigned int j,v,size=0;unsigned char *fb=MAP_FAILED,*saved=0;struct fbtype type;
 struct sigaction action;char fdtext[64],oplfdtext[64];
 if(argc<3||strcmp(argv[1],"--")){fprintf(stderr,"Usage: tcx-mode-run -- program [args...]\n");return 2;}
 memset(&action,0,sizeof(action));action.sa_handler=(void (*)(void))stop_signal;sigemptyset(&action.sa_mask);
 sigaction(SIGTERM,&action,0);sigaction(SIGINT,&action,0);sigaction(SIGHUP,&action,0);signal(SIGPIPE,SIG_IGN);
 signal(SIGTSTP,SIG_IGN);
 if(tcx_session_begin()||stopping)goto cleanup;
 if(opl_begin())goto cleanup;
 kfd=open("/devices/pseudo/sst_fbctl@0:sst_fbctl",O_RDONLY);if(kfd<0){perror("tcx-mode: framebuffer-control device");goto cleanup;}
 if(mapping(9,&readbase,0)||mapping(7,&writebase,0))goto cleanup;
 for(j=0;j<9;j++)if(rd(offsets[j],&v)||v!=tcx_modes[3].timing[j])goto cleanup;
 if(rd(0x818,&original_misc))goto cleanup;
 /* Stock awake video (0x400) and the earlier console-quiet baseline
  * (0x03000000) are both valid. Timing and scan-rate checks remain mandatory.
  * Preserve the exact original control state for restoration. */
 if((original_misc&CONTROL)!=0x03000000U && (original_misc&CONTROL)!=0x00000400U){
  fprintf(stderr,"tcx-mode: unsupported baseline control %08x\n",original_misc&CONTROL);goto cleanup;
 }
 if(tcx_debug)fprintf(stderr,"tcx-mode: baseline control %08x\n",original_misc&CONTROL);
 if(period(3))goto cleanup;
 if(mapping(12,&clockbase,1))goto cleanup;
 fbfd=open("/dev/fb",O_RDWR);if(fbfd<0)goto cleanup;
 if(ioctl(fbfd,FBIOGTYPE,&type)||type.fb_width!=1152||type.fb_height!=900||type.fb_depth!=8||type.fb_size!=1048576)goto cleanup;
 /* No restoration writes until the supported framebuffer is validated. */
 opened=1;
 cmap.index=0;cmap.count=256;cmap.red=red;cmap.green=green;cmap.blue=blue;
 if(ioctl(fbfd,FBIOGETCMAP,&cmap))goto cleanup;
 palette_saved=1;
 if(getenv("SPARCFB_NIBBLE")&&!strcmp(getenv("SPARCFB_NIBBLE"),"1")){
  if(mapping(11,&dacbase,1)||dac_read(0,&saved_address))goto cleanup;
  if(dac_write(0,4)||dac_read(8,&saved_mask)){dac_write(0,saved_address);goto cleanup;}
  dac_saved=1;if(dac_write(0,saved_address)||saved_mask!=255)goto cleanup;
 }
 size=(unsigned int)type.fb_size;fb=mmap(0,size,PROT_READ|PROT_WRITE,MAP_SHARED,fbfd,0);if(fb==MAP_FAILED)goto cleanup;
 saved=malloc(size);if(!saved)goto cleanup;memcpy(saved,fb,size);
 if(socketpair(AF_UNIX,SOCK_STREAM,0,pair))goto cleanup;
 memset(&action,0,sizeof(action));action.sa_handler=(void (*)(void))stop_signal;sigemptyset(&action.sa_mask);
 sigaction(SIGTERM,&action,0);sigaction(SIGINT,&action,0);sigaction(SIGHUP,&action,0);signal(SIGPIPE,SIG_IGN);
 child_writes_mask=dac_saved&&getenv("SPARCFB_NIBBLE")&&!strcmp(getenv("SPARCFB_NIBBLE"),"1");
 child=fork();if(child<0){close(pair[0]);close(pair[1]);goto cleanup;}
 if(child==0){
  close(pair[0]);munmap(fb,size);close(fbfd);close(kfd);
  if(opl_device>=0)close(opl_device);
  if(opl_pair[0]>=0)close(opl_pair[0]);
  signal(SIGTERM,SIG_DFL);signal(SIGINT,SIG_DFL);signal(SIGHUP,SIG_DFL);signal(SIGPIPE,SIG_DFL);
  snprintf(fdtext,sizeof(fdtext),"SPARCFB_MODE_FD=%d",pair[1]);
  if(putenv(fdtext))_exit(126);
  if(child_writes_mask){if(putenv("SPARCFB_DIRECT_MASK=1"))_exit(126);}
  else tcx_remove_env("SPARCFB_DIRECT_MASK");
  if(opl_pair[1]>=0){
   snprintf(oplfdtext,sizeof(oplfdtext),"SST_BLUESCSI_OPL_FD=%d",opl_pair[1]);
   if(putenv(oplfdtext))_exit(126);
  }
  signal(SIGTSTP,SIG_DFL);
  if(tcx_drop_application_privileges()){fprintf(stderr,"tcx-mode: cannot drop application privileges\n");_exit(126);}
  if(getenv("SST_TCX_LIBRARY_PATH")){
   const char *path=getenv("SST_TCX_LIBRARY_PATH");char *env=malloc(strlen(path)+17);
   if(!env)_exit(126);strcpy(env,"LD_LIBRARY_PATH=");strcat(env,path);if(putenv(env))_exit(126);
  }
  {
   const char *extra=getenv("SST_TCX_PRELOAD");
   const char *client=opl_pair[1]>=0?TCX_OPL_CLIENT:"";
   if(*client||(extra&&*extra)){
    char *env=malloc(strlen(client)+(extra?strlen(extra):0)+14);
    if(!env)_exit(126);sprintf(env,"LD_PRELOAD=%s%s%s",client,*client&&extra&&*extra?" ":"",extra?extra:"");
    if(putenv(env))_exit(126);
   }
  }
  execvp(argv[2],argv+2);perror(argv[2]);_exit(127);
 }
 close(pair[1]);
 if(opl_pair[1]>=0){close(opl_pair[1]);opl_pair[1]=-1;}
 if(fcntl(pair[0],F_SETFL,O_NONBLOCK)<0)goto cleanup;
 if(opl_pair[0]>=0&&fcntl(opl_pair[0],F_SETFL,O_NONBLOCK)<0)goto cleanup;
 for(;;){fd_set fds;struct timeval t;int n;struct sst_tcx_request q;struct sst_tcx_response answer;
  got=waitpid(child,&status,WNOHANG);if(got==child)break;
  if(got<0&&errno!=EINTR){bad=1;break;}
  if(stopping){kill(child,SIGTERM);delay(500);kill(child,SIGKILL);while(waitpid(child,&status,0)<0&&errno==EINTR){}break;}
  FD_ZERO(&fds);FD_SET(pair[0],&fds);if(opl_pair[0]>=0)FD_SET(opl_pair[0],&fds);t.tv_sec=0;t.tv_usec=100000;
  n=select((opl_pair[0]>pair[0]?opl_pair[0]:pair[0])+1,&fds,0,0,&t);if(n<0){if(errno==EINTR)continue;bad=1;break;}if(!n)continue;
  if(opl_pair[0]>=0&&FD_ISSET(opl_pair[0],&fds)){
   int result=opl_request();
   if(result>0){close(opl_pair[0]);opl_pair[0]=-1;}
   else if(result<0){bad=1;stopping=SIGTERM;continue;}
  }
  if(!FD_ISSET(pair[0],&fds))continue;
  n=recv(pair[0],&q,sizeof(q),0);
  if(n!=(int)sizeof(q)){
   if(n==0){delay(100);got=waitpid(child,&status,WNOHANG);if(got==child)break;}
   kill(child,SIGTERM);delay(500);kill(child,SIGKILL);
   while(waitpid(child,&status,0)<0&&errno==EINTR){}bad=1;break;
  }
  answer.magic=SST_TCX_MAGIC;answer.status=0;
  if(q.magic!=SST_TCX_MAGIC)answer.status=1;
  else if(q.w==0xffffffffU){
   if(select_mask(q.h)){answer.status=1;bad=1;stopping=SIGTERM;kill(child,SIGTERM);}
  }
  else if(q.w||q.h){int mode=tcx_choose_mode(q.w,q.h);
   if(mode==0&&(native640_failed || (getenv("SST_TCX_MIN_800")&&!strcmp(getenv("SST_TCX_MIN_800"),"1"))))mode=1;
   if(mode<0)answer.status=1;
   else {
    int failed=dac_saved&&select_mask(255);
    if(!failed){
     failed=change_mode(mode,fb,size);
     if(failed&&mode==0&&getenv("SST_KEEN_INDEX8")){
      native640_failed=1;
      /* The pre-existing 800x600 clock avoids reprogramming PLL1 when
       * the experimental 640 clock does not pass validation. The engine
       * remains 320x200 and scales by two in either physical mode. */
      if(tcx_debug)fprintf(stderr,"tcx-mode: checking validated 800x600 fallback\n");
      failed=change_mode(1,fb,size);
     }
    }
    if(failed){answer.status=1;bad=1;stopping=SIGTERM;kill(child,SIGTERM);}
   }
  }
  answer.w=tcx_modes[current].w;answer.h=tcx_modes[current].h;
  if(send(pair[0],&answer,sizeof(answer),0)!=(int)sizeof(answer)){kill(child,SIGTERM);}
 }
 close(pair[0]);child=-1;
 rc=bad?1:(WIFEXITED(status)?WEXITSTATUS(status):128+WTERMSIG(status));
cleanup:
 if(child>0){kill(child,SIGKILL);while(waitpid(child,0,0)<0&&errno==EINTR){}}
 signal(SIGTERM,SIG_IGN);signal(SIGINT,SIG_IGN);signal(SIGHUP,SIG_IGN);
 if(opened&&video(original_misc&~0x400U))restore_bad=1;
 if(fb!=MAP_FAILED){if(saved){memcpy(fb,saved,size);if(memcmp(fb,saved,size))restore_bad=1;}if(munmap(fb,size))restore_bad=1;}
 if(palette_saved&&ioctl(fbfd,FBIOPUTCMAP,&cmap))restore_bad=1;
 if(dac_saved&&(dac_write(0,4)||dac_write(8,saved_mask)||dac_write(0,saved_address)))restore_bad=1;
 if(fbfd>=0&&close(fbfd))restore_bad=1;
 /* Last framebuffer close may reset hardware; this MUST come afterward. */
 if(opened&&restore_hardware())restore_bad=1;
 if(dac_saved){unsigned int check;
  if(dac_write(0,4)||dac_write(8,saved_mask)||dac_read(8,&check)||check!=saved_mask||dac_write(0,saved_address))restore_bad=1;
 }
 free(saved);if(kfd>=0)close(kfd);
 opl_end();
 if(tcx_session_end())restore_bad=1;
 if(restore_bad||tcx_debug)fprintf(stderr,"tcx-mode: final restoration %s\n",restore_bad?"FAILED":"complete");
 return (bad||restore_bad)?1:rc;
}
