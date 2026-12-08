/* Offline test-signal generator: standard interlaced NTSC (525 lines, 2 x 262.5 line fields, serrated vertical
 * interval 6 EQ + 6 broad + 6 EQ half-line pulses) with colour bars, VBI-junk lines and line markers.
 * Used by sim.c (il=1). Written for the 2026-12-07 decoder-fix2 work; no code copied from elsewhere. */
#include <math.h>
static int il_prog;   /* 1 = steady 262-line field (like the ESP), every field identical */
static double il_ss(double t,double b,double w){double u=(t-b)/w+0.5;if(u<=0)return 0;if(u>=1)return 1;return 0.5-0.5*cos(M_PI*u);}
static const double il_rgb[7][3]={{1,1,1},{1,1,0},{0,1,1},{0,1,0},{1,0,1},{1,0,0},{0,0,1}};
/* composite in IRE at absolute time t (s). junk: put bright content on VBI lines 12..19. mark: white lines at first/last active line. */
static double il_ire(double t,double line_s,double burst_ire,int junk,int mark,double edge_us,int sc_on)
{
	double half=line_s/2, hlf=floor(t/half); long hl=((long)hlf)%(il_prog?524:1050); double th=t-hlf*half, w=edge_us*1e-6;
	long g=(!il_prog&&hl>=525)?hl-525:hl; double fsc=227.5/line_s, ph=2*M_PI*fsc*t;
	if(g<18){ /* vertical interval, one pulse per half line */
		double pw = (g>=6&&g<12)?27.1e-6:2.3e-6;
		return -40.0+40.0*il_ss(th,pw,w);
	}
	double tl=th+((g&1)?half:0); long n=10+(g-18)/2; /* line number within field */
	double us=tl*1e6, ire=0,u=0,v=0,bb=0;
	ire=-40.0+40.0*il_ss(tl,4.7e-6,w);
	bb=burst_ire/2*(il_ss(tl,5.3e-6,w)-il_ss(tl,7.8e-6,w));
	if(n>=21){
		long j=n-21; int last=(j==241);
		double s=il_ss(tl,10.9e-6,w)-il_ss(tl,62.0e-6,w);
		if(mark&&(j==2||last)) ire+=s*100.0;
		else{
			double bw=(62.0-10.9)/7.0; int k=(int)floor((us-10.9)/bw); if(k<0)k=0; if(k>6)k=6;
			double r=0.75*il_rgb[k][0],gg=0.75*il_rgb[k][1],b=0.75*il_rgb[k][2], y=0.299*r+0.587*gg+0.114*b, sp=92.5;
			/* smooth bar edges */
			double wsum=0,yi=0,ui=0,vi=0;(void)wsum;
			yi=7.5+sp*y; ui=sp*0.492*(b-y); vi=sp*0.877*(r-y);
			ire+=s*yi; u=s*ui; v=s*vi;
		}
	} else if(junk && n>=12 && n<=21){
		ire+= 50.0*(il_ss(tl,10.9e-6,w)-il_ss(tl,62.0e-6,w)) + 50.0*(il_ss(tl,20e-6,w)-il_ss(tl,40e-6,w));
	}
	if(!sc_on){u=0;v=0;bb=0;}
	return ire+(u/2)*sin(ph)+(v/2)*cos(ph)-bb*sin(ph);
}
