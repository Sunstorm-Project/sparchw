#ifndef SST_TCX_PERIOD_TRACKER_H
#define SST_TCX_PERIOD_TRACKER_H
/* Track actual end->start edges; a small backward read mid-frame is not a wrap.
 * Reject long sampling gaps so missed multiple frames cannot mimic target rate. */
struct tcx_period_tracker {unsigned int last,reads,intervals;double previous_read,edge,sum;int have_edge;};
static int tcx_period_sample(struct tcx_period_tracker *p,unsigned int line,unsigned int maximum,double now,double expected){
 if(line>maximum)return -1;
 if(p->reads && now-p->previous_read>expected/4){p->have_edge=0;p->intervals=0;p->sum=0;}
 if(p->reads && p->last>maximum-64 && line<64){
  if(p->have_edge){double elapsed=now-p->edge;
   if(elapsed>=expected*.8&&elapsed<=expected*1.2){p->sum+=elapsed;p->intervals++;}
   else {p->intervals=0;p->sum=0;}
  }
  p->edge=now;p->have_edge=1;
 }
 p->last=line;p->previous_read=now;p->reads++;return 0;
}
#endif
