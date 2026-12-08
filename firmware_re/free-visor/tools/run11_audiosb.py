"""run11: does the 6.5 MHz audio subcarrier show in the I/Q? PSD at fc+-6.5 MHz (+-25 kHz) vs median of nearby +-(6.0..6.3,6.7..7.0) bins, dB."""
import numpy as np,sys,json
from scipy import signal
fs=15.36e6
def sb(path):
    a=np.fromfile(path,'<i2').reshape(-1,4).astype(float); x=a[:,0]+1j*a[:,1]; x=x[100000:]
    f,P=signal.welch(x,fs=fs,nperseg=8192,noverlap=4096,return_onesided=False); f=np.fft.fftshift(f)/1e6; P=np.fft.fftshift(P)
    o={}
    for s,nm in((1,'up'),(-1,'lo')):
        pk=np.abs(f-s*6.5)<0.025
        fl=((np.abs(f-s*6.5)>0.2)&(np.abs(f-s*6.5)<0.5))
        o[nm]=float(10*np.log10(P[pk].max()/np.median(P[fl])))
    return o
if __name__=='__main__':
    for p in sys.argv[1:]: print(p.split('/')[-1],json.dumps({k:round(v,1) for k,v in sb(p).items()}))
