#!/usr/bin/env python3
"""Analyze AMT blob structure: extract non-zero fields, compare across samples."""
import sys, os
sys.path.insert(0, 'firmware_re')
import sdrh_craft as s

def load_amt(path):
    data = open(path,'rb').read()
    info = s.parse(data)
    return info, info['payload']

# Device amt
info, payload = load_amt('/tmp/amt.bin')
print(f"AMT: type={info['type']:#x} addr={info['addr']:#x} data_len={info['len']:#x} payload={len(payload)}")
# Save payload
open('analysis/amt_payload.bin','wb').write(payload)

# Non-zero regions
regions=[]
i=0; n=len(payload)
while i<n:
    if payload[i]!=0:
        start=i
        while i<n and payload[i]!=0: i+=1
        regions.append((start,i))
    else: i+=1
print(f"\nNon-zero regions: {len(regions)}")
for st,en in regions[:40]:
    chunk=payload[st:en]
    print(f"  0x{st:06x}..0x{en:06x} len={en-st:4d}  hex={chunk[:32].hex(' ')}")
if len(regions)>40:
    print(f"  ... ({len(regions)-40} more)")

# cp_nvram comparison across profiles
print("\n=== cp_nvram cross-profile diff ===")
profiles = {
    'wa520': 'firmware_re/sdrh_samples/nvram_wa520/cp_nvram.bin',
    'za530_pro': 'firmware_re/sdrh_samples/nvram_za530_pro/cp_nvram.bin',
    'bak': 'firmware_re/sdrh_samples/cp_nvram_bak.bin',
}
# device cp_nvram
import subprocess
subprocess.run(['adb','pull','/cali/sdr/nvram/cp_nvram.bin','/tmp/cp_nvram_dev.bin'], check=False, capture_output=True)
profiles['device'] = '/tmp/cp_nvram_dev.bin'
cp_data = {}
for name,path in profiles.items():
    if os.path.exists(path):
        info2,pl = load_amt(path) if False else (s.parse(open(path,'rb').read()), s.parse(open(path,'rb').read())['payload'])
        cp_data[name]=pl
        print(f"  {name}: payload len {len(pl)}")
# Diff all pairs
names=list(cp_data.keys())
for i in range(len(names)):
    for j in range(i+1,len(names)):
        a=cp_data[names[i]]; b=cp_data[names[j]]
        diffs=[k for k in range(min(len(a),len(b))) if a[k]!=b[k]]
        print(f"\n  {names[i]} vs {names[j]}: {len(diffs)} differing bytes")
        for k in diffs[:30]:
            print(f"    off 0x{k:04x}: {names[i]}=0x{a[k]:02x} {names[j]}=0x{b[k]:02x}")
        if len(diffs)>30:
            print(f"    ... ({len(diffs)-30} more)")
