"""run11: video check (line-rate autocorr, as tools/replay/dem.py) + 2.92 MHz beat measure on a dump.
usage: python3 -I run11_meas.py FILE.bin ...   (4x int16 per sample, ANT2 = words 0,1; fs 15.36 MHz)
Adapted from tools/replay/dem.py (discriminator, lag search) - path no longer hardcoded."""
import numpy as np,sys,json
from scipy import signal
fs=15.36e6
def meas(path):
    a=np.fromfile(path,'<i2').reshape(-1,4).astype(float)
    x=a[:,0]+1j*a[:,1]; x=x-x.mean(); x=x[100000:]
    d=np.angle(x[1:]*np.conj(x[:-1]))*fs/2/np.pi/1e6
    b,aa=signal.butter(4,1.2e6/(fs/2)); y=signal.filtfilt(b,aa,d)
    yy=y-y.mean(); n=40000
    ac=np.correlate(yy[:n],yy[:n],'full')[n-1:]
    lag=int(np.argmax(ac[900:1050]))+900
    r=dict(file=path.split('/')[-1],rms_iq=float(np.abs(x).std()),disc_std=float(d.std()),lowpass_std=float(y.std()),
           line_lag=lag,line_us=lag/fs*1e6,line_ac=float(ac[lag]/ac[0]))
    f,P=signal.welch(d-d.mean(),fs=fs,nperseg=8192,noverlap=4096)
    f=f/1e6
    pk=(f>2.90)&(f<2.94)
    fl=((f>2.70)&(f<2.88))|((f>2.96)&(f<3.14))
    c3=(f>3.55)&(f<3.61)
    r['beat292_db_over_floor']=float(10*np.log10(P[pk].max()/np.median(P[fl])))
    r['beat292_peak_f']=float(f[pk][np.argmax(P[pk])])
    r['p292_over_p358_db']=float(10*np.log10(P[pk].max()/P[c3].max()))
    r['floor_psd_db']=float(10*np.log10(np.median(P[fl])))
    r['beat292_abs_db']=float(10*np.log10(P[pk].max()))
    # in-band (0.3-2.0MHz) video power for normalisation
    r['video_pwr_db']=float(10*np.log10(P[(f>0.3)&(f<2.0)].sum()))
    return r
if __name__=='__main__':
    for p in sys.argv[1:]: print(json.dumps({k:(round(v,3) if isinstance(v,float) else v) for k,v in meas(p).items()}))
