import numpy as np,sys,glob,os
D='iq_run9/'
fs=15.36e6
print("file slot rms2 rms3 | rms per 2ms block (use slot) | peak clip(>=2040) zero_blocks | meanfreq MHz | cfo_psd MHz")
for f in sorted(glob.glob(D+'*.bin')):
    n=os.path.basename(f)[:-4]
    if 'carrier' in n and 'bars' not in n: pass
    a=np.fromfile(f,'<i2').reshape(-1,4).astype(float)
    r=[np.sqrt(np.mean((a[:,k:k+2]-a[:,k:k+2].mean(0))**2)*2) for k in (0,2)]
    s=0 if r[0]>=r[1] else 2
    x=a[:,s]+1j*a[:,s+1]
    blk=x[:len(x)//8*8].reshape(8,-1)
    rb=[np.std(b)for b in blk]
    pk=np.abs(a[:,s:s+2]).max(); clip=np.mean(np.abs(a[:,s:s+2])>=2040)
    zb=int((np.abs(x[:len(x)//1024*1024]).reshape(-1,1024).max(1)==0).sum())
    xd=x-x.mean()
    d=np.angle(xd[1:]*np.conj(xd[:-1]))*fs/2/np.pi/1e6
    w=np.fft.fftshift(np.abs(np.fft.fft(x*np.hanning(len(x))))**2); fr=np.fft.fftshift(np.fft.fftfreq(len(x),1/fs))/1e6
    pf=fr[np.argmax(w)]
    print(f"{n:22s} {s//2} {r[0]:7.1f} {r[1]:7.1f} | "+" ".join(f"{v:6.0f}" for v in rb)+f" | pk {pk:5.0f} clip {clip:.4f} zb {zb} | {d.mean():+.3f} | {pf:+.3f}")
