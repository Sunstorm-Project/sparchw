/* One-process recovery for measured SDL window1528, not a deployable utility. */
#define __EXTENSIONS__ 1
#define _FILE_OFFSET_BITS 64
#include <sys/types.h>
#include <sys/time.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
int main(int argc,char **argv){char path[64];unsigned int dims[2],valid=0;int fd,i;
 if(argc!=2||atoi(argv[1])!=1528)return 2;
 snprintf(path,sizeof(path),"/proc/%d/as",atoi(argv[1]));fd=open(path,O_RDWR);if(fd<0)return 1;
 if(pread(fd,dims,8,(off_t)0x01c27278)!=8||dims[0]!=640||dims[1]!=480)return 1;
 if(pread(fd,dims,8,(off_t)0xef5845c4UL)!=8||dims[0]!=480||dims[1]!=640)return 1;
 if(pread(fd,dims,8,(off_t)0x01c27338)!=8||dims[0]!=320||dims[1]!=200)return 1;
 if(pread(fd,&valid,4,(off_t)0x01c272d4)!=4||valid!=1)return 1;
 valid=0;if(pwrite(fd,&valid,4,(off_t)0x01c272d4)!=4)return 1;
 for(i=0;i<60;i++){struct timeval t;t.tv_sec=0;t.tv_usec=50000;select(0,0,0,0,&t);
  if(pread(fd,dims,8,(off_t)0x01c27338)!=8)return 1;
  if(dims[0]==640&&dims[1]==480){close(fd);puts("Live SDL GUI buffer recreated at640x480; game preserved.");return 0;}
 }
 close(fd);puts("Surface invalidated; redraw pending.");return 1;
}
