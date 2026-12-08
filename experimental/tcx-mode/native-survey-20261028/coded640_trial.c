/* PROPOSED visible trial. Explicitly coordinated, no Xsun/game running.
 * Opens framebuffer (driver changes hardware), snapshots 1MiB VRAM, then
 * child owns restoration. Programs slot1 to N172/divide4, restores original ROM slot1 and FS10; no palette, strapping or control-plane access.
 */
#define TCX_CLOCK_TRIAL_TEST
#include "clock640.c"
#include <sys/mman.h>
#include "address_pattern.h"
#include "pattern_integrity.h"
#ifndef TCX_ROM_ORDER_TEST
#include <sys/fbio.h>
#endif
static int misc_write(struct state *s,unsigned int value) {
 struct req r;unsigned int before,after;
 if(readword(s,0x818,&before))return -1;
 r.address=s->readbase+0x818;
 r.value=(before&~0x0f000400U)|(value&0x0f000400U);
 if(ioctl(s->fd,WRITE32,&r)||readword(s,0x818,&after))return -1;
 return (after&0x0f000400U)!=(value&0x0f000400U)?-1:0;
}
static int visible_restore(struct state *s,int fbfd,void *fb,void *saved,
                           unsigned int size,unsigned int misc) {
 int failed=0;
 if(misc_write(s,misc&~0x400U))failed=1;
 memcpy(fb,saved,size);
 if(memcmp(fb,saved,size))failed=1;
 if(munmap(fb,size))failed=1;
 /* Closing the last framebuffer descriptor invokes driver cleanup. Restore
  * timing/misc AFTER that cleanup, using the still-open helper descriptor. */
 if(close(fbfd))failed=1;
 if(misc_write(s,misc))failed=1;
 if(restore_clock_trial(s))failed=1;
 return failed?-1:0;
}
static int apply_rom_order(struct state *s) {
 unsigned int i;
 for(i=0;i<9;i++)if(writeword(s,offs[order[i]],mode640[order[i]]))return -1;
 return select_slot(s,1);
}
#ifndef TCX_ROM_ORDER_TEST
int main(int argc,char **argv) {
 struct state s;struct fbtype fbt;unsigned int misc=0,v,i,x,y;
 struct mapreq map;
 unsigned int size=0;int fbfd=-1,p[2],status=0,rc=1,sync_active=0;pid_t child;
 void *fb=MAP_FAILED,*saved=0;fd_set r;struct timeval timeout;char c;
 if(argc!=2||(strcmp(argv[1],"--sync-on-coded")&&strcmp(argv[1],"--sync-off-coded"))) {
  puts("No hardware opened. Coded sync-state comparison requires coordination.");return 2;
 }
 sync_active=strcmp(argv[1],"--sync-on-coded")==0;
 s.fd=open(DEVICE,O_RDONLY);if(s.fd<0)return 1;
 if(existing(s.fd,9,&s.readbase)||existing(s.fd,7,&s.writebase))goto done;
 for(i=0;i<9;i++)if(readword(&s,offs[i],&v)||v!=expected[i])goto done;
 if(readword(&s,0x818,&misc)||(misc&0x0f000400U)!=0x03000000U)goto done;
 map.reg_set=12;map.address=0;map.size=0;
 if(ioctl(s.fd,MAP_TCX,&map)||map.address<0xf0000000U||map.address>0xfffff000U||(map.address&0xfffU))goto done;
 clockbase=map.address;
 fbfd=open("/dev/fb",O_RDWR);if(fbfd<0)goto done;
 if(ioctl(fbfd,FBIOGTYPE,&fbt)||fbt.fb_width!=1152||fbt.fb_height!=900||
    fbt.fb_depth!=8||fbt.fb_size!=1048576)goto cleanup;
 size=(unsigned int)fbt.fb_size;
 fb=mmap(0,size,PROT_READ|PROT_WRITE,MAP_SHARED,fbfd,0);
 if(fb==MAP_FAILED)goto cleanup;
 saved=malloc(size);if(!saved)goto cleanup;
 memcpy(saved,fb,size);
 if(pipe(p))goto cleanup;
 child=fork();if(child<0){close(p[0]);close(p[1]);goto cleanup;}
 if(child==0) {
  int n,failed;
  close(p[1]);signal(SIGINT,SIG_IGN);signal(SIGTERM,SIG_IGN);signal(SIGHUP,SIG_IGN);
  FD_ZERO(&r);FD_SET(p[0],&r);timeout.tv_sec=210;timeout.tv_usec=0;
  n=select(p[0]+1,&r,0,0,&timeout);
  if(n>0 && read(p[0],&c,1)==1 && c=='D')
   (void)pattern_integrity((const volatile unsigned char *)fb,size,640,480);
  failed=visible_restore(&s,fbfd,fb,saved,size,misc);
  close(p[0]);free(saved);close(s.fd);_exit(failed?1:0);
 }
 close(p[0]);close(fbfd);fbfd=-1;
 /* Child retains final framebuffer descriptor until restoration. */
 if(misc_write(&s,sync_active?(misc&~0x0f000400U):(misc&~0x400U))||apply_rom_order(&s))goto finish;
 for(i=0;i<9;i++)if(readword(&s,offs[i],&v)||v!=mode640[i])goto finish;
 timeout.tv_sec=0;timeout.tv_usec=50000;(void)select(0,0,0,0,&timeout);
 if(measure(&s,mode640[8],13343.44541465452,"visible640_timing"))goto finish;
 if(tcx_address_pattern((unsigned char *)fb,size,640,480,640))goto finish;
 for(y=4;y<476;y++) {
  unsigned char row[256];unsigned int decoded;
  for(x=0;x<256;x++)row[x]=((volatile unsigned char *)fb)[y*640+x];
  if(tcx_decode_row(row,&decoded)||decoded!=y)goto finish;
 }
 printf("coded_source_rows_verified=472 sync_active_during_switch=%d\n",sync_active);fflush(stdout);
 if(munmap(fb,size))goto finish;
 fb=MAP_FAILED;
 if(misc_write(&s,(misc&~0x0f000400U)|0x400U))goto finish;
 puts("VISIBLE CODED ROWS: 640x480 stride640, redundant source-row IDs at left; restoration after180seconds.");fflush(stdout);
 timeout.tv_sec=180;timeout.tv_usec=0;(void)select(0,0,0,0,&timeout);rc=0;
finish:
 if(fb!=MAP_FAILED){munmap(fb,size);fb=MAP_FAILED;}
 if(rc==0){c='D';(void)write(p[1],&c,1);}
 close(p[1]);while(waitpid(child,&status,0)<0)if(errno!=EINTR){rc=1;break;}
 if(!WIFEXITED(status)||WEXITSTATUS(status))rc=1;
 for(i=0;i<9;i++)if(readword(&s,offs[i],&v)||v!=expected[i])rc=1;
 if(readword(&s,0x818,&v)||(v&0x0f000400U)!=(misc&0x0f000400U))rc=1;
 if(measure(&s,expected[8],15150.364,"visible640_restored"))rc=1;
 printf("visible_trial=%s\n",rc?"FAILED_CHECK_RESTORATION":"RESTORED");
 goto done;
cleanup:
 /* Before watchdog exists, close driver first, then restore captured state.
  * No test pattern/timing writes have occurred in these failure paths. */
 if(fb!=MAP_FAILED){munmap(fb,size);fb=MAP_FAILED;}
 if(fbfd>=0){close(fbfd);fbfd=-1;}
 {int bad=0;if(restore(&s))bad=1;if(select_slot(&s,10))bad=1;
  if(misc_write(&s,misc))bad=1;
  if(bad)fputs("Setup cleanup failed.\n",stderr);}
done:
 if(fb!=MAP_FAILED)munmap(fb,size);
 free(saved);close(s.fd);return rc;
}

#endif
