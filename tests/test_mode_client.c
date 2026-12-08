#include <assert.h>
#include <stdio.h>
#include <sys/wait.h>
#include "../tcx_mode_client.h"
static void trial(int bad,unsigned int width){int fd[2],w=0,h=0,status;pid_t child;char value[20];
 struct sst_tcx_request q;struct sst_tcx_response r={SST_TCX_MAGIC,0,width,480};
 assert(socketpair(AF_UNIX,SOCK_STREAM,0,fd)==0);child=fork();assert(child>=0);
 if(!child){close(fd[0]);assert(read(fd[1],&q,sizeof(q))==sizeof(q));assert(q.magic==SST_TCX_MAGIC&&q.w==width&&q.h==480);
  if(bad==1)r.magic=0;if(bad==2)r.status=1;if(bad==3)r.w=99999;
  if(bad!=4){assert(write(fd[1],&r,5)==5);assert(write(fd[1],(char *)&r+5,sizeof(r)-5)==sizeof(r)-5);}
  close(fd[1]);_exit(0);
 }
 close(fd[1]);snprintf(value,sizeof(value),"%d",fd[0]);assert(setenv("SPARCFB_MODE_FD",value,1)==0);
 assert(sst_tcx_request_mode(width,480,&w,&h)==(bad?-1:0));if(!bad)assert(w==(int)width&&h==480);
 close(fd[0]);assert(waitpid(child,&status,0)==child);assert(WIFEXITED(status)&&!WEXITSTATUS(status));
}
int main(void){int i,w,h;for(i=0;i<5;i++)trial(i,640);trial(0,320);
 setenv("SPARCFB_MODE_FD","not-an-fd",1);assert(sst_tcx_request_mode(640,480,&w,&h)<0);
 unsetenv("SPARCFB_MODE_FD");assert(sst_tcx_request_mode(640,480,&w,&h)<0);
 puts("PASS: fragmented reply, bad magic/status/bounds, peer EOF, malformed/missing fd.");return 0;
}
