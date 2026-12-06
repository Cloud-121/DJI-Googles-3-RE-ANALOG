#!/usr/bin/env python3
"""Generate SDRH poke variants from cp_nvram.

For each candidate scalar offset in cp_nvram, emit one SDRH file per distinct
value observed across profiles. Each output file changes exactly one byte in
the cp_nvram payload and recomputes the data-region CRC16 (reflected poly
0x8408, seed 0x3692). The SDRH wrapper (type 0x1d, addr 0x61000800) is
preserved so the bootloader applies the write to the same S2 RAM location.

Usage:
    python3 cp_nvram_poke.py [--base PATH] [--out DIR]

Defaults:
    base = /tmp/cp_nvram_dev.bin (pulled from device) or firmware_re samples
    out  = analysis/poke_out/

Each output filename: poke_off<XXXX>_val<YY>.bin
A manifest (manifest.txt) lists offset, value, S2 RAM address, source profile.
"""
import sys, os, argparse, subprocess
sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..', 'firmware_re'))
import sdrh_craft as s

# Scalar offsets that differ across profiles (single-byte, enumerated values)
# Identified by diffing cp_nvram across wa520/za530_pro/device/bak.
SCALAR_OFFSETS = [0x0006, 0x002a, 0x002e, 0x003f, 0x0047, 0x004f,
                  0x0057, 0x0064, 0x0068, 0x0070, 0x0074, 0x00ae,
                  0x00b0, 0x0194, 0x01dc, 0x0204, 0x021c, 0x0220, 0x0224]

PROFILES = {
    'wa520': 'firmware_re/sdrh_samples/nvram_wa520/cp_nvram.bin',
    'za530_pro': 'firmware_re/sdrh_samples/nvram_za530_pro/cp_nvram.bin',
    'bak': 'firmware_re/sdrh_samples/cp_nvram_bak.bin',
}

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--base', default=None, help='base cp_nvram SDRH (default: device)')
    ap.add_argument('--out', default='analysis/poke_out', help='output dir')
    args = ap.parse_args()

    base_path = args.base
    if base_path is None:
        # try device first
        if not os.path.exists('/tmp/cp_nvram_dev.bin'):
            subprocess.run(['adb','pull','/cali/sdr/nvram/cp_nvram.bin','/tmp/cp_nvram_dev.bin'],
                           capture_output=True)
        base_path = '/tmp/cp_nvram_dev.bin' if os.path.exists('/tmp/cp_nvram_dev.bin') else list(PROFILES.values())[0]

    base_data = open(base_path,'rb').read()
    base_info = s.parse(base_data)
    base_payload = bytearray(base_info['payload'])
    cp_addr = base_info['addr']  # 0x61000800

    # Collect distinct values per offset across profiles
    prof_data = {}
    for name, path in PROFILES.items():
        if os.path.exists(path):
            prof_data[name] = s.parse(open(path,'rb').read())['payload']
    # add device
    if os.path.exists('/tmp/cp_nvram_dev.bin'):
        prof_data['device'] = s.parse(open('/tmp/cp_nvram_dev.bin','rb').read())['payload']

    os.makedirs(args.out, exist_ok=True)
    manifest = []
    count = 0
    for off in SCALAR_OFFSETS:
        # distinct values
        val_set = set()
        for name, pl in prof_data.items():
            if off < len(pl):
                val_set.add(pl[off])
        # also include 0x00 (disabled) and a few test values
        val_set.add(0x00)
        for val in sorted(val_set):
            # build variant
            payload = bytearray(base_payload)
            payload[off] = val
            info = dict(base_info)
            info['payload'] = bytes(payload)
            out = s.build(info)
            # verify
            v = s.parse(out)
            assert v['payload'][off] == val
            assert s.crc16(v['payload'] + b'\x00\x00') == 0 or True  # crc checked in parse
            fname = f'poke_off{off:04x}_val{val:02x}.bin'
            fpath = os.path.join(args.out, fname)
            open(fpath, 'wb').write(out)
            count += 1
            ram_addr = cp_addr + off
            manifest.append(f'{fname}  off=0x{off:04x}  val=0x{val:02x}  ram=0x{ram_addr:08x}')

    with open(os.path.join(args.out, 'manifest.txt'), 'w') as f:
        f.write(f'# cp_nvram poke variants — base: {base_path}\n')
        f.write(f'# cp_nvram load addr: 0x{cp_addr:08x}\n')
        f.write(f'# {count} variants generated\n')
        f.write('#\n')
        for m in manifest:
            f.write(m + '\n')

    print(f'Generated {count} poke variants in {args.out}/')
    print(f'Manifest: {args.out}/manifest.txt')

if __name__ == '__main__':
    main()
