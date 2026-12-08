/* One-process recovery for this exact deployed SDL build. Not a general patch. */
#define __EXTENSIONS__ 1
#define _FILE_OFFSET_BITS 64
#include <sys/types.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
int main(int argc,char **argv){char path[64];unsigned int window[2],old[2],now[2],wanted[2]={480,640};int fd;
 if(argc!=2||atoi(argv[1])!=1528)return 2;
 snprintf(path,sizeof(path),"/proc/%d/as",atoi(argv[1]));fd=open(path,O_RDWR);if(fd<0)return 1;
 if(pread(fd,window,8,(off_t)0x01c27278)!=8||window[0]!=640||window[1]!=480)return 1;
 if(pread(fd,old,8,(off_t)0xef5845c4UL)!=8||old[0]!=200||old[1]!=320)return 1;
 if(pwrite(fd,wanted,8,(off_t)0xef5845c4UL)!=8)return 1;
 if(pread(fd,now,8,(off_t)0xef5845c4UL)!=8||now[0]!=480||now[1]!=640)return 1;
 close(fd);printf("Recovered live overlay input: %ux%u -> %ux%u; window verified640x480.\n",old[1],old[0],now[1],now[0]);return 0;
}
