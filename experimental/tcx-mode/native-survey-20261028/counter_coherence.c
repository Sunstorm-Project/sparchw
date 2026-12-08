/* Read-only existing reg9: bounded timestamp/counter coherence capture.
 * No framebuffer open, new map, clock access or write ioctl. */
#define main unused_native_main
#include "native_trial.c"
#undef main
struct sample {double before,after;unsigned int line;};
int main(void) {
 struct state s;struct sample *samples;unsigned int i,n=0,v;double start;FILE *out;int rc=1;
 s.fd=open(DEVICE,O_RDONLY);if(s.fd<0)return 1;
 if(existing(s.fd,9,&s.readbase))goto done;
 for(i=0;i<9;i++)if(readword(&s,offs[i],&v)||v!=expected[i])goto done;
 samples=malloc(sizeof(*samples)*12000);if(!samples)goto done;
 start=usec();
 while(n<12000 && usec()-start<500000) {
  samples[n].before=usec();
  if(readword(&s,0x9c,&samples[n].line))goto free_samples;
  samples[n].after=usec();n++;
 }
 for(i=0;i<9;i++)if(readword(&s,offs[i],&v)||v!=expected[i])goto free_samples;
 out=fopen("/tmp/tcx-counter-coherence.csv","w");if(!out)goto free_samples;
 fputs("before_us,after_us,line\n",out);
 for(i=0;i<n;i++)fprintf(out,"%.0f,%.0f,%u\n",samples[i].before-start,samples[i].after-start,samples[i].line);
 if(fclose(out))goto free_samples;
 printf("READONLY counter samples=%u timings_unchanged=yes\n",n);rc=0;
free_samples:
 free(samples);
done:
 close(s.fd);return rc;
}
