#ifndef SIMHDR
#define SIMHDR "fm_cvbs_demod.h"
#endif
/* Offline sim: S3 bars_gen sequence -> harmonic -> radio LPF/resample 15.36M -> OpenDJI fm_cvbs_demod.
 * usage: sim key=val ...   (see parse below). Writes PPM + prints stats. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "bars_gen_sim.c"
#include SIMHDR
#include "il_gen.c"

static double gv(int argc, char **argv, const char *k, double d){
	size_t l=strlen(k);
	for(int i=1;i<argc;i++) if(!strncmp(argv[i],k,l)&&argv[i][l]=='=') return atof(argv[i]+l+1);
	return d;
}
static const char *gs(int argc, char **argv, const char *k, const char *d){
	size_t l=strlen(k);
	for(int i=1;i<argc;i++) if(!strncmp(argv[i],k,l)&&argv[i][l]=='=') return argv[i]+l+1;
	return d;
}
static uint32_t rng=12345;
static double rnd(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return (rng&0xffffff)/16777216.0;}
static double gauss(void){double a=rnd()+1e-9,b=rnd();return sqrt(-2*log(a))*cos(6.2831853*b);}

int main(int argc,char**argv){
	struct bars_cfg c; bars_cfg_default(&c);
	c.dev_pp_mhz=gv(argc,argv,"dev",c.dev_pp_mhz);
	c.harmonic=(int)gv(argc,argv,"harm",2);
	c.burst_ire=gv(argc,argv,"burst",c.burst_ire);
	c.line_us=gv(argc,argv,"line_us",c.line_us);
	c.amp=(int)gv(argc,argv,"amp",c.amp);
	c.edge_us=gv(argc,argv,"edge",c.edge_us);
	c.polarity=(int)gv(argc,argv,"pol",1);
	double gap_us=gv(argc,argv,"gap",0); int gapmode=(int)gv(argc,argv,"gapmode",0);
	int fields=(int)gv(argc,argv,"fields",6);
	double bw=gv(argc,argv,"bw",6.5), snr=gv(argc,argv,"snr",35), cfo=gv(argc,argv,"cfo_khz",0)*1e3;
	double fsr=gv(argc,argv,"fsr",15.36e6);
	double jit=gv(argc,argv,"jit",0);
	int color=(int)gv(argc,argv,"color",1); int noiseonly=(int)gv(argc,argv,"noise",0);
	int il=(int)gv(argc,argv,"il",0), junk=(int)gv(argc,argv,"junk",1), mark=(int)gv(argc,argv,"mark",1); double audio_dbc=gv(argc,argv,"audio_dbc",0), audio_mhz=gv(argc,argv,"audio_mhz",6.5);
	const char *pat=gs(argc,argv,"pat","0:129,1:2");   /* bank:loops list per field; 0 bars 1 vsync 2 eq */
	const char *out=gs(argc,argv,"out","out/x");
	const char *dump=gs(argc,argv,"dump","");
	static int16_t bi[5][16380], bq[5][16380]; struct bars_info in[5];
	int modes[5]={BARS_MODE_BARS,BARS_MODE_VSYNC,3,3,4};
	for(int b=0;b<5;b++){ struct bars_cfg cc=c; cc.mode=modes[b];
		if(bars_fill(&cc,bi[b],bq[b],16380,&in[b])){fprintf(stderr,"fill fail\n");return 1;} }
	size_t n=in[0].n; double fs=c.fs;
	/* sequence at 80 MS/s */
	int seg_b[64], seg_l[64], ns=0; { char *p=strdup(pat); for(char*t=strtok(p,",");t;t=strtok(NULL,",")){ seg_b[ns]=atoi(t); seg_l[ns]=atoi(strchr(t,':')+1); ns++; } }
	size_t fl=0; for(int s=0;s<ns;s++) fl+=seg_l[s]*n+(size_t)((gap_us+jit)*1e-6*fs);
	size_t tot=fl*fields+1000; float *zi=malloc(tot*4), *zq=malloc(tot*4); size_t pos=0;
	int16_t li=bi[0][0], lq=bq[0][0]; size_t lastb=0, lastk=0;
	for(int f=0;f<fields;f++) for(int s=0;s<ns;s++){
		size_t g=(size_t)((gap_us+jit*rnd())*1e-6*fs);
		for(size_t k=0;k<g;k++){ /* restart gap */
			if(gapmode==0){zi[pos]=li;zq[pos]=lq;}
			else if(gapmode==1){zi[pos]=0;zq[pos]=0;}
			else { size_t kk=(lastk+1+k)%n; zi[pos]=bi[lastb][kk]; zq[pos]=bq[lastb][kk]; }
			pos++; }
		int b=seg_b[s];
		for(size_t k=0;k<(size_t)seg_l[s]*n;k++){ size_t kk=k%n; zi[pos]=bi[b][kk]; zq[pos]=bq[b][kk]; pos++; }
		li=bi[b][n-1]; lq=bq[b][n-1]; lastb=b; lastk=n-1;
	}
	tot=pos;
	if(il){ il_prog=(il==2); /* il=2: steady 262-line fields. standard interlaced NTSC: fields = number of fields */
		double line_s=c.line_us*1e-6; size_t nt=(size_t)(fields*(il==2?262.0:262.5)*line_s*fs); if(nt>tot||1){ free(zi);free(zq); zi=malloc((nt+1000)*4); zq=malloc((nt+1000)*4);} 
		double ph=0, dev_bb=c.dev_pp_mhz*1e6/c.harmonic;
		for(size_t k=0;k<nt;k++){ double x=c.polarity*((il_ire(k/fs,line_s,c.burst_ire,junk,mark,c.edge_us,color>=0)-30.0)/140.0);
			zi[k]=c.amp*cos(ph); zq[k]=c.amp*sin(ph); ph+=6.283185307179586*dev_bb*x/fs; ph=fmod(ph,6.283185307179586); }
		tot=nt; }
	/* harmonic: z^h / amp^(h-1), then CFO */
	double A=c.amp; for(size_t k=0;k<tot;k++){
		double re=zi[k]/A, im=zq[k]/A, rr=re, ri=im;
		for(int h=1;h<c.harmonic;h++){ double t=rr*re-ri*im; ri=rr*im+ri*re; rr=t; }
		zi[k]=rr; zq[k]=ri; }
	if(cfo!=0){ double ph=0; for(size_t k=0;k<tot;k++){ double cs=cos(ph),sn=sin(ph); double a=zi[k],b=zq[k]; zi[k]=a*cs-b*sn; zq[k]=a*sn+b*cs; ph+=6.2831853*cfo/fs; } }
	if(audio_dbc<0){ double a=pow(10,audio_dbc/20); for(size_t k=0;k<tot;k++){ double p=6.283185307179586*audio_mhz*1e6*k/fs; zi[k]+=a*cos(p); zq[k]+=a*sin(p); } }
	/* LPF + resample */
	int H=300; double fc=bw*1e6/fs; static double hk[601]; double sum=0;
	for(int i=-H;i<=H;i++){ double x=i; double s=(i==0)?2*fc:sin(2*M_PI*fc*x)/(M_PI*x); double w=0.54+0.46*cos(M_PI*x/H); hk[i+H]=s*w; sum+=hk[i+H]; }
	for(int i=0;i<=2*H;i++) hk[i]/=sum;
	double ratio=fs/fsr; size_t no=(size_t)((tot-2*H-2)/ratio);
	int16_t *iq=malloc(no*4); double peak=0; double *oi=malloc(no*8),*oq=malloc(no*8); double e2=0;
	for(size_t m=0;m<no;m++){ long c0=(long)(m*ratio+0.5)+H; double ai=0,aq=0;
		for(int i=-H;i<=H;i++){ ai+=hk[i+H]*zi[c0+i]; aq+=hk[i+H]*zq[c0+i]; }
		oi[m]=ai; oq[m]=aq; e2+=ai*ai+aq*aq; }
	double rms=sqrt(e2/no), sc=3000.0/rms; double nsig=3000.0*pow(10,-snr/20)/sqrt(2)*1.0; (void)peak;
	for(size_t m=0;m<no;m++){ double a=oi[m]*sc+nsig*gauss(), b=oq[m]*sc+nsig*gauss(); if(noiseonly){a=2121*gauss();b=2121*gauss();} iq[2*m]=(int16_t)lrint(a); iq[2*m+1]=(int16_t)lrint(b); }
	if(dump[0]){ FILE*f=fopen(dump,"wb"); fwrite(iq,4,no,f); fclose(f); }
	/* demod, in 1-line chunks, log burst amp + colour state */
	fm_cvbs_demod_t *d=calloc(1,sizeof *d); fm_cvbs_init(d,(uint32_t)fsr,color);
	int fdone=0,lastfd=0; size_t chunk=(size_t)(fsr*63.5e-6); long nclr=0,nchunks=0,nin=0; double bsum=0; long bn=0;
	double capn=gv(argc,argv,"cap",0), capgap=gv(argc,argv,"capgap_ms",0); int dis=(int)gv(argc,argv,"disc",1); size_t nextcap=capn>0?(size_t)capn:(size_t)-1;
	for(size_t o=0;o+chunk<=no;o+=chunk){ if(o>=nextcap){ o+=(size_t)(capgap*1e-3*fsr*(0.3+1.4*rnd())); nextcap=o+(size_t)capn; if(dis) fm_cvbs_discontinuity(d); if(o+chunk>no)break; } fdone+=fm_cvbs_process_i16(d,iq+2*o,chunk);
		nchunks++; if(getenv("ROWS")&&fdone!=lastfd){ lastfd=fdone; int oh=d->out_h?d->out_h:240; int w0=-1,w1=-1,nb=0; for(int y=0;y<oh;y++){ int wh=1,bl=1; int xs[5]={60,200,330,450,560}; for(int q=0;q<5;q++){uint32_t p=d->fb[y*640+xs[q]]; int r=(p>>16)&255,g=(p>>8)&255,b=p&255; if(!(r>210&&g>210&&b>210))wh=0; if(r+g+b>30)bl=0;} if(wh){if(w0<0)w0=y;w1=y;} nb+=bl; } int fnb=-1; for(int y=0;y<oh&&fnb<0;y++){ int s=0; int xs2[5]={60,200,330,450,560}; for(int q=0;q<5;q++){uint32_t p=d->fb[y*640+xs2[q]]; s+=((p>>16)&255)+((p>>8)&255)+(p&255);} if(s>150)fnb=y; } if(getenv("REF")){ static unsigned char *rf=0; static int rh=0; if(!rf){ FILE*q=fopen(getenv("REF"),"rb"); char l[64]; int ww; fgets(l,64,q); fscanf(q,"%d %d\n255\n",&ww,&rh); rf=malloc(ww*rh*3); fread(rf,3,ww*rh,q); fclose(q);} int bad=0; for(int y=0;y<rh;y++){ int dmax=0; for(int q=0;q<5;q++){ int xs3[5]={60,200,330,450,560}; uint32_t p=d->fb[y*640+xs3[q]]; unsigned char*r=rf+(y*640+xs3[q])*3; int dd=abs(((p>>16)&255)-r[0])+abs(((p>>8)&255)-r[1])+abs((p&255)-r[2]); if(dd>dmax)dmax=dd; } if(dmax>60)bad++; } printf("REFDIFF field %d rows_differing=%d clr=%d\n",fdone,bad,d->color_locked); if(bad>100&&getenv("DUMPBAD")){char nm[80];snprintf(nm,80,"out/bad_%d.ppm",fdone);FILE*q=fopen(nm,"wb");fprintf(q,"P6\n640 240\n255\n");for(int i=0;i<640*240;i++){uint32_t p=d->fb[i];fputc(p>>16,q);fputc(p>>8,q);fputc(p,q);}fclose(q);} }
		printf("field %d: FL=%d white rows first=%d last=%d, black rows=%d firstnonblack=%d V=%u\n",fdone,d->field_lines,w0,w1,nb,fnb,d->vsync_count); } if(getenv("DBG")&&nchunks>=(long)gv(argc,argv,"d0",250)&&nchunks<(long)gv(argc,argv,"d1",275))printf("ch%ld H=%u V=%u lk=%d cl=%d miss=%d sl=%.3f wl=%.3f thr=%.3f\n",nchunks,d->hsync_count,d->vsync_count,d->hsync_locked,d->cur_line,d->missed_hsync,d->sync_level,d->white_level,d->sync_thr_locked); if(d->color_locked)nclr++; if(d->last_burst_amp>0){bsum+=d->last_burst_amp;bn++;} }
	char fn[300]; snprintf(fn,300,"%s.ppm",out); FILE*f=fopen(fn,"wb"); fprintf(f,"P6\n640 %d\n255\n",d->out_h?d->out_h:240);
	for(int i=0;i<640*(d->out_h?d->out_h:240);i++){uint32_t p=d->fb[i];fputc(p>>16,f);fputc(p>>8,f);fputc(p,f);} fclose(f);
	printf("RESULT %s n=%zu fields_sent=%d fields_done=%d H=%u V=%u std=%s %s clr_frac=%.2f hsync_locked=%d mean_burst_amp2=%.4f last_amp2=%.4f H/V=%.1f\n",
	  out,n,fields,fdone,d->hsync_count,d->vsync_count,d->detected_std==CVBS_STD_PAL?"PAL":"NTSC",d->color_locked?"CLR":"BW",
	  nchunks?(double)nclr/nchunks:0,d->hsync_locked,bn?bsum/bn:0,d->last_burst_amp,d->vsync_count?(double)d->hsync_count/d->vsync_count:0);
	return 0;
}
