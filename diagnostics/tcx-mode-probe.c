#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include "../tcx_mode_client.h"
int main(int argc,char **argv){int w,h;unsigned int sizes[][2]={{640,480},{800,600},{1024,768},{320,200}};unsigned int i;
 for(i=0;i<4;i++){
  if(sst_tcx_request_mode(sizes[i][0],sizes[i][1],&w,&h))return 1;
  printf("requested %ux%u actual %dx%d\n",sizes[i][0],sizes[i][1],w,h);fflush(stdout);
 }
 if(argc>1&&!strcmp(argv[1],"--crash"))raise(SIGKILL);
 return 0;
}
