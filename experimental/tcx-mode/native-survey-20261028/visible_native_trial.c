/* PROPOSED visible trial. Explicitly coordinated, no Xsun/game running.
 * Opens framebuffer (driver changes hardware), snapshots 1MiB VRAM, then
 * child owns restoration. No palette, clock, strapping, control-plane access.
 */
#define main unused_blanked_trial_main
#include "native_trial.c"
#undef main
#include <sys/mman.h>
#include <sys/fbio.h>
static int misc_write(struct state *s,unsigned int value) {
 struct req r;r.address=s->writebase+0x98;r.value=value;
 return ioctl(s->fd,WRITE32,&r);
}
static int visible_restore(struct state *s,int fbfd,void *fb,void *saved,
                           unsigned int size,unsigned int misc) {
 int failed=0;
 if(misc_write(s,misc&~0x400U))failed=1;
 memcpy(fb,saved,size);
 /* Closing the last framebuffer descriptor invokes driver cleanup. Restore
  * timing/misc AFTER that cleanup, using the still-open helper descriptor. */
 if(close(fbfd))failed=1;
 if(restore(s))failed=1;
 if(misc_write(s,misc))failed=1;
 return failed?-1:0;
}
int main(int argc,char **argv) {
 struct state s;struct fbtype fbt;unsigned int misc=0,v,i,x,y;
 unsigned int size=0;int fbfd=-1,p[2],status,rc=1;pid_t child;
 void *fb=MAP_FAILED,*saved=0;fd_set r;struct timeval timeout;char c;
 if(argc!=2||strcmp(argv[1],"--show-320x200")) {
  puts("No hardware opened. Visible test requires coordination; --show-320x200.");return 2;
 }
 s.fd=open(DEVICE,O_RDONLY);if(s.fd<0)return 1;
 if(existing(s.fd,9,&s.readbase)||existing(s.fd,7,&s.writebase))goto done;
 for(i=0;i<9;i++)if(readword(&s,offs[i],&v)||v!=expected[i])goto done;
 if(readword(&s,0x818,&misc)||(misc&0x400U)||!(misc&0x80U))goto done;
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
  if(n>0)(void)read(p[0],&c,1);
  failed=visible_restore(&s,fbfd,fb,saved,size,misc);
  close(p[0]);munmap(fb,size);free(saved);close(s.fd);_exit(failed?1:0);
 }
 close(p[0]);close(fbfd);fbfd=-1;
 /* Child retains final framebuffer descriptor until restoration. */
 if(misc_write(&s,misc&~0x400U)||shiftblank(&s))goto finish;
 memset(fb,0,size);
 for(y=0;y<200;y++)for(x=0;x<320;x++) {
  unsigned char color=(x<2||x>=318||y<2||y>=198)?255:
       ((x/16+y/16)%2?255:0);
  ((unsigned char *)fb)[y*320+x]=color;
 }
 if(misc_write(&s,misc|0x400U))goto finish;
 puts("VISIBLE: 320x200 at stride320, 16px checkerboard and 2px border; automatic restoration after180seconds.");fflush(stdout);
 timeout.tv_sec=180;timeout.tv_usec=0;(void)select(0,0,0,0,&timeout);rc=0;
finish:
 close(p[1]);while(waitpid(child,&status,0)<0)if(errno!=EINTR){rc=1;break;}
 if(!WIFEXITED(status)||WEXITSTATUS(status))rc=1;
 for(i=0;i<9;i++)if(readword(&s,offs[i],&v)||v!=expected[i])rc=1;
 printf("visible_trial=%s\n",rc?"FAILED_CHECK_RESTORATION":"RESTORED");
 goto done;
cleanup:
 /* Before watchdog exists, close driver first, then restore captured state.
  * No test pattern/timing writes have occurred in these failure paths. */
 if(fbfd>=0){close(fbfd);fbfd=-1;}
 if(restore(&s)||misc_write(&s,misc))fputs("Setup cleanup failed.\n",stderr);
done:
 if(fb!=MAP_FAILED)munmap(fb,size);
 free(saved);close(s.fd);return rc;
}
