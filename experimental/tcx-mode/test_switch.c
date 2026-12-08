#include <stdio.h>
#include <string.h>
#include "tcx_switch.h"
#include "rom_modes.h"
struct mock {
 unsigned int timing[9],misc,fs;
 unsigned int writes,fail_at;
 int invalid;
};
static int read32(void *p,unsigned long a,unsigned int *v) {
 struct mock *m=(struct mock *)p;unsigned int i;
 if(a==0x70004818UL){*v=m->misc;return 0;}
 for(i=0;i<9;i++)if(a==0x70004000UL+tcx_timing_offsets[i]){*v=m->timing[i];return 0;}
 m->invalid=1;return -1;
}
static int write32(void *p,unsigned long a,unsigned int v) {
 struct mock *m=(struct mock *)p;unsigned int i;
 m->writes++;
 if(m->fail_at && m->writes==m->fail_at)return -1;
 if(a==0x70000098UL){m->misc=v;return 0;}
 if(a==0x7000a000UL){if(v&0xf0ffffffU){m->invalid=1;return -1;}m->fs=v>>24;return 0;}
 for(i=0;i<9;i++)if(a==0x70000000UL+tcx_timing_offsets[i]){m->timing[i]=v;return 0;}
 m->invalid=1;return -1;
}
static int wait_ms(void *p,unsigned int v) {
 struct mock *m=(struct mock *)p;
 if(v<50){m->invalid=1;return -1;}return 0;
}
static void init(struct mock *m) {
 memset(m,0,sizeof(*m));memcpy(m->timing,rom_modes[13].timing,sizeof(m->timing));m->fs=rom_modes[13].fs;m->misc=0x480U;
}
static int restored(const struct mock *m) {
 return !m->invalid && m->misc==0x480U && m->fs==rom_modes[13].fs && memcmp(m->timing,rom_modes[13].timing,sizeof(m->timing))==0;
}
#define REQUIRE(x) do {if(!(x)){fprintf(stderr,"FAIL line %d\n",__LINE__);return 1;}}while(0)
int main(void) {
 struct mock m;struct tcx_io io;struct tcx_saved saved;struct tcx_target target;unsigned int f;size_t n;
 io.opaque=&m;io.read32=read32;io.write32=write32;io.wait_ms=wait_ms;
 init(&m);REQUIRE(tcx_capture(&io,m.fs,0,&saved)==-1);REQUIRE(m.writes==0);
 for(n=1;n<MODE_COUNT;n++) {
  init(&m);REQUIRE(tcx_capture(&io,m.fs,1,&saved)==0);
  memcpy(target.timing,rom_modes[n].timing,sizeof(target.timing));target.fs=rom_modes[n].fs;
  REQUIRE(tcx_apply(&io,&saved,&target)==0);REQUIRE(!m.invalid);
  REQUIRE(memcmp(m.timing,target.timing,sizeof(m.timing))==0);REQUIRE(m.fs==target.fs);
  REQUIRE(tcx_restore(&io,&saved)==0);REQUIRE(restored(&m));
 }
 memcpy(target.timing,rom_modes[1].timing,sizeof(target.timing));target.fs=rom_modes[1].fs;
 for(f=1;f<=12;f++) {
  init(&m);m.fail_at=f;REQUIRE(tcx_capture(&io,m.fs,1,&saved)==0);
  REQUIRE(tcx_apply(&io,&saved,&target)==-1);REQUIRE(restored(&m));
 }
 init(&m);REQUIRE(tcx_capture(&io,m.fs,1,&saved)==0);target.timing[0]=0x200;
 REQUIRE(tcx_apply(&io,&saved,&target)==-1);REQUIRE(m.writes==0);
 puts("PASS: 18 ROM mode transitions and explicit restore; automatic restore at all 12 forward-write failure points; unverified FS and invalid timing refused.");
 puts("Simulation only. No device was opened or physical clock tested.");return 0;
}
