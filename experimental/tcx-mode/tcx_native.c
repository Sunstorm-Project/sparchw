#include "tcx_native.h"
int tcx_native_plan(const unsigned int original[9],unsigned int width,
                    unsigned int height,struct tcx_native_plan *out) {
 unsigned int i,hds,vds;
 if(!original||!out||width<320||width>=960||height<200||height>900||width%8)return -1;
 for(i=0;i<9;i++)if(original[i]>(i<5?0x1ffU:0x7ffU))return -1;
 /* Validate ordering before unsigned subtraction. */
 if(original[0]>=original[1]||original[1]>=original[2]||
    original[2]>=original[4]||original[3]>=original[4]||
    original[5]>=original[6]||original[6]>=original[7]||
    original[7]>=original[8])return -1;
 if(width/4>original[4]-original[2]||height>original[8]-original[7])return -1;
 hds=original[4]-width/4;vds=original[8]-height;
 /* Keep sync and the HSEDVS relationship unchanged; only active starts move. */
 if(hds<=original[1]||hds>=original[3]||vds<=original[6])return -1;
 for(i=0;i<9;i++)out->timing[i]=original[i];
 out->timing[2]=hds;out->timing[7]=vds;
 out->width=width;out->height=height;out->stride=width;
 return 0;
}
