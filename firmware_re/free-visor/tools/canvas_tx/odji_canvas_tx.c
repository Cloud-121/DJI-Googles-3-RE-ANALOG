/* odji_canvas_tx - goggles-side canvas sender (freestanding aarch64, static, raw syscalls, no libc).
 * Reads /data/local/tmp/odji/sdr-canvas.bin (64-byte header, seq u32 at byte 12, then WxH u32 0xAARRGGBB LE),
 * converts to RGB565, compresses with the LZ4 *block format* (own small encoder written for this tool; the format is
 * the public LZ4 block spec, BSD-2, (c) Yann Collet, https://github.com/lz4/lz4 ) and writes records to stdout:
 *   u32 magic 'CTX1'(0x31585443) | u32 seq | u32 w | u32 h | 64 B canvas header | u32 clen | clen bytes LZ4 block
 *   (decompressed = w*h u16 LE RGB565, row-major).
 * Usage: odji_canvas_tx                 stream live canvas, a record per new seq
 *        odji_canvas_tx -f FILE [-n N]  test: send FILE N times (default 100) with seq bumped, no waiting;
 *                                       prints ms/frame and bytes/frame to stderr at the end
 * SPDX-License-Identifier: BSD-2-Clause (encoder follows the LZ4 block spec) */
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef unsigned long u64;
#define CANVAS "/data/local/tmp/odji/sdr-canvas.bin"
#define MAXPIX (1280 * 720) /* GUARD: static buffer size; frames with w*h above it are refused with exit 2 (never truncated), 2026-12-07 */
static long sc(long n, long a, long b, long c, long d) {
    register long x8 __asm__("x8") = n, x0 __asm__("x0") = a, x1 __asm__("x1") = b, x2 __asm__("x2") = c, x3 __asm__("x3") = d;
    __asm__ volatile("svc 0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3) : "memory", "cc");
    return x0;
}
void *memcpy(void *d, const void *s, unsigned long n) { u8 *a = d; const u8 *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, unsigned long n) { u8 *a = d; while (n--) *a++ = c; return d; }
static long openr(const char *p) { return sc(56, -100, (long)p, 0, 0); }
static long pr(long fd, void *b, long n, long off) { return sc(67, fd, (long)b, n, off); }
static void cl(long fd) { sc(57, fd, 0, 0, 0); }
static void sleep_ns(long ns) { long ts[2] = {0, ns}; sc(101, (long)ts, 0, 0, 0); }
static u64 now_ns(void) { long ts[2]; sc(113, 1, (long)ts, 0, 0); return (u64)ts[0] * 1000000000ul + ts[1]; }
static int wr_all(const void *bb, long n) { const u8 *b = bb; while (n > 0) { long r = sc(64, 1, (long)b, n, 0); if (r <= 0) return -1; b += r; n -= r; } return 0; }
static void err(const char *s) { long n = 0; while (s[n]) n++; sc(64, 2, (long)s, n, 0); }
static void errnum(u64 v) { char t[24]; int i = 23; t[i] = 0; do { t[--i] = '0' + v % 10; v /= 10; } while (v); err(t + i); }

static u16 pix[MAXPIX];
static u8 cbuf[MAXPIX * 2 + MAXPIX / 128 + 64];
static u32 htab[1 << 13];
static u8 frame[64 + MAXPIX * 4];

static inline u32 ld32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static u8 *emit(u8 *op, const u8 *lit, long ll, long off, long ml) { /* ml >= 4, or 0 = last literals only */
    u8 *tok = op++;
    if (ll >= 15) { long r = ll - 15; *tok = 15 << 4; while (r >= 255) { *op++ = 255; r -= 255; } *op++ = r; } else *tok = ll << 4;
    memcpy(op, lit, ll); op += ll;
    if (!ml) return op;
    op[0] = off; op[1] = off >> 8; op += 2;
    ml -= 4;
    if (ml >= 15) { long r = ml - 15; *tok |= 15; while (r >= 255) { *op++ = 255; r -= 255; } *op++ = r; } else *tok |= ml;
    return op;
}
/* LZ4 block encoder: greedy, one 8192-entry hash table, skip acceleration as in the reference "fast" mode */
static long lz4c(const u8 *src, long n, u8 *dst) {
    const u8 *ip = src, *anchor = src, *end = src + n;
    const u8 *mflimit = end - 12, *matchlimit = end - 5;
    u8 *op = dst;
    memset(htab, 0, sizeof htab);
    if (n >= 13) for (;;) {
        const u8 *match; u32 skip = 32;
        const u8 *fwd = ip + 1;
        ip = fwd;
        for (;;) {
            u32 h = (ld32(ip) * 2654435761u) >> 19;
            match = src + htab[h]; htab[h] = ip - src;
            if (match < ip && ip - match <= 65535 && ld32(match) == ld32(ip)) break;
            ip += skip++ >> 5;
            if (ip > mflimit) goto last;
        }
        while (ip > anchor && match > src && ip[-1] == match[-1]) { ip--; match--; }
        {
            long ml = 4; const u8 *a = ip + 4, *b = match + 4;
            while (a < matchlimit && *a == *b) { a++; b++; ml++; }
            op = emit(op, anchor, ip - anchor, ip - match, ml);
            ip = anchor = a;
        }
        if (ip > mflimit) break;
    }
last:
    op = emit(op, anchor, end - anchor, 0, 0);
    return op - dst;
}

static void to565(const u32 *s, u16 *d, long n) {
    for (long i = 0; i < n; i++) { u32 v = s[i]; d[i] = ((v >> 8) & 0xf800) | ((v >> 5) & 0x07e0) | ((v >> 3) & 0x1f); }
}

struct rec { u32 magic, seq, w, h; u32 hdr[16]; u32 clen; };
static struct rec R;
static u64 t_conv, t_comp; static u64 bytes_out;

/* convert + compress + write the frame in `frame` (header + argb); seq override if seqo != 0xffffffff */
static int send_frame(u32 seqo) {
    u32 *h = (u32 *)frame;
    if (h[0] != 0x5244534f) return 1;
    u32 w = h[1], hh = h[2];
    if (!w || !hh || (u64)w * hh > MAXPIX) { err("odji_canvas_tx: frame too big or bad header\n"); sc(93, 2, 0, 0, 0); }
    long n = (long)w * hh;
    u64 t0 = now_ns();
    to565((const u32 *)(frame + 64), pix, n);
    u64 t1 = now_ns();
    long cl_ = lz4c((const u8 *)pix, n * 2, cbuf);
    u64 t2 = now_ns();
    t_conv += t1 - t0; t_comp += t2 - t1;
    R.magic = 0x31585443; R.seq = seqo != 0xffffffffu ? seqo : h[3]; R.w = w; R.h = hh;
    memcpy(R.hdr, frame, 64); R.hdr[3] = R.seq; R.clen = cl_;
    if (wr_all(&R, sizeof R) || wr_all(cbuf, cl_)) return -1;
    bytes_out += sizeof R + cl_;
    return 0;
}

static long slurp(const char *path, u32 *seq) { /* whole canvas into frame[]; 0 ok, <0 error; retries on a torn read */
    for (int t = 0; t < 5; t++) {
        long fd = openr(path);
        if (fd < 0) return -1;
        u32 s0, s1; long got = pr(fd, frame, 64, 0);
        if (got != 64) { cl(fd); return -2; }
        s0 = ((u32 *)frame)[3];
        u32 w = ((u32 *)frame)[1], hh = ((u32 *)frame)[2];
        if (((u32 *)frame)[0] != 0x5244534f || !w || !hh || (u64)w * hh > MAXPIX) { cl(fd); return -3; }
        long want = (long)w * hh * 4, off = 0;
        while (off < want) { long r = pr(fd, frame + 64 + off, want - off, 64 + off); if (r <= 0) break; off += r; }
        got = pr(fd, &s1, 4, 12);
        cl(fd);
        if (off == want && got == 4 && s1 == s0) { *seq = s0; return 0; }
    }
    return -4;
}

static void peekseq_wait(u32 *last) { /* poll header seq until it differs from *last */
    for (;;) {
        long fd = openr(CANVAS);
        if (fd >= 0) { u32 h[4]; long g = pr(fd, h, 16, 0); cl(fd); if (g == 16 && h[0] == 0x5244534f && h[3] != *last) return; }
        sleep_ns(3000000);
    }
}

int main(int argc, char **argv) {
    const char *file = 0; long cnt = 100;
    for (int i = 1; i + 1 < argc; i += 2) {
        if (argv[i][1] == 'f') file = argv[i + 1];
        else if (argv[i][1] == 'n') { cnt = 0; for (const char *p = argv[i + 1]; *p; p++) cnt = cnt * 10 + (*p - '0'); }
    }
    if (file) {
        u32 s;
        if (slurp(file, &s)) { err("odji_canvas_tx: cannot read test file\n"); return 1; }
        u64 t0 = now_ns();
        for (long i = 0; i < cnt; i++) { if (send_frame(s + 1 + i)) return 1; }
        u64 dt = now_ns() - t0;
        err("frames "); errnum(cnt); err(" us/frame "); errnum(dt / 1000 / cnt); err(" (convert "); errnum(t_conv / 1000 / cnt);
        err(" compress "); errnum(t_comp / 1000 / cnt); err(") bytes/frame "); errnum(bytes_out / cnt); err("\n");
        return 0;
    }
    u32 last = 0xffffffffu;
    for (;;) {
        peekseq_wait(&last);
        u32 s;
        if (slurp(CANVAS, &s)) continue; /* torn/short read: the next poll retries (daemon was mid-write) */
        last = s;
        if (send_frame(0xffffffffu) < 0) return 0; /* stdout closed: viewer went away */
    }
}

__asm__(".globl _start\n_start:\n mov x0, sp\n and sp, x0, #-16\n bl cstart\n");
void cstart(long *sp) { int argc = sp[0]; char **argv = (char **)(sp + 1); sc(93, main(argc, argv), 0, 0, 0); for (;;) {} }
