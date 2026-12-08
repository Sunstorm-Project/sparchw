#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "../tcx-runtime/period_tracker.h"
static void simulate(double actual,double expected,int jitter,int must_accept){struct tcx_period_tracker p;unsigned int i;double now;memset(&p,0,sizeof(p));
 for(i=0;i<30000;i++){
  unsigned int line;now=i*20.0;line=(unsigned int)(fmod(now,actual)*500/actual);
  if(jitter && i%29==0 && line>8 && line<420)line-=3;
  assert(!tcx_period_sample(&p,line,499,now,expected));
 }
 if(must_accept){assert(p.intervals>=7);assert(fabs(p.sum/p.intervals-actual)<25);}
 else assert(p.intervals<7);
}
int main(void){struct tcx_period_tracker p;memset(&p,0,sizeof(p));
 simulate(13343,13343,0,1);simulate(13343,13343,1,1);
 simulate(6671.5,13343,1,0);simulate(4447.67,13343,1,0);simulate(16670,13343,0,0);
 assert(!tcx_period_sample(&p,490,499,0,13343));assert(!tcx_period_sample(&p,10,499,13343,13343));assert(p.intervals==0&&p.have_edge==1);
 assert(tcx_period_sample(&p,500,499,13363,13343)<0);
 puts("PASS: mid-frame read jitter tolerated; wrong/double/triple rates, read gaps and counter overflow rejected.");return 0;
}
