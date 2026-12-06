#!/usr/bin/env python3
"""
cp_nvram_poke.py  -  Path 6 fuzz-file generator for DJI Sparrow2 cp_nvram.

Generates valid SDRH cp_nvram images with one payload byte changed at a time,
CRC recomputed, so each can be dropped into /cali/sdr/nvram/cp_nvram.bin and
flashed on an S2 sysreboot. Sweep space = the values actually observed at each
offset across the shipped per-drone profiles (known-valid alternatives), so you
are interpolating between real configs rather than poking random bytes.

SDRH format + CRC are reproduced from sdrh_craft.py (poly 0x8408, seed 0x3692).
Self-contained: does not import anything from the bundle.

Usage:
  python3 -I cp_nvram_poke.py --base <cp_nvram.bin> --profiles <dir-with-nvram_*/> --out <dir>
Produces <out>/*.bin + <out>/manifest.csv + prints an on-device runbook.
"""
import argparse, struct, csv, sys
from pathlib import Path

MAGIC = 0x0103CC55; CRC_SEED = 0x3692; CRC_POLY = 0x8408

def crc16(data, seed=CRC_SEED):
    c = seed
    for b in data:
        c ^= b
        for _ in range(8):
            c = (c >> 1) ^ CRC_POLY if c & 1 else c >> 1
    return c

def align16(n): return (n + 15) & ~15

def parse(data):
    omagic,_fe,_z,total = struct.unpack_from("<4sIII", data, 0)
    imagic,itype,iaddr,ilen = struct.unpack_from("<4sIII", data, 0x10)
    magic,a,b,c,w30 = struct.unpack_from("<IIIII", data, 0x20)
    assert omagic==b"SDRH" and imagic==b"SDRH" and magic==MAGIC, "not an SDRH file"
    assert (magic^a^b^c)==w30, "preamble XOR mismatch"
    ds = 0x20 + c
    region = data[ds:ds+ilen]
    assert crc16(region)==0, "data CRC16 nonzero (corrupt base)"
    return dict(type=itype, addr=iaddr, ilen=ilen, a=a, b=b, c=c, ds=ds,
                payload=bytearray(region[:-2]), total=total, raw=data)

def build(info, payload):
    ds = info["ds"]
    region = bytes(payload) + struct.pack("<H", crc16(bytes(payload)))
    out = bytearray(info["raw"][:ds])          # keep header+entries verbatim
    assert len(out) == ds
    out += region
    out += b"SDRH" + bytes(12)
    # fix outer total_size in case lengths match (they do for same-size payload)
    struct.pack_into("<I", out, 0x0C, len(out))
    return bytes(out)

# --- candidate scalar offsets (FILE offsets), from cross-profile diff ---
# single-byte enumerated knobs that swing per drone profile = band/channel/mode
SCALAR_OFFSETS = [0x56,0x58,0x7a,0x7e,0xb0,0xc1,0xc6,0xfe,0x1e4,0x22c,0x274]
# excluded on purpose: 0x64/0x258/0x278 (20B link keys), 0x1fe ("RTK2/3" ascii tag)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--base", required=True)
    ap.add_argument("--profiles", required=True, help="dir containing nvram_*/cp_nvram.bin")
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    base = Path(a.base).read_bytes()
    info = parse(base)
    # self-test: rebuild base byte-exact
    assert build(info, info["payload"]) == base, "round-trip of base failed"
    print(f"[ok] base parsed: type={info['type']:#x} addr={info['addr']:#010x} "
          f"len={info['ilen']:#x} data_start={info['ds']:#x}; round-trip EXACT")

    # gather observed values per offset across profiles
    prof = {}
    for p in sorted(Path(a.profiles).glob("nvram_*/cp_nvram.bin")):
        prof[p.parent.name] = p.read_bytes()
    print(f"[ok] profiles: {', '.join(prof) or '(none found)'}")

    outdir = Path(a.out); outdir.mkdir(parents=True, exist_ok=True)
    rows = []
    for off in SCALAR_OFFSETS:
        poff = off - info["ds"]                 # offset within payload
        if not (0 <= poff < len(info["payload"])):
            print(f"[skip] {off:#x} outside payload"); continue
        cur = info["payload"][poff]
        seen = {cur}
        for name, pdata in prof.items():
            if off < len(pdata): seen.add(pdata[off])
        ram = info["addr"] + poff
        for v in sorted(seen - {cur}):
            pl = bytearray(info["payload"]); pl[poff] = v
            fn = f"cp_nvram_off{off:04x}_val{v:02x}.bin"
            (outdir/fn).write_bytes(build(info, pl))
            rows.append([fn, f"{off:#x}", f"{ram:#010x}", f"{cur:#04x}", f"{v:#04x}",
                         ",".join(f"{x:#04x}" for x in sorted(seen))])
    with open(outdir/"manifest.csv","w",newline="") as f:
        w = csv.writer(f); w.writerow(["file","file_off","s2_ram_addr","stock_val","test_val","values_seen"])
        w.writerows(rows)
    print(f"[ok] wrote {len(rows)} fuzz files + manifest.csv to {outdir}")
    print("\n--- on-device runbook (per file) ---")
    print("  adb push <file> /cali/sdr/nvram/cp_nvram.bin")
    print("  dji_mb_ctrl ... sysreboot   # -g 14 -t 4 -s 0 -c 0x0B  (re-flash S2)")
    print("  modem_info.sh cps ; modem_info.sh temperature ; modem_info.sh leakage")
    print("  # capture iface 6 (EP 0x87) AND iface 7 throughout; log cp/sdr state")
    print("  cp /cali/sdr/nvram/cp_nvram_bak.bin /cali/sdr/nvram/cp_nvram.bin  # RESTORE, then sysreboot")
    print("  # watch for: cp state != SEARCH, iface6 bytes>0, new freq/bw on iface7, sdr state change")

if __name__ == "__main__":
    main()
