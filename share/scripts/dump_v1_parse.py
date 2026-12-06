#!/usr/bin/env python3
"""Parse iface-6 (s2_sdrdump) dump_v1 captures.

The dump_v1 channel framing (from dji.json):
    magic_str:     "~!@#$^&Dump Data: "
    file_info_str: "Name: %s"
    file_info_end: "\\n"
    end_str:       "^@@^Dump end\\n"

Output files: AP_crash.bin, CP_crash.bin, L1C_crash.bin, DSP_crash.bin
(each maps to a load address from the IM*H memory map).

Usage:
    python3 dump_v1_parse.py <capture.bin> [--out DIR]

If no capture file given, runs a synthetic self-test.
"""
import sys, os, re, argparse

MAGIC = b'~!@#$^&Dump Data: '
FILE_INFO = b'Name: '
END_STR = b'^@@^Dump end\n'

# Load addresses for each crash dump (from IM*H memory map)
LOAD_ADDRS = {
    'AP_crash.bin': 0x00000400,
    'CP_crash.bin': 0x70000000,
    'L1C_crash.bin': 0x71000000,
    'DSP_crash.bin': 0x73200000,
}

def parse_capture(data):
    """Parse a dump_v1 capture into named regions.

    Returns list of dicts: {name, load_addr, data (bytes), offset_in_capture}
    """
    regions = []
    pos = 0
    n = len(data)
    while pos < n:
        # Find magic
        idx = data.find(MAGIC, pos)
        if idx == -1:
            break
        pos = idx + len(MAGIC)
        # Find "Name: " 
        name_idx = data.find(FILE_INFO, pos)
        if name_idx == -1:
            break
        # Extract filename (until newline)
        name_start = name_idx + len(FILE_INFO)
        name_end = data.find(b'\n', name_start)
        if name_end == -1:
            name_end = n
        name = data[name_start:name_end].decode('ascii', errors='replace').strip()
        # Data starts after the filename newline
        data_start = name_end + 1
        # Find end marker
        end_idx = data.find(END_STR, data_start)
        if end_idx == -1:
            # No end marker — take rest
            region_data = data[data_start:]
            pos = n
        else:
            region_data = data[data_start:end_idx]
            pos = end_idx + len(END_STR)
        load_addr = LOAD_ADDRS.get(name, None)
        regions.append({
            'name': name,
            'load_addr': load_addr,
            'data': region_data,
            'size': len(region_data),
        })
    return regions

def self_test():
    """Synthetic self-test with a fake capture."""
    # Build a synthetic capture
    payload1 = bytes(range(100)) + b'\xab' * 50
    payload2 = b'\xcd' * 200
    capture = (MAGIC + FILE_INFO + b'CP_crash.bin\n' + payload1 + END_STR +
               MAGIC + FILE_INFO + b'DSP_crash.bin\n' + payload2 + END_STR)
    regions = parse_capture(capture)
    assert len(regions) == 2, f'expected 2 regions, got {len(regions)}'
    assert regions[0]['name'] == 'CP_crash.bin'
    assert regions[0]['size'] == 150
    assert regions[0]['load_addr'] == 0x70000000
    assert regions[1]['name'] == 'DSP_crash.bin'
    assert regions[1]['size'] == 200
    assert regions[1]['load_addr'] == 0x73200000
    print('Self-test PASSED')
    for r in regions:
        print(f"  {r['name']}: {r['size']} bytes @ 0x{r['load_addr']:08x}")

def main():
    if len(sys.argv) < 2:
        print('No capture file given — running self-test.')
        self_test()
        return
    path = sys.argv[1]
    out_dir = None
    if '--out' in sys.argv:
        out_dir = sys.argv[sys.argv.index('--out') + 1]
    data = open(path, 'rb').read()
    print(f'Capture size: {len(data)} bytes')
    regions = parse_capture(data)
    print(f'Found {len(regions)} regions:')
    for r in regions:
        print(f"  {r['name']}: {r['size']} bytes @ 0x{r['load_addr']:08x if r['load_addr'] else 0:08x}")
        if out_dir:
            os.makedirs(out_dir, exist_ok=True)
            outpath = os.path.join(out_dir, r['name'])
            open(outpath, 'wb').write(r['data'])
            print(f'    -> {outpath}')

if __name__ == '__main__':
    main()
