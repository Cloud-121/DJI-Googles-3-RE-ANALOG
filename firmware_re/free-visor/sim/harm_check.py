# usage: harm_check.py NAME  -> reads out/harm/NAME.ppm + NAME.bin (15.36M int16 IQ); prints one metrics line
# metrics: sY = luma std inside bars; sC = chroma (R-B, G-mid) std; dY/dC = same after removing the per-column mean
# (what is left varies from line to line = diagonal/drifting moire); P292 = demod-video rms (IRE) in 2.92 MHz +-60 kHz;
# P292n = same in two flanking 2.5-2.8 / 3.05-3.35 MHz bands per same bandwidth (comb floor); A65 = 6.5 MHz tone IRE rms.
import sys, numpy as np
from PIL import Image
n=sys.argv[1]; im=np.asarray(Image.open('out/harm/%s.ppm'%n).convert('RGB')).astype(float)
Y=0.299*im[...,0]+0.587*im[...,1]+0.114*im[...,2]; C=im[...,0]-im[...,2]; C2=im[...,1]-0.5*(im[...,0]+im[...,2])
sy=[];sc=[];dy=[];dc=[]
for k in range(7):
    x0=int(16+k*88.6+12); x1=int(16+(k+1)*88.6-12)
    for A,s,d in ((Y,sy,dy),(C,sc,dc),(C2,sc,dc)):
        r=A[40:200,x0:x1]; s.append(r.std()); d.append((r-r.mean(0,keepdims=True)).std())
iq=np.fromfile('out/harm/%s.bin'%n,dtype=np.int16).reshape(-1,2).astype(float); z=iq[:,0]+1j*iq[:,1]; fs=15.36e6
f=np.diff(np.unwrap(np.angle(z)))*fs/2/np.pi; f=f[int(fs*300e-6):]; 
dev_rf=8e6/ (140.0/ (140.0)) ; # RF p-p dev of 140 IRE: use 6 MHz*2=12 MHz? calibrated below by sync-to-white span
x=(f-f.mean()); lo,hi=np.percentile(x,0.5),np.percentile(x,99.5); x=x/(hi-lo)*130  # IRE
N=1<<15; nseg=len(x)//N; P=np.zeros(N//2+1)
for i in range(nseg):
    P+=np.abs(np.fft.rfft(x[i*N:(i+1)*N]*np.hanning(N)))**2
P/=nseg*np.sum(np.hanning(N)**2)*fs/2; fr=np.fft.rfftfreq(N,1/fs); df=fr[1]
def bp(a,b): m=(fr>=a)&(fr<b); return np.sqrt(P[m].sum()*df*1.0)
w=0.06e6
print('%s sY=%.2f sC=%.2f dY=%.2f dC=%.2f P292=%.3f P292n=%.3f A65=%.3f'%(n,np.mean(sy),np.mean(sc),np.mean(dy),np.mean(dc),
  bp(2.92e6-w,2.92e6+w),0.5*(bp(2.5e6,2.5e6+2*w)+bp(3.35e6-2*w,3.35e6)),bp(6.5e6-w,6.5e6+w)))
