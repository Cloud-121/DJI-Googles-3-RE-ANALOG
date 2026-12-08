import numpy as np,sys
from scipy import signal
fs=15.36e6
def load(fn):
    a=np.fromfile(fn,'<i2').reshape(-1,4).astype(float)
    r=[np.sqrt((a[:,2*u]**2+a[:,2*u+1]**2).mean()) for u in (0,1)]
    u=int(np.argmax(r)); x=a[:,2*u]+1j*a[:,2*u+1]; return x-x.mean(),r
def demod(x):
    d=np.angle(x[1:]*np.conj(x[:-1]))*fs/2/np.pi/1e6
    b,a=signal.butter(2,1.0e6/(fs/2)); return signal.filtfilt(b,a,d)
if __name__=="__main__":
    for fn in sys.argv[1:]:
        x,r=load(fn); y=demod(x)
        print(fn,"rms",np.round(r,1),"y min/max %.2f %.2f"%(np.percentile(y,1),np.percentile(y,99)))
