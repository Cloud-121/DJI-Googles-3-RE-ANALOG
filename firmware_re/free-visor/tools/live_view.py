#!/usr/bin/env python3
"""Live window of the goggles' analog decoder picture on the PC.
Streams /data/local/tmp/odji/sdr-canvas.bin over ONE persistent adb stream (goggles side: gzip -1 only when the file
mtime changed; PC side: background thread, the window never blocks on adb) (same layout as canvas2ppm.py:
64-byte header + 640x360 u32 0xAARRGGBB LE) and shows it 2x with a status line.
Read-only on the goggles. Keys: S = save snapshot to captures/live_snaps/, F = fullscreen, Q/Esc = quit.
Shows STALE when the canvas sequence stops moving (daemon stopped, e.g. during an I/Q capture)."""
import os, struct, subprocess, time, hashlib, threading, zlib
try:
    import lz4.block as lz4block  # fast path only; without it the gzip path below is used
except ImportError:
    lz4block = None
import numpy as np
import pygame

CANVAS = '/data/local/tmp/odji/sdr-canvas.bin'
DAEMON = '/data/local/tmp/s2_sdr_daemon'
TX = '/data/local/tmp/odji_canvas_tx'  # optional goggles-side sender (tools/canvas_tx/): LZ4 RGB565 records, ~3x fewer bytes than gzip
_v = np.arange(65536, dtype=np.uint32)  # RGB565 -> 0xFFRRGGBB (low bits replicated so white stays white)
_r, _g, _b = (_v >> 11) & 31, (_v >> 5) & 63, _v & 31
LUT565 = (0xFF000000 | (((_r << 3) | (_r >> 2)) << 16) | (((_g << 2) | (_g >> 4)) << 8) | ((_b << 3) | (_b >> 2))).astype('<u4')
SNAPS = os.path.expanduser('~/odji_live_snaps')
KNOWN = {}  # sha256 prefix -> name, filled from the BIN_DIR folder


def adb_bytes(cmd):
    # goggles unplugged/asleep -> empty, the window says so and keeps trying
    try:
        return subprocess.run(['adb', 'exec-out', cmd], capture_output=True, timeout=5).stdout
    except subprocess.TimeoutExpired:
        return b''


def load_known():
    d = os.environ.get('BIN_DIR', os.path.expanduser('~/odji_bin'))
    for f in os.listdir(d) if os.path.isdir(d) else []:
        p = os.path.join(d, f)
        if os.path.isfile(p):
            KNOWN[hashlib.sha256(open(p, 'rb').read()).hexdigest()[:12]] = f.replace('s2_sdr_daemon.', '')


def which_build():
    out = adb_bytes('sha256sum %s 2>/dev/null' % DAEMON).decode(errors='replace').split()
    if not out:
        return '?'
    return KNOWN.get(out[0][:12], 'unknown ' + out[0][:8])


class Frames:
    """Background reader: one persistent `adb exec-out` loop on the goggles gzips the canvas each time its mtime
    changes (toybox stat/gzip, nothing installed); concatenated gzip members are split here with zlib.
    Keeps only the newest frame. `connected` is False while adb is down or the goggles are absent."""
    SH = ('last=; while :; do m=$(stat -c %%y %s 2>/dev/null); '
          'if [ -n "$m" ] && [ "$m" != "$last" ]; then last=$m; gzip -1 -c %s; else sleep 0.02; fi; done') % (CANVAS, CANVAS)

    def __init__(self):
        self.lock = threading.Lock()
        self.data, self.n, self.connected = None, 0, False
        threading.Thread(target=self.run, daemon=True).start()

    def get(self):
        with self.lock:
            return self.data, self.n, self.connected

    def tx_present(self):
        try:
            r = subprocess.run(['adb', 'shell', 'test -x %s && echo y' % TX], capture_output=True, timeout=5)
            return b'y' in r.stdout
        except (OSError, subprocess.SubprocessError):
            return False

    def run_tx(self, p):
        """Read odji_canvas_tx records: magic 'CTX1', seq, w, h, 64 B header, clen, LZ4 block of w*h RGB565."""
        def rd(n):
            out = bytearray()
            while len(out) < n:
                c = p.stdout.read(n - len(out))
                if not c:
                    raise EOFError
                out += c
            return bytes(out)
        while True:
            r = rd(84)
            magic, seq, w, h = struct.unpack_from('<4I', r, 0)
            clen = struct.unpack_from("<I", r, 80)[0]
            if magic != 0x31585443 or w * h > 1280 * 720 or clen > w * h * 2 + 4096:
                raise OSError('bad record')
            raw = lz4block.decompress(rd(clen), uncompressed_size=w * h * 2)
            argb = LUT565[np.frombuffer(raw, '<u2')]
            b = r[16:80] + argb.tobytes()
            with self.lock:
                self.data, self.n, self.connected = b, self.n + 1, True

    def run(self):
        while True:
            p = None
            try:
                if lz4block is not None and self.tx_present():
                    p = subprocess.Popen(['adb', 'exec-out', TX], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, bufsize=0)
                    self.run_tx(p)  # runs until adb dies; falls to the reconnect below
                    continue
                p = subprocess.Popen(['adb', 'exec-out', self.SH], stdout=subprocess.PIPE,
                                     stderr=subprocess.DEVNULL, bufsize=0)
                d = zlib.decompressobj(31)
                parts = []
                while True:
                    c = p.stdout.read(65536)
                    if not c:
                        break
                    while c:
                        parts.append(d.decompress(c))
                        if not d.eof:
                            break
                        c, d = d.unused_data, zlib.decompressobj(31)
                        b = b''.join(parts)
                        parts = []
                        if len(b) >= 64 and struct.unpack_from('<I', b, 0)[0] == 0x5244534f:
                            w, h = struct.unpack_from('<2I', b, 4)
                            if len(b) >= 64 + w * h * 4:
                                with self.lock:
                                    self.data, self.n, self.connected = b, self.n + 1, True
            except (OSError, EOFError, zlib.error, getattr(lz4block, 'LZ4BlockError', OSError)):  # GUARD: adb died or a cut/garbled gzip member (cable pulled mid-frame): reconnect in 1 s, 2026-12-07
                pass
            finally:
                if p:
                    p.kill()
                with self.lock:
                    self.connected = False
            time.sleep(1)


