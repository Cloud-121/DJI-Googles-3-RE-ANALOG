import numpy as np,glob
fs=15.36e6;n=int(0.05e-3*fs)
res=[]
for fn in sorted(glob.glob('iq_run11/*.bin')+glob.glob('iq_run9/*.bin')):
    a=np.fromfile(fn,'<i2').reshape(-1,4).astype(float)
    m1=np.hypot(a[:,2],a[:,3]); k=len(m1)//n
    e1=m1[:k*n].reshape(k,-1).mean(1)
    nz=np.nonzero(e1>0.5)[0]
    m0=np.hypot(a[:,0],a[:,1]); e0=m0[:k*n].reshape(k,-1).mean(1)
    ref=np.median(e0[400:]); 
    low=np.nonzero(e0[:200]<0.5*np.median(e0[200:400]))[0]
    res.append((fn.split('/')[-1],nz[0]*.05 if len(nz) else -1,nz[-1]*.05 if len(nz) else -1,low[0]*.05 if len(low) else -1,low[-1]*.05 if len(low) else -1, len(nz)))
for r in res: print('%-28s s1 %.2f-%.2f ms  s0 low(<half) %.2f-%.2f'%r[:5])
