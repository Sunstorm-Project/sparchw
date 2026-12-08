#include <assert.h>
#include <stdio.h>
#include "../tcx-runtime/mode_policy.h"
int main(void){
 assert(tcx_choose_mode(320,200)==4);assert(tcx_choose_mode(320,240)==4);
 assert(tcx_choose_mode(640,400)==0);assert(tcx_choose_mode(640,480)==0);
 assert(tcx_choose_mode(800,600)==1);assert(tcx_choose_mode(640,600)==1);
 assert(tcx_choose_mode(1024,768)==2);assert(tcx_choose_mode(1152,900)==3);
 assert(tcx_choose_mode(0,200)==-1);assert(tcx_choose_mode(1280,1024)==-1);
 assert(tcx_modes[0].timing[4]==209&&tcx_modes[0].timing[8]==499);
 assert(tcx_choose_mode(320,480)==4);
 assert(tcx_modes[4].w==320&&tcx_modes[4].h==480);
 puts("PASS: 320x480 game canvas, native 640/800/1024 selection, bounds.");return 0;
}
