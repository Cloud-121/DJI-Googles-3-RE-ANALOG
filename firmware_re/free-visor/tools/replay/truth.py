import numpy as np,sys,glob,subprocess,re,json
from vt import *
L=15.36e6/15734.2657   # samples per line (decoder nominal)
LEN=262.5*L
def truth(fn):
    x,r=load(fn); y=demod(x)
    # valid region excludes glitch 1.3-5.4 ms
    g=np.zeros(len(y),bool); g[int(1.3e-3*fs):int(5.4e-3*fs)]=True
    lo=np.percentile(y[~g],0.5); hi=np.percentile(y[~g],50); thr=lo+0.3*(hi-lo)
    s=(y<thr)&~g
    e=np.diff(s.astype(int)); st=np.where(e==1)[0]+1; en=np.where(e==-1)[0]+1
    en=en[en>st[0]]; n=min(len(st),len(en)); st=st[:n]; en=en[:n]
    wd=(en-st)/fs*1e6
    br=[(a,w) for a,w in zip(st,wd) if w>20]   # broad pulses
    return br
if __name__=="__main__":
    for fn in sorted(glob.glob('iq_run11/*.bin')):
        a=np.fromfile(fn,'<i2').reshape(-1,4); 
        r=[np.sqrt(((a[::50,2*u].astype(float))**2).mean()) for u in (0,1)]
        if max(r)<100: continue
        br=truth(fn); print(fn.split('/')[-1],[(round(a/15360,2),round(w,1)) for a,w in br][:8])
