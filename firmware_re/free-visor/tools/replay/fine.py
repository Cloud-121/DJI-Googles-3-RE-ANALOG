import numpy as np,sys
for n in sys.argv[1:]:
    a=np.fromfile('iq_run9/%s.bin'%n,'<i2').reshape(-1,4).astype(float)
    x=a[:,0]+1j*a[:,1]; B=15360 # 1ms
    m=x[:len(x)//1024*1024].reshape(-1,1024)
    e=np.sqrt((np.abs(m-m.mean(1,keepdims=True))**2).mean(1))  # per 66us
    # print compact: per 16 blocks
    print(n,"per-1.07ms rms:",[int(v) for v in e.reshape(-1,16).mean(1)])
    # find big step
    d=np.abs(np.diff(np.log10(e+1)))
    idx=np.where(d>0.15)[0]; print("  steps at (x66us):",idx.tolist()[:20],"values",[(round(e[j]),round(e[j+1])) for j in idx[:8]])
