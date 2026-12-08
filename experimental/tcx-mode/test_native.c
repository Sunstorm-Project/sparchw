#include "tcx_native.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
 const unsigned int baseline[9]={5,0x15,0x5d,0x173,0x17d,1,9,0x24,0x3a8};
 const unsigned int sizes[][2]={{320,200},{320,240},{640,400},{640,480},{800,600}};
 struct tcx_native_plan p;unsigned int i,j,bad[9];
 for(i=0;i<sizeof(sizes)/sizeof(sizes[0]);i++) {
  assert(tcx_native_plan(baseline,sizes[i][0],sizes[i][1],&p)==0);
  assert((p.timing[4]-p.timing[2])*4==p.width);
  assert(p.timing[8]-p.timing[7]==p.height);
  for(j=0;j<9;j++)if(j!=2&&j!=7)assert(p.timing[j]==baseline[j]);
  printf("native %ux%u: HDS=0x%x VDS=0x%x stride=%u (offline only)\n",p.width,p.height,p.timing[2],p.timing[7],p.stride);
 }
 assert(tcx_native_plan(baseline,960,600,&p)<0);
 assert(tcx_native_plan(baseline,321,200,&p)<0);
 assert(tcx_native_plan(baseline,640,901,&p)<0);
 for(i=0;i<9;i++)bad[i]=baseline[i];bad[4]=1;
 assert(tcx_native_plan(bad,640,480,&p)<0);
 puts("PASS: native dimensions, unchanged scan totals/sync, invalid inputs rejected.");return 0;
}
