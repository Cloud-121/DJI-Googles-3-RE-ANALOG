import subprocess,re,sys,glob,numpy as np
from truth import truth,L,LEN
import vt
fs=15.36e6
res={}
files=[]
for fn in sorted(glob.glob('iq_run11/*.bin')):
    a=np.fromfile(fn,'<i2').reshape(-1,4); r=[np.sqrt(((a[::50,2*u].astype(float))**2).mean()) for u in (0,1)]
    if max(r)<100: continue
    br=truth(fn)
    if not br: continue
    P=br[0][0]+0.5*L+0.00003*fs   # decoder detects 0.5 line (fix5) / 13.5us (fix3,4) after first start; use first start + 13.5us for 3/4
    files.append((fn,br[0][0]))
def run(v,fn):
    out=subprocess.run(['./vs%s'%v,fn,'3'],capture_output=True,text=True).stdout.strip().split('\n')[-1]
    return [int(m) for m in re.findall(r'V@(\d+)',out)]
print("dump  trueP(ms)  | version: Vs(ms) lines_wrong%  (window 2 = steady state; err tolerance 3 lines)")
tot={}
for v in ('3','4','5'):
    tot[v]=[]
for fn,p0 in files:
    row=fn.split('/')[-1]+" P=%.2f"%(p0/15360)
    for v in ('3','4','5'):
        Vs=run(v,fn)
        # truth in decoder terms: first broad start + det delay (13.5us=207 smp; fix5 + half line)
        delay=207 if v!='5' else 207+0.5*L
        Pt=p0+delay
        N=245760; bad=0; tot_l=0
        # decoded lines: from first V on
        ts=np.arange(Vs[0] if Vs else N, N, L)
        for t in ts:
            Vi=max([x for x in Vs if x<=t]); k=np.floor((t-Pt)/LEN); Pk=Pt+k*LEN
            err=(Pk-Vi)/L; err=(err+131.25)%262.5-131.25
            tot_l+=1; bad+= abs(err)>3
        nl=len(np.arange(0,N,L))
        pct=100.0*bad/nl if nl else 0; undrawn=100.0*(nl-tot_l)/nl
        tot[v].append((pct,undrawn))
        row+=" | v%s %s wrong %.0f%% undrawn %.0f%%"%(v,[round(x/15360,1) for x in Vs],pct,undrawn)
    print(row)
for v in tot: print("version",v,"mean wrong-placed lines %.1f%%  mean never-drawn %.1f%%  windows with >5%% wrong: %d/%d"%(np.mean([a for a,b in tot[v]]),np.mean([b for a,b in tot[v]]),sum(a>5 for a,b in tot[v]),len(tot[v])))
