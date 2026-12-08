import numpy as np,glob,sys
from PIL import Image
def ld(p): return np.asarray(Image.open(p).convert('RGB')).astype(int)
def rd(p):
    with open(p,'rb') as f:
        f.readline(); f.readline(); f.readline(); return np.frombuffer(f.read(),np.uint8).reshape(360,640,3).astype(int)
res={}
for fx in (3,4):
    for tag in sys.argv[1:]:
        row=[]
        for w in range(6):
            a=rd(f'inj/{tag}_fix{fx}_w{w:02d}.ppm'); b=rd(f'inj/ideal_fix{fx}_w{w:02d}.ppm')
            d=np.abs(a-b).sum(2).reshape(360,640)
            # rows (of 240 decoded rows, blit scales 1.5x) differing strongly in >25% pixels
            bad=((d>120).mean(1)>0.25).sum(); row.append(int(bad))
        print(f"fix{fx} {tag:28s} bad rows(of 360) per window: {row}")
