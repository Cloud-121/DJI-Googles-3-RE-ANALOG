/* host test: raw float path vs int8 on-radio path (hook s2_fm_disc.h integer discriminator + fm_cvbs_process_bb8) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "fm_cvbs_demod_fix9.h"
#include "s2_fm_disc.h"
int main(int argc,char**argv){
  for(int a=1;a<argc;a++){
    FILE*f=fopen(argv[a],"rb"); if(!f)return 1; fseek(f,0,SEEK_END); long nb=ftell(f); fseek(f,0,SEEK_SET);
    int16_t*s=malloc(nb); if(fread(s,1,nb,f)!=(size_t)nb)return 1; fclose(f);
    uint32_t np=nb/8, sk=getenv("SK")?atoi(getenv("SK")):0;
    uint32_t stride=np/4096; int64_t si[2]={0,0},sq[2]={0,0};
    for(uint32_t j=0;j<4096;j++){uint32_t i=j*stride; for(int u=0;u<2;u++){si[u]+=s[4*i+2*u];sq[u]+=s[4*i+2*u+1];}}
    double e[2]={0,0}; int32_t mi[2],mq[2];
    for(int u=0;u<2;u++){mi[u]=si[u]/4096;mq[u]=sq[u]/4096;}
    for(uint32_t j=0;j<4096;j++){uint32_t i=j*stride; for(int u=0;u<2;u++){double di=s[4*i+2*u]-mi[u],dq=s[4*i+2*u+1]-mq[u];e[u]+=di*di+dq*dq;}}
    int slot=e[1]>e[0]; double rms=sqrt(e[slot]*100.0/4096);
    /* scale: int16 samples can be large; scale down like the hook would see them (same units) */
    fm_cvbs_demod_t *d1=calloc(1,sizeof*d1),*d2=calloc(1,sizeof*d2);
    fm_cvbs_init(d1,15360000u,1); fm_cvbs_init(d2,15360000u,1);
    fm_cvbs_discontinuity(d1); fm_cvbs_discontinuity(d2);
    uint32_t h1=d1->hsync_count,h2=d2->hsync_count;
    int f1=0; uint32_t g1=0,g2=0;
    int8_t*bb=malloc(np); int32_t pi=0,pq=0; double se=0,sxy=0,sxx=0,syy=0,sx=0,sy=0; uint32_t n=0;
    for(uint32_t k=0;k<np-sk;k++){
      const int16_t*p=s+4*(sk+k)+2*slot; int32_t ci=p[0]-mi[slot],cq=p[1]-mq[slot];
      bb[k]= k? fmd_atan2_q6(pi*cq-pq*ci,pi*ci+pq*cq):0; pi=ci;pq=cq;
      double ref=atan2((double)pi*0+0,1); (void)ref;
    }
    int f2=0;
    for(int r=0;r<4;r++){
      fm_cvbs_discontinuity(d1); fm_cvbs_discontinuity(d2); uint32_t a=d1->hsync_count,b=d2->hsync_count;
      f1+=fm_cvbs_process_i16_strided(d1,s+4*sk+2*slot,np-sk,4,mi[slot],mq[slot]);
      f2+=fm_cvbs_process_bb8(d2,bb,np-sk); g1=d1->hsync_count-a; g2=d2->hsync_count-b; fprintf(stderr," rep%d gain raw=%u radio=%u fields %d/%d\n",r,g1,g2,f1,f2); }
    /* float reference vs int8 */
    pi=0;pq=0;
    for(uint32_t k=0;k<np-sk;k++){
      const int16_t*p=s+4*(sk+k)+2*slot; int32_t ci=p[0]-mi[slot],cq=p[1]-mq[slot];
      if(k){ double x=atan2((double)(pi*cq-pq*ci),(double)(pi*ci+pq*cq)), y=bb[k]/64.0; double dd=x-y; se+=dd*dd; sx+=x;sy+=y;sxy+=x*y;sxx+=x*x;syy+=y*y;n++; }
      pi=ci;pq=cq;}
    double cov=sxy/n-(sx/n)*(sy/n), vx=sxx/n-(sx/n)*(sx/n), vy=syy/n-(sy/n)*(sy/n);
    printf("%s slot=%d rms_x10=%.0f | raw: fields=%d hsync_gain=%u | radio-sim: fields=%d hsync_gain=%u | bb corr=%.4f rmserr=%.4f rad\n",
      argv[a],slot,rms,f1,g1,f2,g2,cov/sqrt(vx*vy),sqrt(se/n)); (void)h2;
    free(s);free(bb);free(d1);free(d2);
  }
}
