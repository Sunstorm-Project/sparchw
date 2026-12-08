#define _STRUCTURED_PROC 1
#define __EXTENSIONS__ 1
#include <sys/types.h>
#include <sys/procfs.h>
#include <sys/time.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <string.h>
static double seconds(timestruc_t t){return t.tv_sec+t.tv_nsec/1e9;}
static int sample(const char *path,prusage_t *p){int fd=open(path,O_RDONLY);ssize_t n;if(fd<0)return -1;n=read(fd,p,sizeof(*p));close(fd);return n==sizeof(*p)?0:-1;}
static int lwps(const char *path,unsigned char *buf,unsigned int capacity){int fd=open(path,O_RDONLY);ssize_t n;if(fd<0)return -1;n=read(fd,buf,capacity);close(fd);return (int)n;}
int main(int argc,char **argv){char path[100],lpath[100];prusage_t first,last,p;double start,prev,now;int i,n0,n1,asfd=-1;unsigned int address=0,frame=0,lastframe=0;unsigned char before[32768],after[32768];
 if((argc!=2&&argc!=3)||atoi(argv[1])<=0)return 2;
 if(argc==3){address=(unsigned int)strtoul(argv[2],0,16);if(address<0x10000||address>0x04000000||address%4)return 2;snprintf(path,sizeof(path),"/proc/%d/as",atoi(argv[1]));asfd=open(path,O_RDONLY);if(asfd<0||pread(asfd,&lastframe,4,(off_t)address)!=4)return 1;}
 snprintf(path,sizeof(path),"/proc/%d/usage",atoi(argv[1]));snprintf(lpath,sizeof(lpath),"/proc/%d/lusage",atoi(argv[1]));
 if(sample(path,&first)){perror(path);return 1;}last=first;n0=lwps(lpath,before,sizeof(before));start=prev=(double)gethrtime()/1e9;
 puts("second,user_percent,system_percent,trap_percent,major_faults,input_blocks,syscalls,io_bytes,presented_updates_per_sec");
 for(i=0;i<15;i++){struct timeval t;t.tv_sec=1;t.tv_usec=0;select(0,0,0,0,&t);
  if(sample(path,&p))return 1;now=(double)gethrtime()/1e9;
  if(asfd>=0&&pread(asfd,&frame,4,(off_t)address)!=4)return 1;
  printf("%.3f,%.2f,%.2f,%.2f,%lu,%lu,%lu,%lu,%.3f\n",now-start,100*(seconds(p.pr_utime)-seconds(last.pr_utime))/(now-prev),100*(seconds(p.pr_stime)-seconds(last.pr_stime))/(now-prev),100*(seconds(p.pr_ttime)-seconds(last.pr_ttime))/(now-prev),p.pr_majf-last.pr_majf,p.pr_inblk-last.pr_inblk,p.pr_sysc-last.pr_sysc,p.pr_ioch-last.pr_ioch,asfd>=0?(frame-lastframe)/(now-prev):-1.0);
  lastframe=frame;
  last=p;prev=now;
 }
 n1=lwps(lpath,after,sizeof(after));
 if(n0>=(int)sizeof(prheader_t)&&n1>=(int)sizeof(prheader_t)){
  prheader_t h0,h1;long a,b;memcpy(&h0,before,sizeof(h0));memcpy(&h1,after,sizeof(h1));
  puts("LWP,user_percent,system_percent,trap_percent");
  if(h0.pr_entsize>=(long)sizeof(prusage_t)&&h1.pr_entsize>=(long)sizeof(prusage_t))
  for(a=0;a<h1.pr_nent&&sizeof(h1)+(a+1)*h1.pr_entsize<=(unsigned int)n1;a++){
   prusage_t x,y;memcpy(&x,after+sizeof(h1)+a*h1.pr_entsize,sizeof(x));
   for(b=0;b<h0.pr_nent&&sizeof(h0)+(b+1)*h0.pr_entsize<=(unsigned int)n0;b++){
    memcpy(&y,before+sizeof(h0)+b*h0.pr_entsize,sizeof(y));if(x.pr_lwpid!=y.pr_lwpid)continue;
    printf("%ld,%.2f,%.2f,%.2f\n",(long)x.pr_lwpid,100*(seconds(x.pr_utime)-seconds(y.pr_utime))/(now-start),100*(seconds(x.pr_stime)-seconds(y.pr_stime))/(now-start),100*(seconds(x.pr_ttime)-seconds(y.pr_ttime))/(now-start));break;
   }
  }
 }
 if(asfd>=0)close(asfd);
 return 0;
}
