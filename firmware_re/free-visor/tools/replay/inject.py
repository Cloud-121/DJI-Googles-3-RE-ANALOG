"""inject.py: put ideal FM video phase onto a REAL goggles dump (keeps real gain steps, CFO, noise, DC, spurs).
usage: inject.py REAL.bin SYN.iq OUT.bin START [--flat] [--nocfo]
 out = (r-dc)*exp(j*phi_video[START:START+N]) + dc ; phi from the synthetic clean stream (int16 pairs, 15.36 MSPS).
 --flat : divide real by its 512-sample envelope (removes gain steps, keeps noise/CFO)
 --nocfo: remove mean carrier offset of the real dump (measured on the steady part)"""
import numpy as np,sys
real,syn,out,start=sys.argv[1],sys.argv[2],sys.argv[3],int(sys.argv[4]); flags=sys.argv[5:]
a=np.fromfile(real,'<i2').reshape(-1,4).astype(float); N=len(a)
r=a[:,0]+1j*a[:,1]; dc=r.mean(); r0=r-dc
if '--flat' in flags:
    B=512; env=np.sqrt(np.convolve(np.abs(r0)**2,np.ones(B)/B,'same')); r0=r0/np.maximum(env,1e-9)*np.median(env)
if '--nocfo' in flags:
    x=r0[100000:]; f=np.angle(np.sum(x[1:]*np.conj(x[:-1]))); r0=r0*np.exp(-1j*f*np.arange(N))
s=np.fromfile(syn,'<i2').reshape(-1,2).astype(float); s=s[:,0]+1j*s[:,1]
seg=s[start:start+N+1]; dphi=np.angle(seg[1:]*np.conj(seg[:-1])); phi=np.concatenate([[0],np.cumsum(dphi)])[:N]
o=r0*np.exp(1j*phi)+(0 if ('--flat' in flags) else dc)
res=np.zeros((N,4),'<i2'); res[:,0]=np.clip(np.round(o.real),-2048,2047); res[:,1]=np.clip(np.round(o.imag),-2048,2047)
res.tofile(out)
