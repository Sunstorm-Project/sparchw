#define main unused_native_main
#include "native_trial.c"
#undef main
int main(void) {
 int fd;struct mapreq r;
 fd=open(DEVICE,O_RDONLY);if(fd<0)return 1;
 r.reg_set=12;r.address=0;r.size=0;
 if(ioctl(fd,EXISTING_KVA,&r)){close(fd);return 1;}
 printf("existing_driver_reg12_kva=0x%08x (metadata only, no register access)\n",r.address);
 close(fd);return 0;
}
