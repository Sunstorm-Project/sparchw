/* Read-only comparison of displayed bytes; no device/register operations. */
static int pattern_integrity(const volatile unsigned char *fb,unsigned int size,
                             unsigned int width,unsigned int height) {
 unsigned char *want;unsigned int i,changed=0,first=0,last=0,rows=0,y,bad;
 want=malloc(size);if(!want)return -1;
 if(tcx_address_pattern(want,size,width,height,width)){free(want);return -1;}
 for(i=0;i<size;i++)if(fb[i]!=want[i]){if(!changed)first=i;last=i;changed++;}
 for(y=0;y<height;y++){
  bad=0;for(i=0;i<width;i++)if(fb[y*width+i]!=want[y*width+i]){bad=1;break;}
  rows+=bad;
 }
 printf("end_pattern_integrity width=%u height=%u changed_bytes=%u changed_active_rows=%u first_offset=%u last_offset=%u\n",width,height,changed,rows,first,last);
 fflush(stdout);free(want);return changed?1:0;
}
