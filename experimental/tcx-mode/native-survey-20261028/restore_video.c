#define main unused_native_main
#include "native_trial.c"
#undef main
int main(void) {
 struct state s;struct req r;unsigned int before,after;
 s.fd=open(DEVICE,O_RDONLY);if(s.fd<0)return 1;
 if(existing(s.fd,9,&s.readbase)||readword(&s,0x818,&before)){close(s.fd);return 1;}
 r.address=s.readbase+0x818;r.value=before&~0x700U;
 if(ioctl(s.fd,WRITE32,&r)||readword(&s,0x818,&after)){close(s.fd);return 1;}
 printf("video_and_polarity_cleanup before=0x%08x after=0x%08x video_off=%s\n",before,after,(after&0x400U)?"NO":"YES");
 close(s.fd);return (after&0x400U)?1:0;
}