class Build:
    """Daemon sha256 every 5 s in its own thread (separate short adb call)."""
    def __init__(self):
        self.name = '?'
        threading.Thread(target=self.run, daemon=True).start()

    def run(self):
        while True:
            self.name = which_build()
            time.sleep(5)


def main():
    load_known()
    pygame.init()
    scr = pygame.display.set_mode((1280, 760), pygame.RESIZABLE)
    pygame.display.set_caption('Goggles 3 analog - live')
    font = pygame.font.SysFont('monospace', 18)
    frames_src, bld, clock = Frames(), Build(), pygame.time.Clock()
    last_n, last_seq, last_move = 0, None, 0
    frames, fps_t, fps = 0, time.time(), 0.0
    dec_seq0, dec_t0, dec_fps = None, None, 0.0  # decoder rate = seq advance / time between the two frames that carried those seqs
    last_seq_t = None  # PC time the newest seq arrived
    surf, scaled, scaled_key, hdr = None, None, None, None
    while True:
        build = bld.name
        for e in pygame.event.get():
            if e.type == pygame.QUIT or (e.type == pygame.KEYDOWN and e.key in (pygame.K_q, pygame.K_ESCAPE)):
                return
            if e.type == pygame.KEYDOWN and e.key == pygame.K_f:
                pygame.display.toggle_fullscreen()
            if e.type == pygame.KEYDOWN and e.key == pygame.K_s and surf is not None:
                os.makedirs(SNAPS, exist_ok=True)
                fn = os.path.join(SNAPS, time.strftime('%H%M%S') + '_' + build.replace(' ', '_') + '.png')
                pygame.image.save(surf, fn)
                print('saved', fn)
        now = time.time()
        b, n, connected = frames_src.get()
        if n != last_n and b is not None:
            last_n = n
            f = struct.unpack_from('<16I', b, 0)
            w, h = f[1], f[2]
            # u32 0xAARRGGBB little-endian = bytes B,G,R,A: hand the buffer to SDL directly, no numpy unpack
            surf = pygame.image.frombuffer(b[64:64 + w * h * 4], (w, h), 'BGRA').convert()
            scaled_key, hdr = None, f
            if f[3] != last_seq:
                last_seq, last_move, last_seq_t = f[3], now, now
                frames += 1
        info = 'waiting for goggles (not connected, or decoder not started yet)'
        if hdr is not None and connected:
            sig = struct.unpack('<i', struct.pack('<I', hdr[6]))[0]
            stale = now - last_move > 1.0
            info = '%s  %d MHz  sig %d dB  ant %d  hsync %d  decoder %.1f / shown %.1f fps%s' % (
                build, hdr[5], sig, hdr[7], hdr[8], dec_fps, fps, '   STALE (daemon not updating)' if stale else '')
        if now - fps_t >= 1.0:
            if last_seq is not None:
                # divide by the time between the frames that carried the seqs, not by the 1 s tick: a 1 s stall in the
                # PC stream used to show up as ~2x the real rate on the next tick (a window reading of "46 fps" at a real ~22)
                if dec_seq0 is not None and last_seq_t is not None and last_seq_t > dec_t0:
                    dec_fps = ((last_seq - dec_seq0) & 0xffffffff) / (last_seq_t - dec_t0)
                elif now - last_move > 1.0:
                    dec_fps = 0.0
                dec_seq0, dec_t0 = last_seq, last_seq_t
            fps, frames, fps_t = frames / (now - fps_t), 0, now
            if os.environ.get('LIVE_VIEW_LOG'):  # test aid: print fps each second
                print('fps %.1f' % fps, flush=True)
        W, H = scr.get_size()
        scr.fill((0, 0, 0))
        if surf is not None:
            ph = H - 30
            pw = min(W, ph * 16 // 9)
            if scaled_key != pw:  # scale only on a new frame or a resize
                scaled, scaled_key = pygame.transform.smoothscale(surf, (pw, pw * 9 // 16)), pw
            scr.blit(scaled, ((W - pw) // 2, 0))
        scr.blit(font.render(info + '   [S] snapshot  [F] fullscreen  [Q] quit', True, (230, 230, 230)), (8, H - 26))
        pygame.display.flip()
        clock.tick(60)


if __name__ == '__main__':
    main()
