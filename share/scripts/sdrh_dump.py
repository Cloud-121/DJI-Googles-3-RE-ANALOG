#!/usr/bin/env python3
"""Reverse the DJI SDRH container (unsigned Sparrow RAM-patch files).

Layout hypothesis (from hex):
  0x00 outer: 'SDRH' u32=0xfe u32=0 u32=total_file_size
  0x10 inner: 'SDRH' u32=type u32=load_addr u32=data_len
  0x20 table preamble: u32 magic(0x0103cc55) u32 a u32 b u32 c
  0x30 u32 (table checksum?)
  0x34 entries[20 bytes]: f0, addr, off, len, f4
  data starts at filesize - inner.data_len
Goal: identify f0/f4 checksum algorithm so we can craft valid SDRH files.
"""
import struct, binascii, sys
from pathlib import Path

FW = Path("/home/cloud/.gemini/antigravity-cli/brain/2a729c6a-8810-4599-8a8f-54269469fa4c/scratch/sparrow2")
FILES = ["amt.bin", "pwr.bin", "cp_nvram.bin", "rf_nvram.bin", "ipc.bin", "share_info.bin"]


def crc16(data, poly, init, refin, refout, xorout):
    def reflect(v, w):
        r = 0
        for i in range(w):
            if v & (1 << i):
                r |= 1 << (w - 1 - i)
        return r
    crc = init
    for b in data:
        if refin:
            b = reflect(b, 8)
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ poly) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    if refout:
        crc = reflect(crc, 16)
    return crc ^ xorout


CRC16_CATALOG = {
    "CCITT-FALSE": (0x1021, 0xFFFF, False, False, 0x0000),
    "XMODEM":      (0x1021, 0x0000, False, False, 0x0000),
    "KERMIT":      (0x1021, 0x0000, True, True, 0x0000),
    "MODBUS":      (0x8005, 0xFFFF, True, True, 0x0000),
    "ARC/IBM":     (0x8005, 0x0000, True, True, 0x0000),
    "MAXIM":       (0x8005, 0x0000, True, True, 0xFFFF),
    "USB":         (0x8005, 0xFFFF, True, True, 0xFFFF),
    "DNP":         (0x3D65, 0x0000, True, True, 0xFFFF),
    "RIELLO":      (0x1021, 0xB2AA, True, True, 0x0000),
    "TMS37157":    (0x1021, 0x89EC, True, True, 0x0000),
    "AUG-CCITT":   (0x1021, 0x1D0F, False, False, 0x0000),
    "GENIBUS":     (0x1021, 0xFFFF, False, False, 0xFFFF),
    "MCRF4XX":     (0x1021, 0xFFFF, True, True, 0x0000),
    "PROFIBUS":    (0x1DCF, 0xFFFF, False, False, 0xFFFF),
}


def wordsum(buf):
    s = 0
    n = len(buf) // 4
    for i in range(n):
        s += int.from_bytes(buf[i*4:i*4+4], "little")
    if n*4 < len(buf):
        last = buf[n*4:] + bytes(4 - (len(buf)-n*4))
        s += int.from_bytes(last[:4], "little")
    return s & 0xFFFFFFFF


def bytesum(buf):
    return sum(buf) & 0xFFFFFFFF


def candidates(region):
    """Return dict of name->value checksum hypotheses for a byte region."""
    out = {}
    out["wordsum32"] = wordsum(region)
    out["wordsum16"] = wordsum(region) & 0xFFFF
    out["bytesum32"] = bytesum(region)
    out["bytesum16"] = bytesum(region) & 0xFFFF
    out["crc32"] = binascii.crc32(region) & 0xFFFFFFFF
    out["crc32_lo16"] = binascii.crc32(region) & 0xFFFF
    for name, params in CRC16_CATALOG.items():
        out["crc16_" + name] = crc16(region, *params)
    return out


def main():
    for fn in FILES:
        data = (FW / fn).read_bytes()
        omagic, o_fe, o_zero, o_total = struct.unpack_from("<4sIII", data, 0)
        imagic, itype, iaddr, ilen = struct.unpack_from("<4sIII", data, 0x10)
        data_start = len(data) - ilen
        print(f"=== {fn} ({len(data)} bytes) ===")
        print(f"  outer: magic={omagic} fe={o_fe:#x} total={o_total} (match={o_total==len(data)})")
        print(f"  inner: type={itype:#x} addr={iaddr:#010x} len={ilen:#x} data_start={data_start:#x}")
        if imagic == b"SDRH" and itype == 6:
            print("  (share_info uses SBHJ sub-structure; dumping words)")
        # dump table region as words
        print(f"  table region 0x20..{data_start:#x}:")
        for off in range(0x20, data_start, 4):
            w = struct.unpack_from("<I", data, off)[0]
            print(f"    {off:#05x}: {w:#010x}")
        # entry hypothesis: 20-byte entries at 0x34
        print("  entries (20B @0x34): f0 / addr / off / len / f4")
        entries = []
        off = 0x34
        while off + 20 <= data_start:
            f0, addr, o, ln, f4 = struct.unpack_from("<IIIII", data, off)
            if addr == 0 and ln == 0 and f0 == 0:
                break
            entries.append((off, f0, addr, o, ln, f4))
            print(f"    @{off:#05x}: {f0:#010x} {addr:#010x} off={o:#x} len={ln:#x} {f4:#010x}")
            off += 20
        # checksum hunt for first entry
        if entries:
            eoff, f0, addr, o, ln, f4 = entries[0]
            chunk = data[data_start + o: data_start + o + ln]
            regions = {
                "chunk_data": chunk,
                "inner_hdr": data[0x10:0x20],
                "outer_hdr": data[0x00:0x10],
                "entry20": data[eoff:eoff+20],
                "preamble16": data[0x20:0x30],
                "hdr_0x00_0x34": data[0x00:0x34],
                "hdr_all": data[0x00:data_start],
            }
            print(f"  checksum hunt: f0={f0:#010x} (lo16={f0&0xffff:#06x})  f4={f4:#010x} (lo16={f4&0xffff:#06x})")
            for rname, region in regions.items():
                cands = candidates(region)
                for cname, val in cands.items():
                    if val == f0 or val == (f0 & 0xFFFF) or val == f4 or val == (f4 & 0xFFFF):
                        print(f"    MATCH {rname}.{cname} = {val:#x}")
        print()


if __name__ == "__main__":
    main()
