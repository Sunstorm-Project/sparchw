#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <string.h>
#include "address_pattern.h"
#include "pattern_integrity.h"
int main(void){
 unsigned int n=1048576;unsigned char *p=malloc(n);assert(p);
 assert(tcx_address_pattern(p,n,1152,900,1152)==0);
 assert(pattern_integrity(p,n,1152,900)==0);
 p[1152*800+70]^=255;
 assert(pattern_integrity(p,n,1152,900)==1);
 assert(tcx_address_pattern(p,n,1024,768,1024)==0);
 assert(pattern_integrity(p,n,1024,768)==0);
 /* A console scroll at the original geometry touches many native rows. */
 memmove(p,p+1152,n-1152);
 assert(pattern_integrity(p,n,1024,768)==1);
 assert(tcx_address_pattern(p,n,1024,768,1024)==0);
 p[n-1]=255;assert(pattern_integrity(p,n,1024,768)==1);
 free(p);puts("PASS: clean, console-like edits, original-stride scroll and tail damage detected.");return 0;
}
