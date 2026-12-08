import sys, numpy as np
from PIL import Image
def metric(p):
    im=np.asarray(Image.open(p).convert('RGB')).astype(float); y=im.mean(2)
    rows=[]
    for r in y:
        idx=np.where(r>90)[0]; rows.append(idx[0] if len(idx) else -1)
    rows=np.array(rows); ok=rows>=0
    if ok.sum()==0: return 'no-white'
    med=np.median(rows[ok]); al=np.mean(np.abs(rows[ok]-med)<=4)
    sat=np.asarray(Image.open(p).convert('HSV'))[:,:,1].astype(float)
    return 'rows_with_bars=%.2f aligned=%.2f edge_x_med=%d chroma_sat=%.0f'%(ok.mean(),al,med,sat[:,100:600].mean())
for p in sys.argv[1:]: print(p, metric(p))
