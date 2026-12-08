#ifndef SIMHDR
#define SIMHDR "fm_cvbs_demod.h"
#endif
/* Offline sim: S3 bars_gen sequence -> harmonic -> radio LPF/resample 15.36M -> OpenDJI fm_cvbs_demod.
 * usage: sim key=val ...   (see parse below). Writes PPM + prints stats. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "bars_gen.c"  /* real firmware generator: build with -I../transmitter/app/src */
#include SIMHDR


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
	/* ESP frame sim: the REAL app/src/bars_gen.c blocks, concatenated as the firmware sequencer will play them
	 * (notes-interlace-audio.md): per field 120 BARS, LB, H, 6E, 6B, 6E, 12 LB (interlace 0: no H). */
	struct bars_cfg c; bars_cfg_default(&c);
	c.dev_pp_mhz=gv(argc,argv,"dev",c.dev_pp_mhz);
	c.harmonic=(int)gv(argc,argv,"harm",2);
	c.burst_ire=gv(argc,argv,"burst",c.burst_ire);
	c.audio_on=(int)gv(argc,argv,"audio",1); c.audio_dbc=gv(argc,argv,"audio_dbc_gen",-25);
	c.interlace=(int)gv(argc,argv,"interlace",1);
	int fields=(int)gv(argc,argv,"fields",6);
	double bw=gv(argc,argv,"bw",6.5), snr=gv(argc,argv,"snr",35), cfo=gv(argc,argv,"cfo_khz",0)*1e3;
	double fsr=gv(argc,argv,"fsr",15.36e6);
	int color=(int)gv(argc,argv,"color",1); int noiseonly=(int)gv(argc,argv,"noise",0);
	double audio_dbc=gv(argc,argv,"audio_dbc",0), audio_mhz=6.5;
	const char *out=gs(argc,argv,"out","out/esp_il_x");
	const char *dump=gs(argc,argv,"dump","");
	const char *dump80=gs(argc,argv,"dump80","");
	const char *seq=gs(argc,argv,"seq","");   /* override: list like B:120,L:1,H:1,E:6,V:6,E:6,L:12 (B bars, L LB, H, E, V=B-block) */
	static int16_t bi[8][16380], bq[8][16380]; struct bars_info in[8];
	int modes[8]={BARS_MODE_BARS,0,0,0,BARS_MODE_E,BARS_MODE_B,BARS_MODE_H,BARS_MODE_LB};
	for(int b=4;b<8;b++) modes[b]=b; modes[0]=BARS_MODE_BARS;
	for(int b=0;b<8;b++){ if(b>0&&b<4) continue; struct bars_cfg cc=c; cc.mode=modes[b]; cc.amp=30000;
		if(bars_fill(&cc,bi[b],bq[b],16380,&in[b])){fprintf(stderr,"fill fail %d\n",b);return 1;} }
	size_t n=in[0].n; double fs=c.fs;
	int sb[64],sl[64],ns=0; const char *dflt="0:120,7:1,6:1,4:6,5:6,4:6,7:12";
	{ char *p=strdup(seq[0]?seq:dflt); for(char*t=strtok(p,",");t;t=strtok(NULL,",")){ sb[ns]=atoi(t); sl[ns]=atoi(strchr(t,':')+1); ns++; } }
	if(!c.interlace&&!seq[0]){ sl[1]=1; sb[1]=7; sb[2]=7; /* no H: replace by a LB */ sl[2]=0; }
	size_t fl=0; for(int s=0;s<ns;s++){ size_t bn_=in[sb[s]].n; fl+=sl[s]*bn_; }
	size_t tot=fl*fields+1000; float *zi=malloc(tot*4), *zq=malloc(tot*4); size_t pos=0;
	FILE *fsm=NULL; { char fn[300]; snprintf(fn,300,"%s.seams",out); fsm=fopen(fn,"w"); }
	fprintf(fsm,"# fs=%.0f field_len=%zu\n# idx(sample at 80MS/s) block_mode field\n",fs,fl);
	for(int f=0;f<fields;f++) for(int s=0;s<ns;s++){
		int b=sb[s];
		for(int r=0;r<sl[s];r++){ fprintf(fsm,"%zu %d %d\n",pos,b,f);
			for(size_t k=0;k<in[b].n;k++){ zi[pos]=bi[b][k]; zq[pos]=bq[b][k]; pos++; } }
	}
	fclose(fsm); tot=pos;
	fprintf(stderr,"field_samples=%zu (%.3f lines of %.2f samples) bars_n=%zu\n",fl,fl/(double)(n/2),(double)n/2,n);
	if(dump80[0]){ FILE*f=fopen(dump80,"wb"); for(size_t k=0;k<tot;k++){int16_t w[2]={(int16_t)zi[k],(int16_t)zq[k]};fwrite(w,2,2,f);} fclose(f); }
	double blk_off[8]; for(int b=0;b<8;b++) blk_off[b]=in[b].offset_hz;
	{ char fn[300]; snprintf(fn,300,"%s.blocks",out); FILE*f=fopen(fn,"w"); for(int b=0;b<8;b++) if(b==0||b>=4) fprintf(f,"%d n=%zu offset_hz=%.3f fm_cycles=%.1f audio_hz=%.3f audio_dev_bb=%.1f lo=%d\n",b,in[b].n,blk_off[b],in[b].fm_cycles,in[b].audio_hz,in[b].audio_dev_bb_hz,in[b].lo_mhz); fclose(f); }
	/* HARM: words generated at amp 30000 (16-bit, = ideal phase); here re-quantise to the ESP amp, impair, square. */
	{ double A=gv(argc,argv,"qamp",100); int ideal=(int)gv(argc,argv,"ideal",0), dith=(int)gv(argc,argv,"dither",0), popt=(int)gv(argc,argv,"phopt",0);
	  double imb=gv(argc,argv,"imb",0)/100.0, leak=pow(10,gv(argc,argv,"leak_dbc",-999)/20.0), cub=gv(argc,argv,"cubic",0), imbph=gv(argc,argv,"imbph_deg",0)*M_PI/180;
	  double pc2=gv(argc,argv,"cub2",0); /* output-stage cubic: y=z^2*(1+pc2*(|z|^2/A^2-1)) acts only on envelope */
	  for(size_t k=0;k<tot;k++){
		double ui=zi[k]/30000.0, uq=zq[k]/30000.0, I,Q;
		if(ideal){ I=A*ui; Q=A*uq; }
		else if(popt){ double th=atan2(uq,ui), best=1e9; I=Q=0;
			for(double r=A-3;r<=A+3.001;r+=0.25){ double ci=floor(r*cos(th)+0.5), cq=floor(r*sin(th)+0.5);
				double e=fabs(ci*sin(th)*-1+cq*cos(th))/hypot(ci,cq); /* sin of angle err */
				double pen=fabs(hypot(ci,cq)-A)*1e-6; if(e+pen<best){best=e+pen;I=ci;Q=cq;} } }
		else { double d1=0,d2=0; if(dith){ d1=rnd()-rnd(); d2=rnd()-rnd(); } I=floor(A*ui+d1+0.5); Q=floor(A*uq+d2+0.5); }
		/* analogue impairments (relative to A, before squaring) */
		if(cub!=0){ I=I-cub*I*I*I/(A*A); Q=Q-cub*Q*Q*Q/(A*A); }
		Q*=(1+imb); if(imbph!=0){ I=I+Q*sin(imbph); }
		I+=leak*A;
		double re=I/A, im=Q/A; double r2=re*re+im*im;
		double oi=re*re-im*im, oq=2*re*im; if(pc2!=0){ double g=1+pc2*(r2-1); oi*=g; oq*=g; }
		zi[k]=oi*A; zq[k]=oq*A; } }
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
		nchunks++; if(getenv("ROWS")&&fdone!=lastfd){ lastfd=fdone; int oh=d->out_h?d->out_h:240; int w0=-1,w1=-1,nb=0; for(int y=0;y<oh;y++){ int wh=1,bl=1; int xs[5]={60,200,330,450,560}; for(int q=0;q<5;q++){uint32_t p=d->fb[y*640+xs[q]]; int r=(p>>16)&255,g=(p>>8)&255,b=p&255; if(!(r>210&&g>210&&b>210))wh=0; if(r+g+b>30)bl=0;} if(wh){if(w0<0)w0=y;w1=y;} nb+=bl; } int fnb=-1; for(int y=0;y<oh&&fnb<0;y++){ int s=0; int xs2[5]={60,200,330,450,560}; for(int q=0;q<5;q++){uint32_t p=d->fb[y*640+xs2[q]]; s+=((p>>16)&255)+((p>>8)&255)+(p&255);} if(s>150)fnb=y; } printf("field %d: white rows first=%d last=%d, black rows=%d firstnonblack=%d V=%u\n",fdone,w0,w1,nb,fnb,d->vsync_count); } if(getenv("DBG")&&nchunks>=(long)gv(argc,argv,"d0",250)&&nchunks<(long)gv(argc,argv,"d1",275))printf("ch%ld H=%u V=%u lk=%d cl=%d miss=%d sl=%.3f wl=%.3f thr=%.3f\n",nchunks,d->hsync_count,d->vsync_count,d->hsync_locked,d->cur_line,d->missed_hsync,d->sync_level,d->white_level,d->sync_thr_locked); if(d->color_locked)nclr++; if(d->last_burst_amp>0){bsum+=d->last_burst_amp;bn++;} }
	char fn[300]; snprintf(fn,300,"%s.ppm",out); FILE*f=fopen(fn,"wb"); fprintf(f,"P6\n640 %d\n255\n",d->out_h?d->out_h:240);
	for(int i=0;i<640*(d->out_h?d->out_h:240);i++){uint32_t p=d->fb[i];fputc(p>>16,f);fputc(p>>8,f);fputc(p,f);} fclose(f);
	printf("RESULT %s n=%zu fields_sent=%d fields_done=%d H=%u V=%u std=%s %s clr_frac=%.2f hsync_locked=%d mean_burst_amp2=%.4f last_amp2=%.4f H/V=%.1f\n",
	  out,n,fields,fdone,d->hsync_count,d->vsync_count,d->detected_std==CVBS_STD_PAL?"PAL":"NTSC",d->color_locked?"CLR":"BW",
	  nchunks?(double)nclr/nchunks:0,d->hsync_locked,bn?bsum/bn:0,d->last_burst_amp,d->vsync_count?(double)d->hsync_count/d->vsync_count:0);
	return 0;
}
