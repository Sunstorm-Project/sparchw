#include <assert.h>
#include <stdio.h>
#include "SDL_sparcfb_input_geometry.h"
int main(void){SparcFbInputGeometry g;
 /* Native game320; overlay640; back to native320 with stale viewport. */
 g=sparcfb_input_geometry(320,200,3,640,480,1,1,320,200);assert(g.w==320&&g.h==200&&g.scale==1);
 g=sparcfb_input_geometry(320,200,3,640,480,1,0,320,200);assert(g.w==640&&g.h==480&&g.scale==1);
 g=sparcfb_input_geometry(320,200,3,640,480,1,1,640,480);assert(g.w==640&&g.h==480&&g.scale==1);
 g=sparcfb_input_geometry(320,200,3,800,600,1,0,640,480);assert(g.w==800&&g.h==600);
 g=sparcfb_input_geometry(320,200,3,640,480,0,1,640,480);assert(g.w==320&&g.h==200&&g.scale==3);
 g=sparcfb_input_geometry(640,480,1,99999,99999,1,1,99999,99999);assert(g.w==640&&g.h==480);
 puts("PASS: native/overlay transitions, stale viewport, larger GUI and unchanged legacy scaling.");return 0;}
