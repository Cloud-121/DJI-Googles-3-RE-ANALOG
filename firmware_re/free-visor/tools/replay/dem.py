import numpy as np,sys
from scipy import signal
fs=15.36e6
for n in sys.argv[1:]:
    a=np.fromfile('iq_run9/%s.bin'%n,'<i2').reshape(-1,4).astype(float)
    x=a[:,0]+1j*a[:,1]; x=x-x.mean()
    x=x[100000:]  # steady gain part (after dip)
    d=np.angle(x[1:]*np.conj(x[:-1]))*fs/2/np.pi/1e6   # MHz
    b,aa=signal.butter(4,1.2e6/(fs/2)); y=signal.filtfilt(b,aa,d)
    print(n,"disc MHz: mean %.3f std %.3f p1 %.2f p50 %.2f p99 %.2f"%(d.mean(),d.std(),*np.percentile(y,[1,50,99])))
    yy=y-y.mean(); ac=np.correlate(yy[:40000],yy[:40000],'full')[39999:]; 
    lag=np.argmax(ac[800:1200])+800; print("  ac peak lag",lag,"=",lag/fs*1e6,"us  rel",ac[lag]/ac[0])
    print("  y sample (every 60 smp):",[round(v,1) for v in y[2000:2000+61*30:61]])
