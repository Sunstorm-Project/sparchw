#ifndef SST_TCX_MODE_POLICY_H
#define SST_TCX_MODE_POLICY_H
/* Fixed modes only. Small games use the existing 320x480 canvas with
 * black bars; 320x200/240 are logical sizes, never physical timings. */
struct tcx_mode {unsigned int w,h,fs;double period;unsigned int timing[9];};
static const struct tcx_mode tcx_modes[]={
 {640,480,1,13343.445,{3,19,49,197,209,0,3,19,499}},
 {800,600,2,16554.151,{9,41,63,241,263,0,4,27,627}},
 {1024,768,4,16670.879,{3,35,75,303,331,1,7,36,804}},
 {1152,900,10,15150.364,{5,21,93,371,381,1,9,36,936}},
 {320,480,1,16689.033,{1,13,19,89,99,9,11,44,524}}
};
static int tcx_choose_mode(unsigned int w,unsigned int h){unsigned int i;
 if(!w||!h)return -1;
 if(w<=320&&h<=480)return 4;
 for(i=0;i<4;i++)if(w<=tcx_modes[i].w&&h<=tcx_modes[i].h)return (int)i;
 return -1;
}
#endif
