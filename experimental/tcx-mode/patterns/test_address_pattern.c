#include "address_pattern.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
int main(void) {
 const unsigned int modes[][2]={{320,200},{640,400},{640,480},{800,600},{1024,768},{1152,900}};
 unsigned int i,y,n,w,h;size_t size;unsigned char *p;
 for(i=0;i<sizeof(modes)/sizeof(modes[0]);i++) {
  w=modes[i][0];h=modes[i][1];size=(size_t)w*h;p=malloc(size+2);assert(p);
  memset(p,0x5a,size+2);
  assert(tcx_address_pattern(p+1,size,w,h,w)==0);
  assert(p[0]==0x5a&&p[size+1]==0x5a);
  for(y=4;y<h-4;y++){assert(tcx_decode_row(p+1+(size_t)y*w,&n)==0);assert(n==y);}
  /* A wrong row stride must not be silently decoded as the expected row. */
  assert(tcx_decode_row(p+1+4*w+8,&n)<0||n!=4);
  p[1+4*w+20]^=255;assert(tcx_decode_row(p+1+4*w,&n)<0);
  free(p);
 }
 p=malloc(64000);assert(p);memset(p,0x5a,64000);
 assert(tcx_address_pattern(p,64000,320,201,320)<0);assert(p[0]==0x5a);
 assert(tcx_address_pattern(p,64000,321,200,321)<0);assert(p[0]==0x5a);
 free(p);puts("PASS: row IDs/inverse tags decode across six modes; corrupt/misaligned tags rejected; capacity guards intact. No hardware accessed.");return 0;
}
