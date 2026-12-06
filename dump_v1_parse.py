#!/usr/bin/env python3
"""
dump_v1_parse.py  -  Parse a DJI Sparrow2 'dump_v1' capture from iface 6 (EP 0x87).

Splits a raw capture into named memory regions using the documented framing:
    start : b"~!@#$^&Dump Data: "
    name  : "Name: <region>"            (e.g. CP_crash, DSP_crash, L1C_crash, AP_crash)
    end   : b"^@@^Dump end\n"
Each region's bytes (between the name header and the end marker) are written to
<out>/<name>.bin. These are snapshots of S2's RUNNING RAM, i.e. the DECRYPTED
image at its load address (CP 0x70000000, L1C 0x71000000, DSP 0x73200000, AP 0x400).

The exact header interleave is unconfirmed until a real dump is seen, so the parser
is deliberately tolerant: it anchors on the start and end markers and finds "Name:"
anywhere in the header. Run --selftest to confirm the framing logic before capture.

Usage:
  python3 -I dump_v1_parse.py capture.bin --out regions/
  python3 -I dump_v1_parse.py --selftest
"""
import argparse, re, sys
from pathlib import Path

START = b"~!@#$^&Dump Data: "
END   = b"^@@^Dump end\n"
NAME_RE = re.compile(rb"Name:\s*([A-Za-z0-9_.\-]+)")

def parse_stream(buf):
    """Yield (name, payload_bytes) for each dump record found in buf."""
    regions = []
    pos = 0
    idx = 0
    while True:
        s = buf.find(START, pos)
        if s < 0:
            break
        e = buf.find(END, s)
        if e < 0:
            # truncated final record — keep what we have, flag it
            body = buf[s + len(START):]
            m = NAME_RE.search(body[:256])
            name = m.group(1).decode() if m else f"region_{idx}"
            regions.append((name, None, "TRUNCATED (no end marker)"))
            break
        header_and_body = buf[s + len(START):e]
        m = NAME_RE.search(header_and_body[:256])
        if m:
            name = m.group(1).decode()
            payload = header_and_body[m.end():]
            payload = payload.lstrip(b"\r\n")          # drop the newline after the name line
        else:
            name = f"region_{idx}"
            payload = header_and_body
        regions.append((name, payload, "ok"))
        idx += 1
        pos = e + len(END)
    return regions

LOAD_ADDR = {"CP":"0x70000000","L1C":"0x71000000","DSP":"0x73200000","AP":"0x00000400","SCP":"0x62000000"}
def guess_addr(name):
    for k,v in LOAD_ADDR.items():
        if name.upper().startswith(k): return v
    return "?"

def run(path, outdir):
    buf = Path(path).read_bytes()
    regions = parse_stream(buf)
    if not regions:
        print(f"[!] no '{START.decode()}' markers found in {path} ({len(buf)} bytes) — "
              f"channel may have emitted nothing, or framing differs."); return
    outdir = Path(outdir); outdir.mkdir(parents=True, exist_ok=True)
    print(f"[ok] {len(regions)} region(s) in {path} ({len(buf)} bytes):")
    for name, payload, status in regions:
        if payload is None:
            print(f"    {name:14s} {status}"); continue
        fn = outdir / f"{name}.bin"; fn.write_bytes(payload)
        print(f"    {name:14s} {len(payload):>8} B  load~{guess_addr(name):>11}  -> {fn}  [{status}]")
    print("\nNext: load each *.bin in Ghidra at its load address (ARM, little-endian).")
    print("A CP/DSP region here is the decrypted firmware — no TBIE key needed to read it.")

def selftest():
    fake = bytearray()
    for name, size, fill in [("AP_crash",0x400,0x11),("CP_crash",0x1000,0x22),("DSP_crash",0x800,0x33)]:
        fake += START + f"Name: {name}\n".encode() + bytes([fill])*size + END
    fake += b"  trailing noise not a record  "
    regions = parse_stream(bytes(fake))
    exp = [("AP_crash",0x400),("CP_crash",0x1000),("DSP_crash",0x800)]
    ok = len(regions)==3 and all(regions[i][0]==exp[i][0] and len(regions[i][1])==exp[i][1] for i in range(3))
    for (n,p,st) in regions: print(f"  {n:14s} {len(p) if p else '-':>8} B  [{st}]")
    print("SELFTEST:", "PASS" if ok else "FAIL")
    return 0 if ok else 1

if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("capture", nargs="?")
    ap.add_argument("--out", default="dump_regions")
    ap.add_argument("--selftest", action="store_true")
    a = ap.parse_args()
    if a.selftest: sys.exit(selftest())
    if not a.capture: ap.error("give a capture file or --selftest")
    run(a.capture, a.out)
