#!/usr/bin/env python3
"""DJI SDRH (Sparrow RAM-patch / NVRAM) container parser + crafter.

Format (fully reversed from dji_sdrs_agent sa_nvram.c + empirical verification):
  0x00 outer 'SDRH', u32=0xfe, u32=0, u32=total_size
  0x10 inner 'SDRH', u32=type, u32=load_addr, u32=data_len
  0x20 preamble: u32 magic=0x0103cc55, u32 a, u32 b, u32 c=command_len
  0x30 w30 = magic ^ a ^ b ^ c                      (XOR integrity, checked by sa_get_nvram_command_len)
  0x34 entries[n] x 20B: f0, addr, off, len, f4     (command region 16B-aligned; c = align16(20+20n))
  0x20+c  data[data_len]: payload + 2B CRC16 (reflected poly 0x8408, seed 0x3692, LE)
          => crc16_refl(data_region) == 0           (checked by check_nvram_file / duss_util_crc16_verify)
  footer 16B: 'SDRH' + 12 zero bytes
  total_size = (0x20+c) + data_len + 16

f0/f4 are data-INDEPENDENT structural descriptors (f4 byte2 = ceil(len/0x10000),
byte3 ~ addr bank; lo16 = K-off). Not validated by the E3T side; preserved when crafting.
"""
import struct
from pathlib import Path

MAGIC = 0x0103CC55
CRC_SEED = 0x3692
CRC_POLY = 0x8408  # reflected 0x1021


def crc16(data, seed=CRC_SEED):
    c = seed
    for b in data:
        c ^= b
        for _ in range(8):
            c = (c >> 1) ^ CRC_POLY if c & 1 else c >> 1
    return c


def crc16_append(payload):
    """Return payload + LE CRC16 such that crc16(result) == 0 (duss_util_crc16_append)."""
    return payload + struct.pack("<H", crc16(payload))


def align16(n):
    return (n + 15) & ~15


def parse(data):
    omagic, o_fe, o_zero, o_total = struct.unpack_from("<4sIII", data, 0)
    imagic, itype, iaddr, ilen = struct.unpack_from("<4sIII", data, 0x10)
    magic, a, b, c, w30 = struct.unpack_from("<IIIII", data, 0x20)
    assert omagic == b"SDRH" and imagic == b"SDRH" and magic == MAGIC
    assert (magic ^ a ^ b ^ c) == w30, "preamble XOR mismatch"
    data_start = 0x20 + c
    # entry count from command region: c = align16(20 + 20n) -> solve n
    n = None
    for k in range(0, 64):
        if align16(20 + 20 * k) == c:
            n = k
            break
    entries = []
    if n:
        for i in range(n):
            f0, addr, off, ln, f4 = struct.unpack_from("<IIIII", data, 0x34 + 20 * i)
            entries.append(dict(f0=f0, addr=addr, off=off, len=ln, f4=f4))
    region = data[data_start:data_start + ilen]
    assert crc16(region) == 0, "data CRC16 mismatch"
    footer = data[data_start + ilen:]
    assert footer[:4] == b"SDRH" and len(footer) == 16
    return dict(type=itype, addr=iaddr, len=ilen, a=a, b=b, c=c, w30=w30,
                entries=entries, payload=region[:-2], crc=struct.unpack_from("<H", region, len(region) - 2)[0],
                data_start=data_start, total=o_total)


def build(info, payload=None):
    """Rebuild an SDRH file. payload defaults to info['payload']. Recomputes w30 + data CRC."""
    payload = info["payload"] if payload is None else payload
    n = len(info["entries"])
    c = align16(20 + 20 * n)
    a, b = info["a"], info["b"]
    w30 = MAGIC ^ a ^ b ^ c
    region = crc16_append(payload)
    data_start = 0x20 + c
    total = data_start + len(region) + 16
    out = bytearray()
    out += struct.pack("<4sIII", b"SDRH", 0xFE, 0, total)
    out += struct.pack("<4sIII", b"SDRH", info["type"], info["addr"], len(region))
    out += struct.pack("<IIIII", MAGIC, a, b, c, w30)
    for e in info["entries"]:
        out += struct.pack("<IIIII", e["f0"], e["addr"], e["off"], e["len"], e["f4"])
    out += bytes(data_start - len(out))  # pad command region to 16B alignment
    out += region
    out += b"SDRH" + bytes(12)
    assert len(out) == total
    return bytes(out)


def roundtrip_test():
    FW = Path("/home/cloud/.gemini/antigravity-cli/brain/2a729c6a-8810-4599-8a8f-54269469fa4c/scratch/sparrow2")
    S = Path(__file__).parent / "sdrh_samples"
    files = [FW / f for f in ["amt.bin", "pwr.bin", "cp_nvram.bin", "rf_nvram.bin", "ipc.bin"]]
    files += [S / f for f in ["cp_nvram_bak.bin", "rf_nvram_bak.bin", "amt_bak.bin"]]
    files += [S / "nvram_wa520/cp_nvram.bin", S / "nvram_za530_pro/cp_nvram.bin"]
    ok = 0
    for p in files:
        data = p.read_bytes()
        info = parse(data)
        rebuilt = build(info)
        match = rebuilt == data
        ok += match
        print(f"  {p.name:24s} entries={len(info['entries'])} type={info['type']:#x} "
              f"addr={info['addr']:#010x} len={info['len']:#x} roundtrip={'EXACT' if match else 'DIFF'}")
        if not match:
            for i in range(min(len(data), len(rebuilt))):
                if data[i] != rebuilt[i]:
                    print(f"    first diff at {i:#x}: orig={data[i]:#x} new={rebuilt[i]:#x}")
                    break
    print(f"\n{ok}/{len(files)} files reproduced byte-exactly.")


if __name__ == "__main__":
    roundtrip_test()
