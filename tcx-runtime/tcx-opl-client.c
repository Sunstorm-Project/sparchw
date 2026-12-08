/* Unprivileged compatibility transport for existing USCSI OPL clients.
 * Loaded only after the guardian drops UID/groups. It forwards no disk I/O. */
#define __EXTENSIONS__ 1
#define _LARGEFILE64_SOURCE 1
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/scsi/impl/uscsi.h>
#include <unistd.h>
#include <fcntl.h>
#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <errno.h>
#include <pthread.h>
#include "opl_protocol.h"
static pthread_mutex_t opl_lock=PTHREAD_MUTEX_INITIALIZER;
static int broker(void){
 const char *s=getenv("SST_BLUESCSI_OPL_FD");char *end;long fd;
 if(!s||!*s)return -1;fd=strtol(s,&end,10);return *end||fd<3||fd>=FD_SETSIZE?-1:(int)fd;
}
static int routed_open(const char *path,int flags,mode_t mode,const char *symbol){
 int (*original)(const char *,int,...);int fd=broker();const char *device=getenv("SST_BLUESCSI_OPL_DEVICE");
 if(fd>=0&&device&&!strcmp(path,device)&&flags==O_RDWR)return dup(fd);
 original=(int (*)(const char *,int,...))dlsym(RTLD_NEXT,symbol);
 if(!original){errno=ENOSYS;return -1;}return original(path,flags,mode);
}
int open(const char *path,int flags,...){
 mode_t mode=0;if(flags&O_CREAT){va_list args;va_start(args,flags);mode=va_arg(args,int);va_end(args);}
 return routed_open(path,flags,mode,"open");
}
int open64(const char *path,int flags,...){
 mode_t mode=0;if(flags&O_CREAT){va_list args;va_start(args,flags);mode=va_arg(args,int);va_end(args);}
 return routed_open(path,flags,mode,"open64");
}
static int transfer(int fd,void *data,unsigned int size,int writing){
 unsigned char *p=data;
 while(size){ssize_t n=writing?send(fd,p,size,0):recv(fd,p,size,0);
  if(n<0&&errno==EINTR)continue;if(n<=0)return -1;p+=n;size-=(unsigned int)n;
 }
 return 0;
}
int ioctl(int fd,int command,...){
 int (*original)(int,int,...);void *arg;va_list args;struct stat a,b;int rootfd=broker();
 va_start(args,command);arg=va_arg(args,void *);va_end(args);
 if(command==USCSICMD&&rootfd>=0&&!fstat(fd,&a)&&!fstat(rootfd,&b)&&S_ISSOCK(a.st_mode)&&a.st_dev==b.st_dev&&a.st_ino==b.st_ino){
  struct uscsi_cmd *cmd=arg;struct sst_opl_request q;struct sst_opl_reply reply;int failed;
  if(!cmd||cmd->uscsi_cdblen>12||cmd->uscsi_cdblen<1||cmd->uscsi_buflen>SST_OPL_MAX||
     (cmd->uscsi_flags!=USCSI_READ&&cmd->uscsi_flags!=USCSI_WRITE)){errno=EINVAL;return -1;}
  memset(&q,0,sizeof(q));q.magic=SST_OPL_MAGIC;q.length=cmd->uscsi_cdblen;q.size=cmd->uscsi_buflen;
  q.read=cmd->uscsi_flags==USCSI_READ;memcpy(q.cdb,cmd->uscsi_cdb,q.length);
  if(!sst_opl_request_valid(&q)){errno=EPERM;return -1;}
  pthread_mutex_lock(&opl_lock);
  failed=transfer(rootfd,&q,sizeof(q),1)||(!q.read&&transfer(rootfd,cmd->uscsi_bufaddr,q.size,1))||transfer(rootfd,&reply,sizeof(reply),0);
  if(!failed&&(reply.magic!=SST_OPL_MAGIC||reply.size>SST_OPL_MAX||reply.size>q.size))failed=1;
  if(!failed&&reply.size)failed=transfer(rootfd,cmd->uscsi_bufaddr,reply.size,0);
  pthread_mutex_unlock(&opl_lock);
  if(failed){errno=EIO;return -1;}
  cmd->uscsi_status=reply.status;cmd->uscsi_resid=q.size-reply.size;
  if(!q.read&&!reply.error)cmd->uscsi_resid=0;
  if(reply.error){errno=reply.error;return -1;}return 0;
 }
 original=(int (*)(int,int,...))dlsym(RTLD_NEXT,"ioctl");if(!original){errno=ENOSYS;return -1;}return original(fd,command,arg);
}
