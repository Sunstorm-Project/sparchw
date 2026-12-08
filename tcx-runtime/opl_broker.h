#ifndef SST_TCX_OPL_BROKER_H
#define SST_TCX_OPL_BROKER_H
#include <sys/scsi/impl/uscsi.h>
#include "opl_protocol.h"
#ifndef TCX_OPL_DEVICE
#define TCX_OPL_DEVICE "/dev/rdsk/c0t1d0s2"
#endif
#ifndef TCX_OPL_CLIENT
#define TCX_OPL_CLIENT "/opt/sst/libexec/tcx-opl-client.so"
#endif
static int opl_device=-1,opl_pair[2]={-1,-1};
static unsigned int opl_frames,opl_owner;
static int opl_submitted;
static unsigned int opl_u32(const unsigned char *p){return (unsigned int)p[0]<<24|(unsigned int)p[1]<<16|(unsigned int)p[2]<<8|p[3];}
static int opl_command(const struct sst_opl_request *q,unsigned char *data,unsigned int *status){
 struct uscsi_cmd cmd;memset(&cmd,0,sizeof(cmd));
 cmd.uscsi_cdb=(char *)q->cdb;cmd.uscsi_cdblen=q->length;
 cmd.uscsi_bufaddr=(char *)data;cmd.uscsi_buflen=q->size;
 cmd.uscsi_flags=q->read?USCSI_READ:USCSI_WRITE;cmd.uscsi_timeout=2;
 if(ioctl(opl_device,USCSICMD,&cmd)<0)return -1;
 *status=cmd.uscsi_status;
 return cmd.uscsi_status||cmd.uscsi_resid?-1:0;
}
static int opl_begin(void){
 const char *requested=getenv("SST_BLUESCSI_OPL_DEVICE");unsigned char identity[36]={0};unsigned int status;
 struct sst_opl_request q;memset(&q,0,sizeof(q));
 if(!requested||!*requested)return 0;
 /* Never accept an arbitrary caller-selected disk, even for vendor commands. */
 if(strcmp(requested,TCX_OPL_DEVICE)){fprintf(stderr,"tcx-mode: OPL device is not configured for this helper\n");return -1;}
 opl_device=open(TCX_OPL_DEVICE,O_RDWR);if(opl_device<0)return -1;
 q.magic=SST_OPL_MAGIC;q.length=6;q.size=36;q.read=1;q.cdb[0]=0x12;q.cdb[4]=36;
 if(opl_command(&q,identity,&status)||
    (memcmp(identity+16,"BlueSCSI Pico",13)&&(memcmp(identity+8,"BLUESCSI ",8)||memcmp(identity+16,"HARDDRIVE",9)))){
  fprintf(stderr,"tcx-mode: configured OPL device is not BlueSCSI\n");return -1;
 }
 if(socketpair(AF_UNIX,SOCK_STREAM,0,opl_pair))return -1;
 return 0;
}
static int opl_io(int fd,void *bytes,unsigned int length,int writing){
 unsigned char *p=bytes;hrtime_t deadline=gethrtime()+2000000000LL;
 while(length){fd_set fds;struct timeval timeout;ssize_t n;
  if(gethrtime()>=deadline)return -1;
  FD_ZERO(&fds);FD_SET(fd,&fds);timeout.tv_sec=0;timeout.tv_usec=100000;
  n=select(fd+1,writing?0:&fds,writing?&fds:0,0,&timeout);
  if(n<0){if(errno==EINTR)continue;return -1;}if(!n)continue;
  n=writing?send(fd,p,length,0):recv(fd,p,length,0);
  if(n<0&&(errno==EINTR||errno==EAGAIN))continue;
  if(n<=0)return -1;p+=n;length-=(unsigned int)n;
 }
 return 0;
}
static int opl_request(void){
 struct sst_opl_request q;struct sst_opl_reply reply;unsigned char data[SST_OPL_MAX]={0};int valid;
 {ssize_t peek=recv(opl_pair[0],&q,sizeof(q),MSG_PEEK);
  if(peek==0)return 1; /* orderly audio close is not a failed game */
  if(peek<0&&(errno==EINTR||errno==EAGAIN))return 0;
  if(peek<0)return -1;
 }
 memset(&reply,0,sizeof(reply));reply.magic=SST_OPL_MAGIC;
 if(opl_io(opl_pair[0],&q,sizeof(q),0)||!sst_opl_request_valid(&q))return -1;
 if(!q.read&&opl_io(opl_pair[0],data,q.size,0))return -1;
 valid=q.cdb[0]==0x12;
 if(q.cdb[1]==0x76){
  valid=sst_opl_submit_valid(&q,data);
  if(valid){opl_owner=opl_u32(q.cdb+2);opl_frames=(unsigned int)data[4]<<8|data[5];opl_submitted=1;}
 }else if(q.cdb[1]==0x77){
  valid=opl_submitted&&opl_owner==opl_u32(q.cdb+2)&&q.size==12+2*opl_frames;
 }
 if(!valid)return -1;
 if(opl_command(&q,data,&reply.status))reply.error=EIO;
 if(q.read&&!reply.error)reply.size=q.size;
 if(opl_io(opl_pair[0],&reply,sizeof(reply),1))return -1;
 if(reply.size&&opl_io(opl_pair[0],data,reply.size,1))return -1;
 return 0;
}
static void opl_end(void){
 if(opl_device>=0)close(opl_device);
 if(opl_pair[0]>=0)close(opl_pair[0]);
 if(opl_pair[1]>=0)close(opl_pair[1]);
}
#endif
