#include "address_pattern.h"
#include <string.h>
static unsigned int parity(unsigned int y) {
 unsigned int p=0;while(y){p^=y&1U;y>>=1;}return p;
}
static unsigned char tag(unsigned int y,unsigned int cell) {
 unsigned int bit;
 if(cell==0||cell==14)bit=1;
 else if(cell==1||cell==15)bit=0;
 else if(cell<=11)bit=(y>>(11-cell))&1U;
 else if(cell==12)bit=parity(y);
 else bit=parity(y)^1U;
 return bit?255:0;
}
int tcx_address_pattern(unsigned char *dst,size_t capacity,unsigned int width,
                        unsigned int height,unsigned int stride) {
 unsigned int x,y;unsigned char value;
 if(!dst||width<320||width>1152||width%8||height<200||height>900||
    stride<width||stride>4096||(size_t)stride*height>capacity)return -1;
 memset(dst,0,capacity);
 for(y=0;y<height;y++)for(x=0;x<width;x++) {
  if(x<128)value=tag(y,x/8);
  else if(x<256)value=(unsigned char)(tag(y,(x-128)/8)^255);
  else value=((x/32+y/32)&1U)?255:0;
  if(x<4||x>=width-4||y<4||y>=height-4)value=255;
  dst[(size_t)y*stride+x]=value;
 }
 return 0;
}
int tcx_decode_row(const unsigned char *row,unsigned int *number) {
 unsigned int cell,y=0;unsigned char v;
 if(!row||!number)return -1;
 for(cell=0;cell<16;cell++) {
  v=row[cell*8+4];if(v!=0&&v!=255)return -1;
  if(row[128+cell*8+4]!=(unsigned char)(v^255))return -1;
  if(cell>=2&&cell<=11)y=(y<<1)|(v==255);
 }
 for(cell=0;cell<16;cell++)if(row[cell*8+4]!=tag(y,cell))return -1;
 *number=y;return 0;
}
