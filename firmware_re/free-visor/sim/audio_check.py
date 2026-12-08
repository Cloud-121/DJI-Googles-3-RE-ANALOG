# usage: audio_check.py ppm  -> per-bar mean RGB and luma stddev (horizontal ripple / dots) inside the bars
import sys
from PIL import Image
import statistics as st
im=Image.open(sys.argv[1]).convert('RGB'); W,H=im.size
out=[]
for k in range(7):
    x0=int(16+k*88.6+12); x1=int(16+(k+1)*88.6-12); ys=[]; rs=[];gs=[];bs=[]
    for y in range(40,200):
        for x in range(x0,x1):
            r,g,b=im.getpixel((x,y)); ys.append(0.299*r+0.587*g+0.114*b); rs.append(r);gs.append(g);bs.append(b)
    out.append((round(st.mean(rs)),round(st.mean(gs)),round(st.mean(bs)),round(st.pstdev(ys),1)))
print(' '.join('%d,%d,%d s%.1f'%o for o in out))
