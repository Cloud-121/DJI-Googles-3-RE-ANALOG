/* Replay REAL goggles I/Q dumps through the shipping decoder code, one dump = one daemon capture window.
 * Mirrors process_iq_frame() of s2_sdr_daemon_fix.c: whole 245760-pair dump, 8 bytes/pair (2 antenna slots),
 * slot chosen by larger rms, DC = mean of 4096 strided samples, rms_x10>=80 gate, fm_cvbs_discontinuity() before
 * each window, then fm_cvbs_process_i16_strided(stride 4). After each window the 640x360 canvas blit is saved.
 * build: gcc -O2 -I. -DSIMHDR='"fm_cvbs_demod_fix.h"' -o replay replay.c fm_cvbs_demod_fix.c -lm
 * usage: replay OUTPREFIX [rep=N] [wrap=BYTES] dump1.bin dump2.bin ...   (windows fed in the order given;
 *        rep=N feeds each following dump N times in a row = N consecutive windows of that gain state;
 *        options apply to the dumps after them) */
#ifndef SIMHDR
#define SIMHDR "fm_cvbs_demod_fix.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include SIMHDR
static void savep(const char*pre,int k,fm_cvbs_demod_t*d){
	static uint32_t px[640*360]; memset(px,0,sizeof px);
	fm_cvbs_blit_640x360(d,px,640);
	char nm[512]; snprintf(nm,sizeof nm,"%s_w%02d.ppm",pre,k); FILE*f=fopen(nm,"wb");
	fprintf(f,"P6\n640 360\n255\n"); for(int i=0;i<640*360;i++){fputc(px[i]>>16,f);fputc(px[i]>>8,f);fputc(px[i],f);} fclose(f);
}
int main(int argc,char**argv){
	if(argc<3){fprintf(stderr,"usage\n");return 1;}
	const char*pre=argv[1]; int rep=1; unsigned wrap=0; int k=0;
	fm_cvbs_demod_t *d=calloc(1,sizeof *d); fm_cvbs_init(d,15360000u,1);
	for(int a=2;a<argc;a++){
		if(!strncmp(argv[a],"rep=",4)){rep=atoi(argv[a]+4);continue;}
		if(!strncmp(argv[a],"wrap=",5)){wrap=atoi(argv[a]+5);continue;}
		FILE*f=fopen(argv[a],"rb"); if(!f){perror(argv[a]);return 1;}
		fseek(f,0,SEEK_END); long nb=ftell(f); fseek(f,0,SEEK_SET); int16_t*s=malloc(nb); if(fread(s,1,nb,f)!=(size_t)nb)return 1; fclose(f);
		uint32_t npairs=nb/8;
		for(int r=0;r<rep;r++){
			uint32_t stride=npairs/4096; if(!stride)stride=1; uint32_t nm=npairs/stride; if(nm>4096)nm=4096;
			int64_t si[2]={0,0},sq[2]={0,0};
			for(uint32_t j=0;j<nm;j++){uint32_t i=j*stride; for(int u=0;u<2;u++){si[u]+=s[4*i+2*u]; sq[u]+=s[4*i+2*u+1];}}
			int32_t mi[2],mq[2]; double e[2]={0,0};
			for(int u=0;u<2;u++){mi[u]=si[u]/(int64_t)nm; mq[u]=sq[u]/(int64_t)nm;}
			for(uint32_t j=0;j<nm;j++){uint32_t i=j*stride; for(int u=0;u<2;u++){double di=s[4*i+2*u]-mi[u],dq=s[4*i+2*u+1]-mq[u]; e[u]+=di*di+dq*dq;}}
			double rms[2]={sqrt(e[0]*100.0/nm),sqrt(e[1]*100.0/nm)}; /* x10 like daemon (their rms is sqrt(I2+Q2)) */
			int u=rms[1]>rms[0]; unsigned off=u?2:0; double rx10=rms[u];
			uint32_t h0=d->hsync_count,v0=d->vsync_count;
			int gated=!(rx10>=80.0);
			if(!gated){
				fm_cvbs_discontinuity(d);
				uint32_t wp=wrap/8;
				if(wp>0&&wp<npairs){ fm_cvbs_process_i16_strided(d,s+4*wp+off,npairs-wp,4,mi[u],mq[u]); fm_cvbs_process_i16_strided(d,s+off,wp,4,mi[u],mq[u]); }
				else fm_cvbs_process_i16_strided(d,s+off,npairs,4,mi[u],mq[u]);
			}
			uint32_t hg=d->hsync_count-h0; int cvbs_ok=!gated&&hg>=20;
			printf("w%02d %-26s slot%d rms=%.1f %s hsync+%u vsync+%u fieldlines=%d clr=%d burst=%.1f %s\n",k,strrchr(argv[a],'/')?strrchr(argv[a],'/')+1:argv[a],u,rx10/10,
				gated?"GATED":"decoded",hg,d->vsync_count-v0,d->field_lines,d->color_locked,d->last_burst_amp,cvbs_ok?"cvbs_ok":"NOT_OK");
			savep(pre,k,d); k++;
		}
		free(s);
	}
	return 0;
}
