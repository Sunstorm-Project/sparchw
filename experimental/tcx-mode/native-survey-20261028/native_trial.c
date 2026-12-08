/* Coordinated experiment ONLY. --apply changes TCX.
 * Nine timing words via existing driver mappings. No framebuffer open, clock
 * access, new mappings, module load, VRAM, strapping or control-plane access.
 */
#define __EXTENSIONS__ 1
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <errno.h>
#define DEVICE "/devices/pseudo/sst_fbctl@0:sst_fbctl"
#define READ32 (('K'<<8)|1)
#define WRITE32 (('K'<<8)|2)
#define EXISTING_KVA (('K'<<8)|6)
struct req {unsigned int address,value;};
struct mapreq {unsigned int reg_set,address,size;};
static const unsigned int offs[9]={0xa0,0xa4,0xa8,0xac,0xb0,0xc0,0xc4,0xc8,0xcc};
static const unsigned int expected[9]={5,0x15,0x5d,0x173,0x17d,1,9,0x24,0x3a8};
static const unsigned int target[9]={5,0x15,0x12d,0x173,0x17d,1,9,0x2e0,0x3a8};
static const unsigned int order[9]={5,6,7,8,0,1,2,4,3};
struct state {int fd;unsigned int readbase,writebase,vds,vde;};
static int existing(int fd,unsigned int index,unsigned int *out) {
 struct mapreq r;r.reg_set=index;r.address=0;r.size=0;
 if(ioctl(fd,EXISTING_KVA,&r)<0 || r.address<0xf0000000U || r.address>0xfffff000U || (r.address&0xfffU))return -1;
 *out=r.address;return 0;
}
static int readword(struct state *s,unsigned int off,unsigned int *value) {
 struct req r;r.address=s->readbase+off;r.value=0;
 if(ioctl(s->fd,READ32,&r)<0)return -1;
 *value=r.value;return 0;
}
static int writeword(struct state *s,unsigned int off,unsigned int value) {
 struct req r;unsigned int i;
 for(i=0;i<9;i++)if(offs[i]==off)break;
 if(i==9)return -1;
 r.address=s->writebase+off;r.value=value;return ioctl(s->fd,WRITE32,&r);
}
static int restore(struct state *s) {
 int failed=0;unsigned int i,v;
 for(i=0;i<9;i++)if(writeword(s,offs[order[i]],expected[order[i]]))failed=1;
 for(i=0;i<9;i++)if(readword(s,offs[i],&v)||v!=expected[i])failed=1;
 return failed?-1:0;
}
static double usec(void){struct timeval t;gettimeofday(&t,0);return t.tv_sec*1000000.0+t.tv_usec;}
static int period(struct state *s,unsigned int maxline,const char *label) {
 double start=usec(),before,after,first=0,lasttime=0,times[12],durations[12];
 unsigned int line,last=0,reads=0,wraps=0,lines[12],i;
 while(reads<24000 && wraps<12 && usec()-start<1000000.0) {
  before=usec();if(readword(s,0x9c,&line))return -1;after=usec();
  if(line>maxline)return -1;
  if(reads && line<last && !(last>maxline-64 && line<64)){
   fputs("Counter discontinuity; reject capture and restore.\n",stderr);return -1;
  }
  if(reads && line<last){if(!wraps)first=before;lasttime=before;
   times[wraps]=before-start;durations[wraps]=after-before;lines[wraps]=line;wraps++;}
  last=line;reads++;
 }
 for(i=0;i<wraps;i++)printf("%s wrap=%u t_us=%.0f read_us=%.0f line=%u\n",label,i+1,times[i],durations[i],lines[i]);
 if(wraps<8)return -1;
 printf("%s complete_intervals=%u mean_period_us=%.3f reads=%u\n",label,wraps-1,(lasttime-first)/(wraps-1),reads);return 0;
}
static int watchdog(struct state *s,int pipefd) {
 fd_set r;struct timeval timeout;int n;char c;
 signal(SIGINT,SIG_IGN);signal(SIGTERM,SIG_IGN);signal(SIGHUP,SIG_IGN);
 FD_ZERO(&r);FD_SET(pipefd,&r);timeout.tv_sec=3;timeout.tv_usec=0;
 n=select(pipefd+1,&r,0,0,&timeout);
 if(n>0 && read(pipefd,&c,1)==1 && c=='D'){close(pipefd);return 0;}
 n=restore(s);close(pipefd);return n?2:0;
}
static int shiftblank(struct state *s) {
 unsigned int i,v;
 for(i=0;i<9;i++)if(writeword(s,offs[order[i]],target[order[i]]))return -1;
 for(i=0;i<9;i++)if(readword(s,offs[i],&v)||v!=target[i])return -1;
 return 0;
}
int main(int argc,char **argv) {
 struct state s;struct stat st;unsigned int v;int pipefd[2],status=0,rc=1,i;pid_t child=-1;
 if(argc!=2 || strcmp(argv[1],"--apply")){puts("No device opened. 320x200 native-active trial requires separate coordinated approval.");return 2;}
 if(stat(DEVICE,&st)||!S_ISCHR(st.st_mode)){perror("existing node");return 1;}
 s.fd=open(DEVICE,O_RDONLY);if(s.fd<0){perror("open");return 1;}
 if(existing(s.fd,9,&s.readbase)||existing(s.fd,7,&s.writebase)){fputs("Existing mappings missing; refuse without creating mappings.\n",stderr);goto end;}
 for(i=0;i<9;i++)if(readword(&s,offs[i],&v)||v!=expected[i]){fputs("Starting fingerprint mismatch; refuse.\n",stderr);goto end;}
 if(readword(&s,0x818,&v)||(v&0x400U)||!(v&0x80U)){fputs("Require video already blanked with sync enabled; refuse.\n",stderr);goto end;}
 s.vds=expected[7];s.vde=expected[8];setbuf(stdout,0);
 if(period(&s,s.vde,"before"))goto end;
 for(i=0;i<9;i++)if(readword(&s,offs[i],&v)||v!=expected[i])goto end;
 if(readword(&s,0x818,&v)||(v&0x400U)||!(v&0x80U))goto end;
 if(pipe(pipefd)){perror("pipe");goto end;}
 child=fork();if(child<0){close(pipefd[0]);close(pipefd[1]);goto end;}
 if(child==0){int childrc;close(pipefd[1]);childrc=watchdog(&s,pipefd[0]);close(s.fd);_exit(childrc);}
 close(pipefd[0]);
 if(shiftblank(&s))goto rollback;
 if(period(&s,target[8],"changed"))goto rollback;
 rc=0;
rollback:
 if(restore(&s))rc=1;
 if(!rc){for(i=0;i<9;i++)if(readword(&s,offs[i],&v)||v!=expected[i])rc=1;}
 /* Cancel watchdog only once the original timing fingerprint is verified. */
 if(!rc){if(write(pipefd[1],"D",1)!=1)rc=1;}
 close(pipefd[1]);while(waitpid(child,&status,0)<0){if(errno!=EINTR){rc=1;break;}}
 if(!WIFEXITED(status)||WEXITSTATUS(status))rc=1;
 if(!rc && period(&s,s.vde,"restored"))rc=1;
 printf("trial_result=%s\n",rc?"FAILED_CHECK_RESTORATION":"RESTORED");
end:
 close(s.fd);return rc;
}
