#!/usr/bin/env python3
"""Parse DJI IM*H (IMaH v2) firmware containers and probe published TBIE/UFIE keys.

Format per o-gs/dji-firmware-tools dji_imah_fwsig.py:
  ImgPkgHeader  = 192 bytes (0xC0)
  ImgChunkHeader= 32 bytes each (id[4], offset u32, size u32, attrib u32, address u64, reserved[8])
  RSA signature = signature_size bytes (384 for RSA-3072, zv900-era)
  payload       = payload_size bytes, AES-128-CTR (header_version 2)
    CTR key = AES-ECB(enc_key).decrypt(scram_key); IV = 16 zero bytes.
  encr_cksum  = (2^32 - bytesum(pkghead[encr_cksum=0] + chunks + enc_payload)) & 0xffffffff
  plain_cksum = bytesum(decrypted chunk data) & 0xffffffff   <-- definitive key oracle
"""
import sys, struct, math, importlib.util
from pathlib import Path
from Crypto.Cipher import AES

FW = Path("/home/cloud/.gemini/antigravity-cli/brain/2a729c6a-8810-4599-8a8f-54269469fa4c/scratch/sparrow2")
TOOLS = Path(__file__).parent / "dji-firmware-tools"

# import the keys dict from dji_imah_fwsig without running its main
spec = importlib.util.spec_from_file_location("fwsig", TOOLS / "dji_imah_fwsig.py")
fwsig = importlib.util.module_from_spec(spec)
sys.modules["fwsig"] = fwsig
spec.loader.exec_module(fwsig)
KEYS = fwsig.keys


def bytesum(buf, start=0):
    # DJI IMaH checksum: sum of 32-bit little-endian words (last partial word zero-padded)
    s = start
    n = len(buf) // 4
    for i in range(n):
        s += int.from_bytes(buf[i*4:i*4+4], "little")
    if n * 4 < len(buf):
        last = buf[n*4:] + bytes(4 - (len(buf) - n*4))
        s += int.from_bytes(last[:4], "little")
    return s & 0xFFFFFFFF


def entropy(buf):
    if not buf:
        return 0.0
    freq = [0] * 256
    for b in buf:
        freq[b] += 1
    n = len(buf)
    return -sum((c / n) * math.log2(c / n) for c in freq if c)


def parse(path):
    data = path.read_bytes()
    (magic, hver, size, reserved, header_size, sig_size, payload_size,
     target_size, os_, arch, comp, anti, auth_alg) = struct.unpack_from("<4sII4sIIIIBBBBI", data, 0)
    auth_key = data[0x28:0x2C].decode("latin1")
    enc_key = data[0x2C:0x30].decode("latin1")
    scram = data[0x30:0x40]
    name = data[0x40:0x60].split(b"\0")[0].decode("latin1")
    type_ = data[0x60:0x64]
    version, date, encr_cksum = struct.unpack_from("<III", data, 0x64)
    plain_cksum, chunk_num = struct.unpack_from("<II", data, 0x98)
    payload_digest = data[0xA0:0xC0]
    chunks = []
    off = 0xC0
    for i in range(chunk_num):
        cid, coff, csize, cattrib, caddr = struct.unpack_from("<4sIIIQ", data, off)
        chunks.append(dict(id=cid.decode("latin1"), offset=coff, size=csize,
                           attrib=cattrib, address=caddr))
        off += 32
    assert off == header_size, f"header_size {header_size:#x} != computed {off:#x}"
    payload = data[header_size + sig_size:]
    assert len(payload) == payload_size, f"payload len {len(payload)} != {payload_size}"
    # verify encr_cksum (no decryption needed)
    hdr_nosum = bytearray(data[:0xC0])
    struct.pack_into("<I", hdr_nosum, 0x6C, 0)
    s = bytesum(bytes(hdr_nosum))
    s = bytesum(data[0xC0:header_size], s)
    s = bytesum(payload, s)
    enc_ok = ((2**32 - s) & 0xFFFFFFFF) == encr_cksum
    return dict(name=name, hver=hver, size=size, header_size=header_size,
                sig_size=sig_size, payload_size=payload_size, auth_key=auth_key,
                enc_key=enc_key, scram=scram, version=version, date=date,
                encr_cksum=encr_cksum, enc_ok=enc_ok, plain_cksum=plain_cksum,
                chunk_num=chunk_num, chunks=chunks, payload=payload,
                payload_digest=payload_digest, type=type_)


def try_key(info, key):
    cipher = AES.new(key, AES.MODE_ECB)
    ctr_key = cipher.decrypt(info["scram"])
    # IMaH v2: single continuous AES-128-CTR stream over whole payload,
    # 12-byte zero nonce + 32-bit BE counter from 0 (== full 128-bit counter from 0)
    aes = AES.new(ctr_key, AES.MODE_CTR, nonce=b"", initial_value=0)
    plain = aes.decrypt(info["payload"])
    # plain_cksum = wordsum over each chunk's data + padding to 32-byte boundary
    s = 0
    for c in info["chunks"]:
        pad = (32 - c["size"] % 32) % 32
        s = bytesum(plain[c["offset"]:c["offset"] + c["size"] + pad], s)
    return plain, s == info["plain_cksum"], ctr_key


def main():
    imgs = sorted(FW.glob("*.img"))
    tbie = {k: v for k, v in KEYS.items() if k.startswith("TBIE") and isinstance(v, bytes)}
    ufie = {k: v for k, v in KEYS.items() if k.startswith("UFIE") and isinstance(v, bytes)}
    print(f"Published keys: {len(tbie)} TBIE, {len(ufie)} UFIE\n")
    for path in imgs:
        if path.read_bytes()[:4] != b"IM*H":
            print(f"=== {path.name} === (not IM*H; skipping - handled separately)\n")
            continue
        info = parse(path)
        print(f"=== {path.name} ===")
        print(f"  name={info['name']!r} hver={info['hver']} size={info['size']} "
              f"hdr={info['header_size']:#x} sig={info['sig_size']} payload={info['payload_size']}")
        print(f"  auth={info['auth_key']} enc={info['enc_key']} version={info['version']} "
              f"date={info['date']:#x} chunks={info['chunk_num']}")
        print(f"  encr_cksum={info['encr_cksum']:#010x} verified={info['enc_ok']}  "
              f"plain_cksum={info['plain_cksum']:#010x}")
        for c in info["chunks"]:
            print(f"    chunk id={c['id']!r} offset={c['offset']:#x} size={c['size']:#x} "
                  f"attrib={c['attrib']:#x} LOAD_ADDR={c['address']:#010x}")
        print(f"  payload entropy={entropy(info['payload'][:4096]):.3f} (8.0=random/encrypted)")
        # probe keys
        hit = None
        for kname, key in {**tbie, **ufie}.items():
            if len(key) != 16:
                continue
            plain, ok, ctr_key = try_key(info, key)
            if ok:
                hit = (kname, plain, ctr_key)
                break
        if hit:
            kname, plain, ctr_key = hit
            print(f"  *** DECRYPTED with {kname}! ctr_key={ctr_key.hex()}")
            print(f"      plain entropy={entropy(plain[:4096]):.3f} head={plain[:32].hex()}")
            out = Path(__file__).parent / "decrypted" / f"{info['name']}.bin"
            out.parent.mkdir(exist_ok=True)
            out.write_bytes(plain)
            print(f"      wrote {out}")
        else:
            print(f"  no published TBIE/UFIE key matches plain_cksum "
                  f"({len(tbie)+len(ufie)} tried) -> platform-specific key unknown")
        print()


if __name__ == "__main__":
    main()
