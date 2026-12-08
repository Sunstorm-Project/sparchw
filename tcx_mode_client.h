#ifndef SST_TCX_MODE_CLIENT_H
#define SST_TCX_MODE_CLIENT_H
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <limits.h>
#include <string.h>
#define SST_TCX_MAGIC 0x54435831U
struct sst_tcx_request {unsigned int magic,w,h;};
struct sst_tcx_response {unsigned int magic,status,w,h;};
/* Graphics-main-thread-only request. Server owns hardware and crash recovery. */
static int sst_tcx_request_mode(unsigned int w,unsigned int h,int *outw,int *outh){
 const char *env=getenv("SPARCFB_MODE_FD");char *end;long number;int fd,flags=0;
 struct sst_tcx_request req;struct sst_tcx_response reply;fd_set fds;struct timeval t;
 ssize_t n;size_t got=0;
 if(!env||!*env)return -1;
 number=strtol(env,&end,10);if(*end||number<3||number>=FD_SETSIZE)return -1;
 fd=(int)number;req.magic=SST_TCX_MAGIC;req.w=w;req.h=h;
#ifdef MSG_NOSIGNAL
 flags=MSG_NOSIGNAL;
#endif
 do{n=send(fd,&req,sizeof(req),flags);}while(n<0&&errno==EINTR);
 if(n!=(ssize_t)sizeof(req))return -1;
 while(got<sizeof(reply)){
  FD_ZERO(&fds);FD_SET(fd,&fds);t.tv_sec=10;t.tv_usec=0;
  do{n=select(fd+1,&fds,0,0,&t);}while(n<0&&errno==EINTR);
  if(n<=0)return -1;
  do{n=read(fd,(char *)&reply+got,sizeof(reply)-got);}while(n<0&&errno==EINTR);
  if(n<=0)return -1;
  got+=(size_t)n;
 }
 if(reply.magic!=SST_TCX_MAGIC||reply.status)return -1;
 if(!((reply.w==320&&reply.h==480)||(reply.w==640&&reply.h==480)||
      (reply.w==800&&reply.h==600)||(reply.w==1024&&reply.h==768)||
      (reply.w==1152&&reply.h==900)))return -1;
 *outw=(int)reply.w;*outh=(int)reply.h;return 0;
}
#endif
