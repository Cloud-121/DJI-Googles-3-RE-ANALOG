#!/usr/bin/env python3
"""Convert OpenDJI sdr-canvas.bin (64-byte header + 640x360 u32 0xAARRGGBB LE) to a binary PPM.
Layout from s2_sdr_daemon.c:140-151 (struct sdr_canvas_hdr, magic 0x5244534f "OSDR") and :516-519.
Usage: canvas2ppm.py in.bin out.ppm   (prints header fields; offline, touches no hardware)"""
import struct, sys
b = open(sys.argv[1], 'rb').read()
f = struct.unpack_from('<16I', b, 0)
assert f[0] == 0x5244534f, 'bad magic %08x' % f[0]
w, h = f[1], f[2]
print('seq=%d mode=%d(0 dig,1 analog,2 scan) freq=%d MHz sig=%d dB ant=%d hsync=%d' %
      (f[3], f[4], f[5], struct.unpack('<i', struct.pack('<I', f[6]))[0], f[7], f[8]))
px = struct.unpack_from('<%dI' % (w * h), b, 64)
out = bytearray()
for p in px:
    out += bytes(((p >> 16) & 255, (p >> 8) & 255, p & 255))
open(sys.argv[2], 'wb').write(b'P6\n%d %d\n255\n' % (w, h) + out)
