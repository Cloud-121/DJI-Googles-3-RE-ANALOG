# usage: harm_plot.py -> montage PNG of decoded frames + demod-video spectrum 2.2..3.6 MHz, into out/harm_png/
import numpy as np, os
from PIL import Image, ImageDraw
import matplotlib; matplotlib.use('Agg'); import matplotlib.pyplot as plt
D='out/harm/'; O='out/harm_png/'; os.makedirs(O,exist_ok=True)
rows=['ideal','q100','q100_all','ideal_all','s_leak20']; cols=['off','m25','m30','m35']
for r in rows:
    ims=[Image.open(D+'%s__%s.ppm'%(r,c)).convert('RGB').crop((0,30,640,130)) for c in cols if os.path.exists(D+'%s__%s.ppm'%(r,c))]
    if not ims: continue
    W=Image.new('RGB',(640*len(ims),100)); [W.paste(im,(640*i,0)) for i,im in enumerate(ims)]
    W.save(O+'frames_%s.png'%r)
# stacked: one montage, 4 columns -> rows
sel=[r for r in rows[:4]]; M=Image.new('RGB',(1280,100*len(sel)*2))
for i,r in enumerate(sel):
    for j,c in enumerate(cols):
        im=Image.open(D+'%s__%s.ppm'%(r,c)).convert('RGB').crop((0,30,640,130)).resize((320,50)) if False else None
fs=15.36e6
def psd(n):
    iq=np.fromfile(D+n+'.bin',dtype=np.int16).reshape(-1,2).astype(float); z=iq[:,0]+1j*iq[:,1]
    f=np.diff(np.unwrap(np.angle(z)))*fs/2/np.pi; f=f[int(fs*300e-6):]; x=f-f.mean(); lo,hi=np.percentile(x,.5),np.percentile(x,99.5); x=x/(hi-lo)*130
    N=1<<16; P=0
    for i in range(len(x)//N): P=P+np.abs(np.fft.rfft(x[i*N:(i+1)*N]*np.hanning(N)))**2
    return np.fft.rfftfreq(N,1/fs),10*np.log10(P/(len(x)//N)/np.sum(np.hanning(N)**2)/fs*2+1e-12)
fig,ax=plt.subplots(2,2,figsize=(13,7),sharey=True)
for a,aud in zip(ax.flat,cols):
    for n,st in (('ideal','k-'),('q100','r--'),('q100_all','b-'),('s_leak20','g:')):
        p=D+'%s__%s.bin'%(n,aud)
        if os.path.exists(p): f,P=psd(n+'__'+aud); m=(f>2.2e6)&(f<3.6e6); a.plot(f[m]/1e6,P[m],st,lw=.8,label=n)
    a.axvline(2.92,color='gray',lw=.5); a.set_title('audio '+aud); a.set_xlabel('MHz (demod video)'); a.set_ylabel('dB IRE^2/Hz'); a.legend(fontsize=7)
plt.tight_layout(); plt.savefig(O+'spectrum_2p92.png',dpi=90)
