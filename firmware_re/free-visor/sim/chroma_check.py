import numpy as np
p=dict(l.strip().split('=') for l in open('out/bars_plan.txt'))
n=int(p['n']); fs=80e6; fsc=float(p['fsc']); dev_bb=float(p['dev_bb'])
raw=np.fromfile('out/bars.bin',dtype=np.int16).reshape(-1,2).astype(float)
z=raw[:,0]+1j*raw[:,1]
def burst(x_ire, fsamp, t0, label, scale):
    # fsc component in burst window of line 1 (5.3..7.8 us), IRE peak amplitude
    a=int(5.6e-6*fsamp+t0); b=int(7.6e-6*fsamp+t0); t=np.arange(a,b)/fsamp
    seg=x_ire[a:b]-np.mean(x_ire[a:b])
    c=2*np.mean(seg*np.exp(-2j*np.pi*fsc*t))
    print('%-34s burst fsc amp = %.1f IRE peak (nominal 20), ratio %.2f'%(label,abs(c)*scale,abs(c)*scale/20))
ph=np.unwrap(np.angle(z)); f=np.diff(ph)*fs/2/np.pi   # baseband Hz
x=(f-np.mean(f))/dev_bb*140 # IRE (relative)
burst(np.concatenate([x,[x[-1]]]),fs,0,'generator composite (pre-FM, ideal demod)',1)
# bar chroma amp in a bar (white bar has none; use yellow bar 2: centre)
bw=(62.0-10.9)/7
def chroma(x,fsamp,k,label):
    a=int((10.9+k*bw+0.8)*1e-6*fsamp); b=int((10.9+(k+1)*bw-0.8)*1e-6*fsamp); t=np.arange(a,b)/fsamp
    seg=x[a:b]-np.mean(x[a:b]); c=2*np.mean(seg*np.exp(-2j*np.pi*fsc*t)); print('%-34s bar%d chroma amp=%.1f IRE peak'%(label,k+1,abs(c)))
for k in (1,5): chroma(np.concatenate([x,[x[-1]]]),fs,k,'generator')
print('expected chroma pk (bar_level .75): yellow %.1f red %.1f'%(0.5*np.hypot(92.5*0.492*(0-0.886*0.75+0.75*0)*0+92.5*0.492*(0-(0.299+0.587)*0.75),92.5*0.877*(0.75-(0.886)*0.75)) ,0.5*np.hypot(92.5*0.492*(0-0.299*0.75),92.5*0.877*(0.75-0.299*0.75))))
# harmonic 2 + radio chain: use dump (15.36M post-LPF) 
iq=np.fromfile('out/dump.bin',dtype=np.int16).reshape(-1,2).astype(float); zz=iq[:,0]+1j*iq[:,1]
fr=15.36e6; ph2=np.unwrap(np.angle(zz)); f2=np.diff(ph2)*fr/2/np.pi
# RF deviation = 2x baseband; calibrate: sync tip vs white from generator: video 140 IRE = dev_pp RF
dev_rf=2*dev_bb*1.0  # full 140 IRE range => dev_pp_rf Hz
x2=(f2-np.mean(f2))/dev_rf*140; x2=np.concatenate([x2,[x2[-1]]])
# find a line start: lowest-level long run -> use correlation with sync: take the first deep minimum after 1 line
lin=int(fr*2*63.5556e-6)
seg=x2[lin:lin+lin]; 
# locate sync start = first sample < -25 IRE-ish relative to mean
m=np.where(seg<np.min(seg)*0.5)[0]; s0=lin+m[0]
print('post-chain: line start at sample',s0,'(%.2f us after cut)'%((s0)/fr*1e6))
burst(x2,fr,s0-0.0*fr,'after x2+LPF6.5+15.36M (ideal demod)',1)
for k in (1,5): chroma(x2[s0:],fr,k,'after chain (line from sync)')
# RF spectrum occupancy
from numpy.fft import fft,fftfreq
Z=np.abs(np.fft.fftshift(fft(z**2*0+ (z/np.abs(z))**2 if False else (z/100)**2)))**2 if False else None
zz2=(z/100.0)**2; F=np.fft.fftshift(np.abs(fft(zz2))**2); fr_=np.fft.fftshift(fftfreq(len(zz2),1/fs)); c=np.cumsum(F)/F.sum()
lo=fr_[np.searchsorted(c,0.005)]; hi=fr_[np.searchsorted(c,0.995)]
print('RF signal (x2, before receiver) 99%% power band: %.1f .. %.1f MHz (width %.1f MHz); receiver passband +-7.68 MHz max'%(lo/1e6,hi/1e6,(hi-lo)/1e6))
for lim in (7.68,6.5,5):
    print('  power outside +-%.2f MHz: %.2f %%'%(lim,100*F[np.abs(fr_)>lim*1e6].sum()/F.sum()))
