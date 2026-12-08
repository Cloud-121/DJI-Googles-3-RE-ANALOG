#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fm_cvbs_demod_fix.h"
/* usage: vs dump slot: prints sample index (approx, 16-sample resolution) of each V-sync detection of a fresh-window decode (daemon style) */
int main(int argc,char**argv){
 FILE*f=fopen(argv[1],"rb"); fseek(f,0,2); long nb=ftell(f); fseek(f,0,0); int16_t*s=malloc(nb); if(fread(s,1,nb,f)!=nb)return 1;
 uint32_t np=nb/8; double e[2]={0,0}; int64_t si[2]={0},sq[2]={0}; uint32_t st=np/4096;
 for(uint32_t j=0;j<4096;j++){uint32_t i=j*st; for(int u=0;u<2;u++){si[u]+=s[4*i+2*u];sq[u]+=s[4*i+2*u+1];}}
 for(uint32_t j=0;j<4096;j++){uint32_t i=j*st; for(int u=0;u<2;u++){double a=s[4*i+2*u]-si[u]/4096.0,b=s[4*i+2*u+1]-sq[u]/4096.0;e[u]+=a*a+b*b;}}
 int u=e[1]>e[0]; int mi=si[u]/4096,mq=sq[u]/4096;
 fm_cvbs_demod_t*d=calloc(1,sizeof*d); fm_cvbs_init(d,15360000u,1);
 int nrep=argc>2?atoi(argv[2]):2;
 for(int r=0;r<nrep;r++){ fm_cvbs_discontinuity(d); uint32_t v0=d->vsync_count,h0=d->hsync_count; printf("%s win%d:",argv[1]+strlen(argv[1])-10,r);
  for(uint32_t p=0;p<np;p+=16){ uint32_t pv=d->vsync_count; fm_cvbs_process_i16_strided(d,s+4*p+2*u,np-p<16?np-p:16,4,mi,mq); if(d->vsync_count!=pv) printf(" V@%u(%.2fms)",p,p/15360.0);}
  printf("  h+%u\n",d->hsync_count-h0);}
}
