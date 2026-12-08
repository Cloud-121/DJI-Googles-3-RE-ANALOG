import numpy as np,sys
fs=15.36e6
n=int(0.1e-3*fs)
for fn in sys.argv[1:]:
    a=np.fromfile(fn,'<i2').reshape(-1,4).astype(float)
    r=[]
    for u in (0,1):
        m=np.hypot(a[:,2*u],a[:,2*u+1]); e=np.array([m[i:i+n].mean() for i in range(0,int(7e-3*fs),n)])
        r.append(e)
    print(fn.split('/')[-1]); print(' s0',' '.join('%d'%v for v in r[0][8:64]));print(' s1',' '.join('%d'%v for v in r[1][8:64]))
