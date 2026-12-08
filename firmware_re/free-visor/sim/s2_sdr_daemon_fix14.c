/*
 * s2_sdr_daemon_v2.c — Freestanding aarch64 Sparrow2 Internal SDR Engine (v2 draft).
 *
 * Clean-room MIT improvements over OpenDJI sdr/s2_sdr_daemon.c:
 *   1. Fast FPV live loop:
 *      - Zero-copy split circular wrap handling (eliminates 1.96 MiB rot_tmp + 0.98 MiB
 *        g_demod_iq + two 245,760-sample memory passes via fm_cvbs_process_i16_strided).
 * BANDAID: skips the first 5.4 ms of every I/Q window to hide a fixed-position capture transient (2nd ant slot live 1.30-5.30 ms, 1st drops 4.35-5.30 ms). Root cause unknown; see notes/rolling-live-vs-replay.md. set-skip 0 disables.
 *      - Skips 16x 256-pt FFT + waterfall + 2048-pt FM scope whenever CVBS video or
 *        FPV holdover is active.
 *      - Removes unconditional sleep_ms(30) when video is locked (0 ms locked, 5 ms mute retry).
 *      - Uses wire-compatible CMD_IQ_CAPTURE active-window flag (0x8000ffffu) when locked.
 *      - Fixes ANT3 (0x08) slot selection (auto-picks active word0/word1) and lowers demod
 *        gate from rms_x10 >= 800 (-65 dBm) to rms_x10 >= 80 (~-84 dBm, +20 dB range!).
 *      - Resets demodulator & holdover state cleanly on channel switches.
 *   2. Real automatic antenna diversity (cur_ant == 0 AUTO):
 *      - Simultaneous ANT2 (0x04) vs ANT3 (0x08) 2 ms on-die RSSI probes via CMD_SCAN_CH
 *        (~6 ms, zero bulk transfer) + immediate failover on sustained unlock.
 *      - Hysteresis switching: +3 dB advantage across 2 probes (or +6 dB / failover instant).
 *   3. Smooth FPV holdover / animated analog snow on micro-fades & 60 ms O4 mute windows:
 *      - Never jumps abruptly to FFT/waterfall during brief fades (<= 1500 ms configurable).
 *      - Stage 1 (<= 350 ms): skips O4 mute frames silently or blends 25% soft snow + WEAK HUD.
 *      - Stage 2 (350..1500 ms): blends 55% animated analog static + LOW SIGNAL OSD banner.
 *      - Stage 3 (> 1500 ms): transitions cleanly to live RF Spectrum + keeps updating status.
 */

typedef unsigned char      u8;
typedef signed char        s8;
typedef unsigned short     u16;
typedef short              s16;
typedef unsigned int       u32;
typedef int                s32;
typedef unsigned long long u64;
typedef long long          s64;
typedef unsigned long      size_t;
#define NULL ((void *)0)

#include "fm_cvbs_demod_fix9.h"

/* ---- Linux aarch64 syscall numbers (HOSTTEST = x86-64 numbers, host-side test build only) ---- */
#ifndef HOSTTEST
#define SYS_unlinkat      35
#define SYS_openat        56
#define SYS_close         57
#define SYS_getdents64    61
#define SYS_read          63
#define SYS_write         64
#define SYS_ioctl         29
#define SYS_nanosleep     101
#define SYS_clock_gettime 113
#define SYS_renameat      38
#define SYS_mkdirat       34
#define SYS_exit_group    94
#else
#define SYS_unlinkat      263
#define SYS_openat        257
#define SYS_close         3
#define SYS_getdents64    217
#define SYS_read          0
#define SYS_write         1
#define SYS_ioctl         16
#define SYS_nanosleep     35
#define SYS_clock_gettime 228
#define SYS_renameat      264
#define SYS_mkdirat       258
#define SYS_exit_group    231
#endif

#define AT_FDCWD          (-100)
#define O_RDONLY          0
#define O_WRONLY          1
#define O_RDWR            2
#define O_CREAT           0100
#define O_TRUNC           01000
#define O_DIRECTORY       040000
#define CLOCK_MONOTONIC   1

#define USBDEVFS_BULK             0xc0185502UL
#define USBDEVFS_CLAIMINTERFACE   0x8004550fUL
#define USBDEVFS_RELEASEINTERFACE 0x80045510UL

struct usbdevfs_bulktransfer {
    u32 ep;
    u32 len;
    u32 timeout;
    u32 _pad;
    void *data;
};

struct timespec {
    s64 tv_sec;
    s64 tv_nsec;
};

struct linux_dirent64 {
    u64 d_ino;
    s64 d_off;
    u16 d_reclen;
    u8  d_type;
    char d_name[];
};

/* ---- ODJI Sparrow2 USB 3.0 protocol ---- */
#define VID_DJI          0x2ca3u
#define PID_SPARROW2     0x1020u
#define IFACE_BULK10     10u
#define EP_OUT           0x0bu
#define EP_IN            0x8bu

#define ODJI_MAGIC           0x494a444fu
#define CMD_PING             1u
#define CMD_R32              2u
#define CMD_W32              3u
#define CMD_READ_MEM         4u
#define CMD_IQ_CAPTURE       5u
#define CMD_BENCH_TX         6u
#define CMD_IQ_ARM_ONLY      7u
#define CMD_W32_BATCH        8u
#define CMD_TUNE_5G          9u
#define CMD_SET_BW           10u
#define CMD_SCAN_CH          11u
#define CMD_IQ_STREAM_I8     12u
#define CMD_IQ_STREAM_RAW    13u
#define CMD_RESTORE_DIGITAL  14u
#define CMD_FM_DEMOD         16u

#define IQ_FLAG_WAIT_ACTIVE  0x80000000u

/* FPV holdover & diversity tuning constants */
#define HOLDOVER_SOFT_US      350000ULL  /* 350 ms micro-fade window */
#define HOLDOVER_TOTAL_US    1500000ULL  /* 1500 ms total holdover before spectrum fallback */
#define DIV_PROBE_FAST_N      6u         /* probe every 6 frames when weak (<-68 dBm) */
#define DIV_PROBE_SLOW_N     18u         /* probe every 18 frames when strong (>=-68 dBm) */

struct __attribute__((packed)) odji_req {
    u32 magic, cmd, a0, a1, a2, a3;
};
struct __attribute__((packed)) odji_rsp {
    u32 magic, cmd, status, len;
};

/* ---- IPC file paths ---- */
#ifndef ODJI_DIR
#define ODJI_DIR         "/data/local/tmp/odji"
#endif
#define PATH_ANALOG_ON   ODJI_DIR "/analog-on"
#define PATH_ANALOG_CMD  ODJI_DIR "/analog.cmd"
#define PATH_ANALOG_ST   ODJI_DIR "/analog.status"
#define PATH_ANALOG_TMP  ODJI_DIR "/analog.status.tmp"
#define PATH_MENU_CMD    ODJI_DIR "/menu.cmd"
#define PATH_SCAN_TXT    ODJI_DIR "/scan-results.txt"
#define PATH_CANVAS_BIN  ODJI_DIR "/sdr-canvas.bin"
#define PATH_CANVAS_TMP  ODJI_DIR "/sdr-canvas.bin.tmp"

#define SDR_CANVAS_MAGIC 0x5244534fu
#define CANVAS_W         640u
#define CANVAS_H         360u

struct sdr_canvas_hdr {
    u32 magic;
    u32 w;
    u32 h;
    u32 seq;
    u32 mode;        /* 0=digital, 1=analog, 2=scanning */
    u32 freq_mhz;
    s32 signal_db;
    u32 ant_sel;     /* 0=AUTO, 1=ANT2, 2=ANT3 */
    u32 hsync_score; /* 0..100 analog video sync confidence */
    u32 reserved[7];
};

/* ---- Syscall wrappers ---- */
#ifdef HOSTTEST
static inline s64 sc6(u64 nr, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5)
{
    s64 ret;
    register u64 r10 __asm__("r10") = a3;
    register u64 r8  __asm__("r8")  = a4;
    register u64 r9  __asm__("r9")  = a5;
    __asm__ volatile("syscall" : "=a"(ret) : "0"(nr), "D"(a0), "S"(a1), "d"(a2), "r"(r10), "r"(r8), "r"(r9)
                     : "rcx", "r11", "memory");
    return ret;
}
#else
static inline s64 sc6(u64 nr, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5)
{
    register u64 x8 __asm__("x8") = nr;
    register u64 x0 __asm__("x0") = a0;
    register u64 x1 __asm__("x1") = a1;
    register u64 x2 __asm__("x2") = a2;
    register u64 x3 __asm__("x3") = a3;
    register u64 x4 __asm__("x4") = a4;
    register u64 x5 __asm__("x5") = a5;
    __asm__ volatile("svc #0"
                     : "+r"(x0)
                     : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5)
                     : "memory");
    return (s64)x0;
}
#endif

static s64 sys_open(const char *p, int f, int m) { return sc6(SYS_openat, (u64)AT_FDCWD, (u64)p, (u64)f, (u64)m, 0, 0); }
static s64 sys_close(int fd) { return sc6(SYS_close, (u64)fd, 0, 0, 0, 0, 0); }
static s64 sys_read(int fd, void *b, size_t n) { return sc6(SYS_read, (u64)fd, (u64)b, (u64)n, 0, 0, 0); }
static s64 sys_write(int fd, const void *b, size_t n) { return sc6(SYS_write, (u64)fd, (u64)b, (u64)n, 0, 0, 0); }
static s64 sys_ioctl(int fd, u64 req, void *a) { return sc6(SYS_ioctl, (u64)fd, req, (u64)a, 0, 0, 0); }
static s64 sys_getdents64(int fd, void *b, size_t n) { return sc6(SYS_getdents64, (u64)fd, (u64)b, (u64)n, 0, 0, 0); }
static s64 sys_rename(const char *o, const char *n) { return sc6(SYS_renameat, (u64)AT_FDCWD, (u64)o, (u64)AT_FDCWD, (u64)n, 0, 0); }
static s64 sys_unlink(const char *p) { return sc6(SYS_unlinkat, (u64)AT_FDCWD, (u64)p, 0, 0, 0, 0); }
static s64 sys_mkdir(const char *p, int m) { return sc6(SYS_mkdirat, (u64)AT_FDCWD, (u64)p, (u64)m, 0, 0, 0); }

static void sleep_ms(u32 ms)
{
    struct timespec ts;
    ts.tv_sec  = (s64)(ms / 1000u);
    ts.tv_nsec = (s64)((ms % 1000u) * 1000000u);
    sc6(SYS_nanosleep, (u64)&ts, 0, 0, 0, 0, 0);
}

static u64 now_us(void)
{
    struct timespec ts = {0, 0};
    sc6(SYS_clock_gettime, CLOCK_MONOTONIC, (u64)&ts, 0, 0, 0, 0);
    return (u64)ts.tv_sec * 1000000ULL + (u64)ts.tv_nsec / 1000ULL;
}

/* ---- Minimal freestanding string/format helpers ---- */
static size_t slen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
static int streq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == 0 && *b == 0; }
static int starts_with(const char *s, const char *p) { while (*p) { if (*s++ != *p++) return 0; } return 1; }
static int has_char(const char *s, char c) { while (*s) { if (*s++ == c) return 1; } return 0; }
static void scpy(char *d, const char *s) { while ((*d++ = *s++) != 0); }
static void scat(char *d, const char *s) { while (*d) d++; scpy(d, s); }
static void mset(void *d, u8 v, size_t n) { u8 *p = (u8 *)d; while (n--) *p++ = v; }

static void out_str(const char *s) { sys_write(1, s, slen(s)); }
static void err_str(const char *s) { sys_write(2, s, slen(s)); }

static char *buf_str(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *buf_u64(char *p, u64 v)
{
    char t[24]; int i = 0;
    if (v == 0) { *p++ = '0'; *p = 0; return p; }
    while (v) { t[i++] = (char)('0' + (v % 10u)); v /= 10u; }
    while (i--) *p++ = t[i];
    *p = 0;
    return p;
}
static char *buf_s64(char *p, s64 v) { if (v < 0) { *p++ = '-'; v = -v; } return buf_u64(p, (u64)v); }
static char *buf_hex16(char *p, u32 v)
{
    static const char H[] = "0123456789abcdef";
    for (int i = 3; i >= 0; i--) *p++ = H[(v >> (i * 4)) & 0xf];
    *p = 0;
    return p;
}

static u32 parse_hex(const char *s)
{
    u32 v = 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    while (*s) {
        char c = *s++; u32 d;
        if (c >= '0' && c <= '9') d = (u32)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (u32)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (u32)(c - 'A' + 10);
        else break;
        v = (v << 4) | d;
    }
    return v;
}

static s32 parse_dec(const char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    int neg = 0;
    if (*s == '-') { neg = 1; s++; }
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) return (s32)parse_hex(s);
    s32 v = 0;
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return neg ? -v : v;
}

static u32 isqrt32(u32 x)
{
    u32 r = 0u, bit = 1u << 30;
    while (bit > x) bit >>= 2;
    while (bit != 0u) {
        if (x >= r + bit) { x -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return r;
}

static s32 approx_20log10(u32 x)
{
    if (x <= 1u) return 0;
    u32 bit = 0;
    u32 t = x;
    while (t > 1u) { t >>= 1; bit++; }
    u32 base = 1u << bit;
    u32 frac = (bit >= 10u) ? ((x - base) >> (bit - 10u)) : ((x - base) << (10u - bit));
    u32 db_x10 = bit * 60u + (frac * 60u) / 1024u;
    return (s32)(db_x10 / 10u);
}

static const char *const BAND_NAMES[11] = {
    "A", "B", "E", "F", "R", "L", "D", "U", "O", "H", "X"
};

static const u16 BAND_FREQ[11][8] = {
    {5865,5845,5825,5805,5785,5765,5745,5725},
    {5733,5752,5771,5790,5809,5828,5847,5866},
    {5705,5685,5665,5645,5885,5905,5925,5945},
    {5740,5760,5780,5800,5820,5840,5860,5880},
    {5658,5695,5732,5769,5806,5843,5880,5917},
    {5333,5373,5413,5453,5493,5533,5573,5613},
    {5362,5399,5436,5473,5510,5547,5584,5621},
    {5325,5348,5371,5394,5417,5440,5463,5486},
    {5474,5492,5510,5528,5546,5564,5582,5600},
    {5653,5703,5753,5803,5853,5903,5953,6003},
    {4990,5020,5050,5080,5110,5140,5170,5200}
};

static u32 mhz_to_nf(u32 mhz)
{
    if (mhz >= 5130u && mhz <= 5249u) return 2064u + (mhz - 5130u);
    if (mhz >= 5470u && mhz <= 5969u) return 2284u + (mhz - 5470u);
    return 0u;
}

/* ---- USB 3.0 usbfs transport ---- */
static int read_sys_str(const char *path, char *buf, size_t max)
{
    s64 fd = sys_open(path, O_RDONLY, 0);
    if (fd < 0) return -1;
    s64 n = sys_read((int)fd, buf, max - 1);
    sys_close((int)fd);
    if (n <= 0) return -1;
    buf[n] = 0;
    return 0;
}

static void fmt_3dec(char *dst, u32 v)
{
    dst[0] = (char)('0' + (v / 100u) % 10u);
    dst[1] = (char)('0' + (v / 10u) % 10u);
    dst[2] = (char)('0' + v % 10u);
    dst[3] = 0;
}

static int open_sparrow2_bulk10(void)
{
    s64 dfd = sys_open("/sys/bus/usb/devices", O_RDONLY | O_DIRECTORY, 0);
    if (dfd < 0) return -1;
    static u8 dbuf[8192];
    char devpath[64]; devpath[0] = 0;
    for (;;) {
        s64 n = sys_getdents64((int)dfd, dbuf, sizeof(dbuf));
        if (n <= 0) break;
        s64 pos = 0;
        while (pos < n) {
            struct linux_dirent64 *de = (struct linux_dirent64 *)(dbuf + pos);
            pos += de->d_reclen;
            const char *name = de->d_name;
            if (name[0] == '.' || has_char(name, ':')) continue;
            char p[160], tmp[32];
            scpy(p, "/sys/bus/usb/devices/"); scat(p, name); scat(p, "/idVendor");
            if (read_sys_str(p, tmp, sizeof(tmp)) != 0 || parse_hex(tmp) != VID_DJI) continue;
            scpy(p, "/sys/bus/usb/devices/"); scat(p, name); scat(p, "/idProduct");
            if (read_sys_str(p, tmp, sizeof(tmp)) != 0 || parse_hex(tmp) != PID_SPARROW2) continue;
            scpy(p, "/sys/bus/usb/devices/"); scat(p, name); scat(p, "/busnum");
            if (read_sys_str(p, tmp, sizeof(tmp)) != 0) continue;
            u32 bus = (u32)parse_dec(tmp);
            scpy(p, "/sys/bus/usb/devices/"); scat(p, name); scat(p, "/devnum");
            if (read_sys_str(p, tmp, sizeof(tmp)) != 0) continue;
            u32 dev = (u32)parse_dec(tmp);
            char b3[4], d3[4]; fmt_3dec(b3, bus); fmt_3dec(d3, dev);
            scpy(devpath, "/dev/bus/usb/"); scat(devpath, b3); scat(devpath, "/"); scat(devpath, d3);
            break;
        }
        if (devpath[0]) break;
    }
    sys_close((int)dfd);
    if (!devpath[0]) return -1;
    s64 fd = sys_open(devpath, O_RDWR, 0);
    if (fd < 0) return -1;
    u32 iface = IFACE_BULK10;
    if (sys_ioctl((int)fd, USBDEVFS_CLAIMINTERFACE, &iface) < 0) {
        sys_close((int)fd);
        return -1;
    }
    return (int)fd;
}

static void close_sparrow2_bulk10(int fd)
{
    if (fd < 0) return;
    u32 iface = IFACE_BULK10;
    sys_ioctl(fd, USBDEVFS_RELEASEINTERFACE, &iface);
    sys_close(fd);
}

static s64 bulk_xfer(int fd, u32 ep, void *buf, u32 len, u32 timeout_ms)
{
    struct usbdevfs_bulktransfer bt = { ep, len, timeout_ms, 0, buf };
    return sys_ioctl(fd, USBDEVFS_BULK, &bt);
}

static int bulk_read_exact(int fd, u8 *dst, u32 total, u32 timeout_ms)
{
    u32 got = 0;
    while (got < total) {
        u32 rem = total - got;
        u32 chunk = rem > 65536u ? 65536u : rem;
        s64 n = bulk_xfer(fd, EP_IN, dst + got, chunk, timeout_ms);
        if (n < 0) return -1;
        if (n == 0) continue;
        got += (u32)n;
    }
    return 0;
}

/* fix10: s2_cmd split into send half + receive half (same sync ioctls, same 64 KB reads) so the
 * main loop can send the NEXT capture request before it joins the worker (see notes/fix10.md).
 * g_t_* = per-stage timestamps (us) of the last command, read by the timing block. */
static u64 now_us(void);
static u64 g_t_req0, g_t_req1, g_t_rx0, g_t_hdr, g_t_end, g_t_rh;   /* g_t_rh: fix12, send start -> header done, contiguous */
static int s2_send(int fd, u32 cmd, u32 a0, u32 a1, u32 a2, u32 a3)
{
    struct odji_req req = { ODJI_MAGIC, cmd, a0, a1, a2, a3 };
    g_t_req0 = now_us();
    s64 r = bulk_xfer(fd, EP_OUT, &req, sizeof(req), 2000);
    g_t_req1 = now_us();
    return r != (s64)sizeof(req) ? -1 : 0;
}
static int s2_recv(int fd, u32 cmd, struct odji_rsp *rsp, void *payload, u32 max_len, u32 tmo)
{
    g_t_rx0 = now_us();
    if (bulk_read_exact(fd, (u8 *)rsp, sizeof(*rsp), tmo) != 0) return -1;
    g_t_hdr = now_us();
    g_t_rh = g_t_hdr - g_t_req0;   /* req0 is still this reply's request (the next send comes later) */
    if (rsp->magic != ODJI_MAGIC || rsp->cmd != cmd) return -1;
    if (rsp->len > 0) {
        if (!payload || rsp->len > max_len) return -1;
        if (bulk_read_exact(fd, (u8 *)payload, rsp->len, tmo) != 0) return -1;
    }
    g_t_end = now_us();
    return 0;
}
static int s2_cmd(int fd, u32 cmd, u32 a0, u32 a1, u32 a2, u32 a3,
                  struct odji_rsp *rsp, void *payload, u32 max_len, u32 tmo)
{
    if (s2_send(fd, cmd, a0, a1, a2, a3) != 0) return -1;
    return s2_recv(fd, cmd, rsp, payload, max_len, tmo);
}

static s32 read_soc_temp_c(void)
{
    char tmp[32];
    if (read_sys_str("/sys/class/thermal/thermal_zone0/temp", tmp, sizeof(tmp)) == 0) {
        s32 v = parse_dec(tmp);
        if (v > 1000) v /= 1000;
        if (v >= 0 && v <= 125) return v;
    }
    return 42;
}

static int write_file_atomic(const char *tmp_path, const char *final_path, const void *buf, size_t len)
{
    s64 fd = sys_open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    size_t off = 0;
    const u8 *p = (const u8 *)buf;
    while (off < len) {
        s64 n = sys_write((int)fd, p + off, len - off);
        if (n <= 0) { sys_close((int)fd); return -1; }
        off += (size_t)n;
    }
    sys_close((int)fd);
    sys_rename(tmp_path, final_path);
    return 0;
}

/* ---- Fixed-point 256-point Radix-2 FFT + FM Discriminator (spectrum-only mode) ---- */
static const s16 SIN_Q15[65] = {
        0,   804,  1608,  2410,  3212,  4011,  4808,  5602,
     6393,  7179,  7962,  8739,  9512, 10278, 11039, 11793,
    12539, 13279, 14010, 14732, 15446, 16151, 16846, 17530,
    18204, 18868, 19519, 20159, 20787, 21403, 22005, 22594,
    23170, 23731, 24279, 24811, 25329, 25832, 26319, 26790,
    27245, 27683, 28105, 28510, 28898, 29268, 29621, 29956,
    30273, 30571, 30852, 31113, 31356, 31580, 31785, 31971,
    32137, 32285, 32412, 32521, 32609, 32678, 32728, 32757,
    32767
};

static s16 lut_sin(u32 idx256)
{
    idx256 &= 255u;
    if (idx256 <= 64u)  return SIN_Q15[idx256];
    if (idx256 <= 128u) return SIN_Q15[128u - idx256];
    if (idx256 <= 192u) return (s16)(-SIN_Q15[idx256 - 128u]);
    return (s16)(-SIN_Q15[256u - idx256]);
}
static s16 lut_cos(u32 idx256) { return lut_sin(idx256 + 64u); }

static void fft256(s32 *re, s32 *im)
{
    for (u32 i = 1u, j = 0u; i < 256u; i++) {
        u32 bit = 128u;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            s32 tr = re[i]; re[i] = re[j]; re[j] = tr;
            s32 ti = im[i]; im[i] = im[j]; im[j] = ti;
        }
    }
    for (u32 len = 2u; len <= 256u; len <<= 1) {
        u32 half = len >> 1;
        u32 step = 256u / len;
        for (u32 i = 0u; i < 256u; i += len) {
            u32 ang = 0u;
            for (u32 j = 0u; j < half; j++) {
                s32 wr = lut_cos(ang);
                s32 wi = -lut_sin(ang);
                u32 u = i + j, v = u + half;
                s32 tr = (s32)(((s64)re[v] * wr - (s64)im[v] * wi) >> 15);
                s32 ti = (s32)(((s64)re[v] * wi + (s64)im[v] * wr) >> 15);
                re[v] = (re[u] - tr) >> 1;
                im[v] = (im[u] - ti) >> 1;
                re[u] = (re[u] + tr) >> 1;
                im[u] = (im[u] + ti) >> 1;
                ang += step;
            }
        }
    }
}

static inline s32 fast_fm_discrim(s32 i0, s32 q0, s32 i1, s32 q1)
{
    s32 dot   = i1 * i0 + q1 * q0;
    s32 cross = q1 * i0 - i1 * q0;
    s32 ad = dot < 0 ? -dot : dot;
    s32 ac = cross < 0 ? -cross : cross;
    s32 denom = ad + ac + 1;
    if (dot >= 0) return (cross * 64) / denom;
    return ((cross >= 0) ? 1 : -1) * (127 - (ad * 64) / denom);
}

/* ---- Global daemon & DSP state (2.95 MiB lighter BSS than v1: no rot_tmp, no g_demod_iq!) ---- */
#define ANALOG_IQ_BYTES  0x001e0000u  /* 1,966,080 B = 16.00 ms @ 15.36 MSPS */
static u8  g_iq_buf[ANALOG_IQ_BYTES];
static u32 g_skip_pairs = 82944u; /* 5.4 ms @ 15.36 MSPS; fix6 start-up blanking */
/* fix11: one demod state per worker thread (g_dm[slot]); g_dp = state of the window published last
 * (used by render_canvas / status). process_iq_frame (raw path, always slot 0, runs alone) uses g_dm[0]. */
#define MAXW 3   /* fix12: max demod worker threads (slots, tickets) */
static fm_cvbs_demod_t g_dm[MAXW];
static fm_cvbs_demod_t *g_dp = &g_dm[0];
#define g_demod (*g_dp)
static int g_dinit[MAXW];
/* fix9: opt-in on-radio FM demod (CMD_FM_DEMOD). Default 0 = raw I/Q path, identical to fix8. */
static volatile int g_radio_demod;      /* 1 = use CMD_FM_DEMOD while locked/holding */
static int g_radio_fb;                  /* 1 = radio path failed, fell back to raw */
static const char *g_radio_fb_why = "";
static volatile int g_radio_bad;        /* worker: radio reply failed validation */
static u32 g_rad_n, g_rad_ok;
static u32 g_psd_db[256];
static u32 g_psd_peak[256];
static u8  g_waterfall[120][256];
static u32 g_wf_row;
static s8  g_fm_scope[512];
static u32 g_scan_rms[11][8];
static s32 g_scan_db[11][8];
static u8  g_scan_hit[11][8];
static char g_scan_mask_hex[24] = "0000000000000000000000";
static u32 g_snow_rng = 0x9e3779b9u;

static struct {
    struct sdr_canvas_hdr hdr;
    u32 pixels[CANVAS_W * CANVAS_H];
} g_canvas;

/* Tiny 5x7 ASCII bitmap font */
static u8 font5x7_row(char c, int r)
{
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    static const u8 DIG[10][7] = {
        {0x0e,0x11,0x13,0x15,0x19,0x11,0x0e}, {0x04,0x0c,0x04,0x04,0x04,0x04,0x0e},
        {0x0e,0x11,0x01,0x06,0x08,0x10,0x1f}, {0x1e,0x01,0x01,0x0e,0x01,0x01,0x1e},
        {0x02,0x06,0x0a,0x12,0x1f,0x02,0x02}, {0x1f,0x10,0x1e,0x01,0x01,0x11,0x0e},
        {0x06,0x08,0x10,0x1e,0x11,0x11,0x0e}, {0x1f,0x01,0x02,0x04,0x08,0x08,0x08},
        {0x0e,0x11,0x11,0x0e,0x11,0x11,0x0e}, {0x0e,0x11,0x11,0x0f,0x01,0x02,0x0c}
    };
    static const u8 LET[26][7] = {
        {0x0e,0x11,0x11,0x1f,0x11,0x11,0x11}, {0x1e,0x11,0x11,0x1e,0x11,0x11,0x1e},
        {0x0e,0x11,0x10,0x10,0x10,0x11,0x0e}, {0x1c,0x12,0x11,0x11,0x11,0x12,0x1c},
        {0x1f,0x10,0x10,0x1e,0x10,0x10,0x1f}, {0x1f,0x10,0x10,0x1e,0x10,0x10,0x10},
        {0x0e,0x11,0x10,0x17,0x11,0x11,0x0f}, {0x11,0x11,0x11,0x1f,0x11,0x11,0x11},
        {0x0e,0x04,0x04,0x04,0x04,0x04,0x0e}, {0x07,0x02,0x02,0x02,0x02,0x12,0x0c},
        {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, {0x10,0x10,0x10,0x10,0x10,0x10,0x1f},
        {0x11,0x1b,0x15,0x15,0x11,0x11,0x11}, {0x11,0x19,0x15,0x13,0x11,0x11,0x11},
        {0x0e,0x11,0x11,0x11,0x11,0x11,0x0e}, {0x1e,0x11,0x11,0x1e,0x10,0x10,0x10},
        {0x0e,0x11,0x11,0x11,0x15,0x12,0x0d}, {0x1e,0x11,0x11,0x1e,0x14,0x12,0x11},
        {0x0f,0x10,0x10,0x0e,0x01,0x01,0x1e}, {0x1f,0x04,0x04,0x04,0x04,0x04,0x04},
        {0x11,0x11,0x11,0x11,0x11,0x11,0x0e}, {0x11,0x11,0x11,0x11,0x11,0x0a,0x04},
        {0x11,0x11,0x11,0x15,0x15,0x1b,0x11}, {0x11,0x11,0x0a,0x04,0x0a,0x11,0x11},
        {0x11,0x11,0x0a,0x04,0x04,0x04,0x04}, {0x1f,0x01,0x02,0x04,0x08,0x10,0x1f}
    };
    if (r < 0 || r >= 7) return 0;
    if (c >= '0' && c <= '9') return DIG[c - '0'][r];
    if (c >= 'A' && c <= 'Z') return LET[c - 'A'][r];
    if (c == '-') return (r == 3) ? 0x1f : 0;
    if (c == '+') return (r == 3) ? 0x1f : (r >= 1 && r <= 5) ? 0x04 : 0;
    if (c == '.') return (r == 6) ? 0x04 : 0;
    if (c == ':') return (r == 2 || r == 5) ? 0x04 : 0;
    if (c == '|') return 0x04;
    if (c == '/') return (r >= 1 && r <= 5) ? (u8)(1u << (r - 1)) : 0;
    return 0;
}

static void px_fill(u32 x, u32 y, u32 w, u32 h, u32 col)
{
    for (u32 j = 0; j < h && (y + j) < CANVAS_H; j++) {
        u32 *row = &g_canvas.pixels[(y + j) * CANVAS_W];
        for (u32 i = 0; i < w && (x + i) < CANVAS_W; i++) row[x + i] = col;
    }
}

static void px_text(u32 x, u32 y, const char *s, u32 col)
{
    while (*s && x + 6 < CANVAS_W) {
        for (int r = 0; r < 7; r++) {
            u8 bits = font5x7_row(*s, r);
            for (int c = 0; c < 5; c++) {
                if (bits & (0x10u >> c)) {
                    if (y + (u32)r < CANVAS_H && x + (u32)c < CANVAS_W)
                        g_canvas.pixels[(y + (u32)r) * CANVAS_W + (x + (u32)c)] = col;
                }
            }
        }
        x += 6;
        s++;
    }
}

/* Fast animated analog snow overlay on last video frame (holdover_stage: 1=25% snow, 2=55% snow) */
static void apply_holdover_snow(int stage)
{
    u32 x = g_snow_rng;
    u32 *px = g_canvas.pixels;
    const u32 total = CANVAS_W * CANVAS_H;
    if (stage == 1) {
        /* 75% video + 25% animated static snow */
        for (u32 i = 24u * CANVAS_W; i < total; i++) {
            x ^= x << 13; x ^= x >> 17; x ^= x << 5;
            u32 n = (x & 0xffu);
            u32 p = px[i];
            u32 r = (((p >> 16) & 0xffu) * 3u + n) >> 2;
            u32 g = (((p >>  8) & 0xffu) * 3u + n) >> 2;
            u32 b = (((p >>  0) & 0xffu) * 3u + n) >> 2;
            px[i] = 0xff000000u | (r << 16) | (g << 8) | b;
        }
    } else {
        /* ~44% video + ~56% animated static snow (clear visual fade warning without blanking) */
        for (u32 i = 24u * CANVAS_W; i < total; i++) {
            x ^= x << 13; x ^= x >> 17; x ^= x << 5;
            u32 n = (x & 0xffu);
            u32 p = px[i];
            u32 r = (((p >> 16) & 0xffu) * 3u + n * 5u) >> 3;
            u32 g = (((p >>  8) & 0xffu) * 3u + n * 5u) >> 3;
            u32 b = (((p >>  0) & 0xffu) * 3u + n * 5u) >> 3;
            px[i] = 0xff000000u | (r << 16) | (g << 8) | b;
        }
    }
    g_snow_rng = x;
}

static u32 thermal_color(u8 v)
{
    u32 r, g, b;
    if (v < 64u)       { r = 4; g = v * 2u; b = 32u + v * 3u; }
    else if (v < 128u) { u32 t = v - 64u; r = 4; g = 128u + t * 2u; b = 224u - t * 3u; }
    else if (v < 192u) { u32 t = v - 128u; r = t * 4u; g = 255u; b = 32u - (t >> 1); }
    else               { u32 t = v - 192u; r = 255u; g = 255u - t * 4u; b = t * 2u; }
    return 0xff000000u | (r << 16) | (g << 8) | b;
}

/* holdover_stage: 0=live CVBS or spectrum, 1=micro-fade (25% snow), 2=holdover (55% snow + OSD warn) */
static void render_canvas(u32 mode, u32 freq_mhz, const char *band_lbl, u32 ch_num,
                          s32 sig_db, u32 ant_sel, u32 div_active_ant, u32 hsync_score,
                          u32 seq, int use_cvbs, int holdover_stage)
{
    g_canvas.hdr.magic       = SDR_CANVAS_MAGIC;
    g_canvas.hdr.w           = CANVAS_W;
    g_canvas.hdr.h           = CANVAS_H;
    g_canvas.hdr.seq         = seq;
    g_canvas.hdr.mode        = mode;
    g_canvas.hdr.freq_mhz    = freq_mhz;
    g_canvas.hdr.signal_db   = sig_db;
    g_canvas.hdr.ant_sel     = ant_sel;
    g_canvas.hdr.hsync_score = hsync_score;

    if (use_cvbs || holdover_stage > 0) {
        fm_cvbs_blit_640x360(&g_demod, g_canvas.pixels, (int)CANVAS_W);
        if (holdover_stage > 0) {
            apply_holdover_snow(holdover_stage);
        }
        u32 bar_bg  = (holdover_stage == 2) ? 0xd04a1610u : (holdover_stage == 1 ? 0xd0382a10u : 0xd0102434u);
        u32 bar_lin = (holdover_stage == 2) ? 0xffff4a3bu : (holdover_stage == 1 ? 0xffffc43bu : 0xff2fd3c8u);
        px_fill(0, 0, CANVAS_W, 24, bar_bg);
        px_fill(0, 23, CANVAS_W, 1, bar_lin);
        char hud[128], *p = hud;
        p = buf_str(p, "ODJI ");
        p = buf_str(p, band_lbl); p = buf_u64(p, ch_num);
        p = buf_str(p, " "); p = buf_u64(p, freq_mhz); p = buf_str(p, "M | ");
        p = buf_s64(p, sig_db); p = buf_str(p, "dBm | ");
        if (ant_sel == 0u) p = buf_str(p, div_active_ant ? "AUTO:A3 | " : "AUTO:A2 | ");
        else               p = buf_str(p, ant_sel == 2u ? "ANT3 | " : "ANT2 | ");
        if (holdover_stage == 2) {
            p = buf_str(p, "LOW SIGNAL HOLDOVER");
        } else if (holdover_stage == 1) {
            p = buf_str(p, "WEAK SIG");
        } else {
            p = buf_str(p, g_demod.detected_std == CVBS_STD_PAL ? "PAL " : "NTSC ");
            p = buf_str(p, g_demod.color_locked ? "CLR | H" : "BW | H");
            p = buf_u64(p, g_demod.hsync_count);
            p = buf_str(p, " V"); p = buf_u64(p, g_demod.vsync_count);
            p = buf_str(p, " B"); p = buf_u64(p, (u64)(g_demod.burst_amp2_avg * 10000.0f + 0.5f));
        }
        px_text(8, 8, hud, 0xffe8f7ff);

        if (holdover_stage == 2) {
            px_fill(200, 162, 240, 32, 0xd03a100cu);
            px_fill(200, 162, 240, 2, 0xffff5544u);
            px_fill(200, 192, 240, 2, 0xffff5544u);
            px_text(224, 174, "LOW SIGNAL - HOLDOVER", 0xffffd866u);
        }
        write_file_atomic(PATH_CANVAS_TMP, PATH_CANVAS_BIN, &g_canvas, sizeof(g_canvas));
        return;
    }

    /* RF Spectrum + Waterfall + FM Baseband + Raceband Scanner view */
    px_fill(0, 0, CANVAS_W, CANVAS_H, 0xff08121a);
    px_fill(0, 0, CANVAS_W, 24, 0xff102434);
    px_fill(0, 23, CANVAS_W, 1, 0xff2fd3c8);
    char hud[128], *p = hud;
    p = buf_str(p, "ODJI SPARROW2 SDR | ");
    p = buf_str(p, mode == 2 ? "SCANNING " : (mode == 1 ? "ANALOG " : "DIGITAL "));
    p = buf_str(p, band_lbl); p = buf_u64(p, ch_num);
    p = buf_str(p, " "); p = buf_u64(p, freq_mhz); p = buf_str(p, " MHZ | ");
    p = buf_s64(p, sig_db); p = buf_str(p, " DBM | ");
    if (ant_sel == 0u) p = buf_str(p, div_active_ant ? "AUTO:A3" : "AUTO:A2");
    else               p = buf_str(p, ant_sel == 2u ? "ANT3" : "ANT2");
    p = buf_str(p, " | SYNC "); p = buf_u64(p, hsync_score);
    px_text(8, 8, hud, 0xffe8f7ff);

    px_fill(12, 32, 512, 116, 0xff050c12);
    for (u32 gy = 48; gy < 148; gy += 24) px_fill(12, gy, 512, 1, 0xff142636);
    px_fill(12 + 256, 32, 1, 116, 0xff244056);
    for (u32 i = 0; i < 256; i++) {
        u32 v = g_psd_db[i]; if (v > 100u) v = 100u;
        u32 pk = g_psd_peak[i]; if (pk > 100u) pk = 100u;
        u32 h  = (v * 110u) / 100u;
        u32 hp = (pk * 110u) / 100u;
        u32 x  = 12u + i * 2u;
        if (h > 0) px_fill(x, 146u - h, 2, h, 0xff2fd3c8);
        px_fill(x, 146u - hp, 2, 2, 0xffb6ff3b);
    }
    px_text(16, 35, "LIVE 15.36 MSPS RF SPECTRUM (ANT2/3)", 0xff7de3ff);

    for (u32 r = 0; r < 120u; r++) {
        u32 src_r = (g_wf_row + 120u - 1u - r) % 120u;
        u32 *dst = &g_canvas.pixels[(156u + r) * CANVAS_W + 12u];
        for (u32 i = 0; i < 256u; i++) {
            u32 col = thermal_color(g_waterfall[src_r][i]);
            dst[i * 2u] = col;
            dst[i * 2u + 1u] = col;
        }
    }
    px_text(16, 159, "WATERFALL", 0xffe8f7ff);

    px_fill(12, 284, 512, 68, 0xff050c12);
    px_fill(12, 318, 512, 1, 0xff142636);
    for (u32 i = 0; i < 512u; i++) {
        s32 y = 318 - ((s32)g_fm_scope[i] * 28) / 128;
        if (y < 286) y = 286;
        if (y > 350) y = 350;
        g_canvas.pixels[(u32)y * CANVAS_W + 12u + i] = 0xffb6ff3b;
    }
    px_text(16, 287, "FM VIDEO DISCRIMINATOR BASEBAND", 0xff7c93a3);

    px_fill(532, 32, 100, 320, 0xff0c1a26);
    px_text(538, 38, "RACEBAND R1-R8", 0xffb6ff3b);
    for (u32 c = 0; c < 8u; c++) {
        u32 y = 56u + c * 36u;
        char lbl[16], *lp = lbl;
        lp = buf_str(lp, "R"); lp = buf_u64(lp, c + 1u);
        lp = buf_str(lp, " "); lp = buf_u64(lp, BAND_FREQ[4][c]);
        u32 col_txt = (BAND_FREQ[4][c] == freq_mhz) ? 0xffb6ff3b : 0xffe8f7ff;
        px_text(538, y, lbl, col_txt);
        s32 db = g_scan_db[4][c];
        if (db == 0) db = -105;
        s32 norm = db + 110;
        if (norm < 2) norm = 2;
        if (norm > 80) norm = 80;
        u32 bw = (u32)((norm * 86) / 80);
        u32 bcol = g_scan_hit[4][c] ? 0xffb6ff3b : 0xff2fd3c8;
        px_fill(538, y + 12u, 86, 10, 0xff142838);
        px_fill(538, y + 12u, bw, 10, bcol);
    }

    write_file_atomic(PATH_CANVAS_TMP, PATH_CANVAS_BIN, &g_canvas, sizeof(g_canvas));
}

static void save_canvas_ppm(const char *path)
{
    s64 fd = sys_open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    const char *hdr = "P6\n640 360\n255\n";
    sys_write((int)fd, hdr, slen(hdr));
    static u8 row_rgb[CANVAS_W * 3u];
    for (u32 y = 0; y < CANVAS_H; y++) {
        for (u32 x = 0; x < CANVAS_W; x++) {
            u32 p = g_canvas.pixels[y * CANVAS_W + x];
            row_rgb[x * 3u + 0u] = (u8)((p >> 16) & 0xffu);
            row_rgb[x * 3u + 1u] = (u8)((p >> 8)  & 0xffu);
            row_rgb[x * 3u + 2u] = (u8)(p & 0xffu);
        }
        sys_write((int)fd, row_rgb, sizeof(row_rgb));
    }
    sys_close((int)fd);
}

static void update_scan_mask_hex(void)
{
    static const char H[] = "0123456789abcdef";
    for (int nib = 21; nib >= 0; nib--) {
        u32 v = 0;
        for (int k = 0; k < 4; k++) {
            int bit = nib * 4 + k;
            int b = bit / 8;
            int c = bit % 8;
            if (b < 11 && c < 8 && g_scan_hit[b][c]) v |= (1u << k);
        }
        g_scan_mask_hex[21 - nib] = H[v & 0xfu];
    }
    g_scan_mask_hex[22] = 0;
}

static void write_analog_status(int link, s32 signal_db, u32 frames, u32 uptime_s)
{
    char buf[512], *p = buf;
    s32 tc = read_soc_temp_c();
    p = buf_str(p, "link=");      p = buf_u64(p, (u64)(link ? 1 : 0)); p = buf_str(p, "\n");
    p = buf_str(p, "armed=0\n");
    p = buf_str(p, "signal_db="); p = buf_s64(p, signal_db);           p = buf_str(p, "\n");
    p = buf_str(p, "temp_c=");    p = buf_s64(p, tc);                  p = buf_str(p, "\n");
    p = buf_str(p, "frames=");    p = buf_u64(p, frames);              p = buf_str(p, "\n");
    p = buf_str(p, "uptime_s=");  p = buf_u64(p, uptime_s);            p = buf_str(p, "\n");
    p = buf_str(p, "die=Sparrow2-USB3-5G\n");
    p = buf_str(p, "air_model=Sparrow2-Internal-SDR\n");
    p = buf_str(p, "air_sw=s2-ap-hook-v2\n");
    p = buf_str(p, "air_hw=Sparrow2-RXDFE\n");
    p = buf_str(p, "burst_amp2_e4="); p = buf_u64(p, (u64)(g_demod.burst_amp2_avg * 10000.0f + 0.5f)); p = buf_str(p, "\n");
    p = buf_str(p, "burst_noise2_e4="); p = buf_u64(p, (u64)(g_demod.burst_noise2_avg * 10000.0f + 0.5f)); p = buf_str(p, "\n");
    p = buf_str(p, "color_locked="); p = buf_u64(p, (u64)(g_demod.color_locked ? 1 : 0)); p = buf_str(p, "\n");
    p = buf_str(p, "scan_mask="); p = buf_str(p, g_scan_mask_hex);     p = buf_str(p, "\n");
    p = buf_str(p, "demod=");     p = buf_str(p, g_radio_demod ? "radio" : (g_radio_fb ? "raw-FALLBACK" : "raw")); p = buf_str(p, "\n");
    p = buf_str(p, "demod_radio_frames="); p = buf_u64(p, g_rad_n);  p = buf_str(p, "\n");
    p = buf_str(p, "demod_radio_locked="); p = buf_u64(p, g_rad_ok); p = buf_str(p, "\n");
    if (g_radio_fb) { p = buf_str(p, "demod_fallback_reason="); p = buf_str(p, g_radio_fb_why); p = buf_str(p, "\n"); }
    write_file_atomic(PATH_ANALOG_TMP, PATH_ANALOG_ST, buf, (size_t)(p - buf));
}

/* Compute circular wrap byte offset (zero-copy — no rot_tmp needed!) */
static u32 calc_wrap_off(u32 nbytes, u32 st_reg)
{
    if ((st_reg & 1u) == 0u || nbytes < 16u) return 0u;
    const u32 base_dst = 0x731d8000u;
    if (st_reg <= base_dst) return 0u;
    u32 off = (st_reg - base_dst) & ~7u;
    if (off == 0u || off >= nbytes) return 0u;
    return off;
}

/* Zero-copy I/Q frame processor:
 * - Auto-selects active word0/word1 slot on single_ant captures (fixes ANT3 0x08!).
 * - Feeds wrapped DMA ring in 2 contiguous slices directly into fm_cvbs_process_i16_strided().
 * - Skips 16x 256-pt FFT + waterfall + FM scope whenever CVBS video is locked or skip_fft=1! */
static s32 process_iq_frame(const u8 *raw, u32 nbytes, u32 wrap_off, u32 ant_sel,
                            int single_ant, int skip_fft_if_cvbs,
                            u32 *out_hsync, int *out_cvbs_ok, u32 *out_rms_x10)
{
    u32 npairs = nbytes / 8u;
    if (npairs < 512u) {
        if (out_hsync)   *out_hsync = 0;
        if (out_cvbs_ok) *out_cvbs_ok = 0;
        if (out_rms_x10) *out_rms_x10 = 0;
        return -110;
    }
    const s16 *s = (const s16 *)raw;
    fm_cvbs_demod_t *dm = &g_dm[0];

    /* Measure RMS & DC on 4096 strided samples across the entire capture */
    u32 stride = npairs / 4096u;
    if (stride == 0u) stride = 1u;
    u32 n_meas = npairs / stride;
    if (n_meas > 4096u) n_meas = 4096u;

    s64 si2 = 0, sq2 = 0, si3 = 0, sq3 = 0;
    for (u32 k = 0; k < n_meas; k++) {
        u32 idx = k * stride;
        si2 += s[4u * idx + 0u]; sq2 += s[4u * idx + 1u];
        si3 += s[4u * idx + 2u]; sq3 += s[4u * idx + 3u];
    }
    s32 mi2 = (s32)(si2 / (s64)n_meas), mq2 = (s32)(sq2 / (s64)n_meas);
    s32 mi3 = (s32)(si3 / (s64)n_meas), mq3 = (s32)(sq3 / (s64)n_meas);

    u64 e2 = 0, e3 = 0;
    for (u32 k = 0; k < n_meas; k++) {
        u32 idx = k * stride;
        s32 di2 = s[4u * idx + 0u] - mi2, dq2 = s[4u * idx + 1u] - mq2;
        s32 di3 = s[4u * idx + 2u] - mi3, dq3 = s[4u * idx + 3u] - mq3;
        e2 += (u64)(di2 * di2 + dq2 * dq2);
        e3 += (u64)(di3 * di3 + dq3 * dq3);
    }
    u32 rms2 = isqrt32((u32)((e2 * 100ULL) / n_meas)); /* x10 */
    u32 rms3 = isqrt32((u32)((e3 * 100ULL) / n_meas));

    /* Auto-detect populated 32-bit word slot on single-antenna captures (handles both ANT2 & ANT3) */
    u32 use_a3 = single_ant ? (rms3 > rms2 ? 1u : 0u)
                            : ((ant_sel == 2u) || (ant_sel == 0u && rms3 > rms2));
    u32 off = use_a3 ? 2u : 0u;
    s32 mi = use_a3 ? mi3 : mi2, mq = use_a3 ? mq3 : mq2;
    u32 rms_x10 = use_a3 ? rms3 : rms2;
    if (out_rms_x10) *out_rms_x10 = rms_x10;

    /* Demodulate FM-CVBS down to ~-84 dBm (rms_x10 >= 80, +20 dB more range than v1's 800!) */
    int cvbs_ok = 0;
    u32 h_gain = 0;
    if (single_ant && npairs <= 249856u && rms_x10 >= 80u) {
        if (!g_dinit[0]) {
            fm_cvbs_init(dm, 15360000u, 1);
            g_dinit[0] = 1;
        }
        fm_cvbs_discontinuity(dm);   /* each capture window is a separate piece of the signal */
        u32 h_before = dm->hsync_count;
        u32 wrap_pairs = wrap_off / 8u;
        /* fix6: every capture window starts with a ~5.3 ms receiver start-up disturbance (measured at the
         * same buffer offset in 86/86 dumps, ESP on or off). Skip buffer pairs [0..g_skip_pairs).
         * Switch off at run time with "set-skip 0" in analog.cmd. */
        u32 sk = g_skip_pairs < npairs ? g_skip_pairs : 0u;
        if (wrap_pairs > 0u && wrap_pairs < npairs) {
            /* time order: tail [wrap..npairs) then head [0..wrap) */
            u32 t0 = wrap_pairs > sk ? wrap_pairs : sk;
            if (t0 < npairs)
                fm_cvbs_process_i16_strided(dm, s + 4u * t0 + off, npairs - t0, 4u, mi, mq);
            if (wrap_pairs > sk) {
                if (sk) fm_cvbs_discontinuity(dm);
                fm_cvbs_process_i16_strided(dm, s + 4u * sk + off, wrap_pairs - sk, 4u, mi, mq);
            }
        } else {
            fm_cvbs_process_i16_strided(dm, s + 4u * sk + off, npairs - sk, 4u, mi, mq);
        }
        h_gain = dm->hsync_count - h_before;
        /* Require fresh H-sync pulses in THIS capture (avoids stale hsync_locked carry-over) */
        if (h_gain >= 20u) {
            cvbs_ok = 1;
        }
    }
    if (out_cvbs_ok) *out_cvbs_ok = cvbs_ok;

    /* Fast path: skip 16x 256-pt FFT + waterfall + 2048-pt FM scope when video/holdover is active! */
    if ((cvbs_ok || skip_fft_if_cvbs) && skip_fft_if_cvbs >= 0) {
        if (cvbs_ok || skip_fft_if_cvbs == 2) {
            if (out_hsync) {
                u32 sc = (h_gain * 100u) / 240u;
                *out_hsync = sc > 100u ? 100u : sc;
            }
            s32 dbm = -112 + approx_20log10(rms_x10 + 1u) - 10;
            if (dbm < -115) dbm = -115;
            if (dbm > -20)  dbm = -20;
            return dbm;
        }
    }

    /* Spectrum-view path: 256-point averaged FFT + waterfall + FM baseband scope */
    u32 nblks = npairs / 256u;
    if (nblks > 16u) nblks = 16u;
    u64 psd_acc[256];
    mset(psd_acc, 0, sizeof(psd_acc));
    for (u32 b = 0; b < nblks; b++) {
        s32 re[256], im[256];
        for (u32 k = 0; k < 256u; k++) {
            u32 idx = b * 256u + k;
            s32 w = (32768 - (s32)lut_cos(k)) >> 1;
            re[k] = (((s32)s[4u * idx + off]     - mi) * w) >> 11;
            im[k] = (((s32)s[4u * idx + off + 1] - mq) * w) >> 11;
        }
        fft256(re, im);
        for (u32 k = 0; k < 256u; k++) {
            u32 sk = (k + 128u) & 255u;
            psd_acc[sk] += (u64)((s64)re[k] * re[k] + (s64)im[k] * im[k]);
        }
    }
    for (u32 k = 0; k < 256u; k++) {
        u32 pavg = (u32)(psd_acc[k] / (nblks ? nblks : 1u));
        u32 mag  = isqrt32(pavg);
        u32 db   = (u32)approx_20log10(mag + 1u);
        if (db > 100u) db = 100u;
        g_psd_db[k] = db;
        if (db > g_psd_peak[k]) g_psd_peak[k] = db;
        else if (g_psd_peak[k] > 0) g_psd_peak[k]--;
        u32 wf = (db * 255u) / 85u;
        g_waterfall[g_wf_row][k] = (u8)(wf > 255u ? 255u : wf);
    }
    g_wf_row = (g_wf_row + 1u) % 120u;

    u32 n_fm = npairs < 2048u ? npairs : 2048u;
    s32 pi = s[off] - mi, pq = s[off + 1u] - mq;
    u32 sync_dips = 0;
    for (u32 k = 1u; k < n_fm; k++) {
        s32 ci = s[4u * k + off] - mi, cq = s[4u * k + off + 1u] - mq;
        s32 f  = fast_fm_discrim(pi, pq, ci, cq);
        pi = ci; pq = cq;
        if (f < -75) sync_dips++;
        if ((k & 3u) == 0u && (k >> 2) < 512u) g_fm_scope[k >> 2] = (s8)f;
    }
    if (out_hsync) {
        u32 sc = (sync_dips * 100u) / 160u;
        *out_hsync = sc > 100u ? 100u : sc;
    }

    s32 dbm = -112 + approx_20log10(rms_x10 + 1u) - 10;
    if (dbm < -115) dbm = -115;
    if (dbm > -20)  dbm = -20;
    return dbm;
}

/* ---- Automatic Antenna Diversity controller (simultaneous ANT2 vs ANT3 via CMD_SCAN_CH) ---- */
struct diversity_ctx {
    u32 active_ant;     /* 0 = ANT2 (0x04), 1 = ANT3 (0x08) */
    u32 probe_ctr;
    u32 better_streak;
    u32 unlock_streak;
    u32 last_rms2;
    u32 last_rms3;
};

static void diversity_reset(struct diversity_ctx *div)
{
    div->active_ant    = 0u;
    div->probe_ctr     = 0u;
    div->better_streak = 0u;
    div->unlock_streak = 0u;
    div->last_rms2     = 0u;
    div->last_rms3     = 0u;
}

/* Runs a ~6 ms simultaneous ANT2+ANT3 probe on already-tuned `nf` (zero bulk transfer!).
 * Switches active_ant only when alternate beats active by >= +3 dB (1.41x RMS) for 2 probes,
 * or immediately on >= +6 dB (2.0x RMS) advantage or active-antenna unlock failover. */
static void diversity_probe(int fd, u32 nf, int force_failover, struct diversity_ctx *div)
{
    if (!nf) return;
    struct odji_rsp rsp;
    u32 res[8] = {0};
    if (s2_cmd(fd, CMD_SCAN_CH, nf, 0x0003c000u, 0, 0, &rsp, res, sizeof(res), 2000) != 0) {
        return;
    }
    u32 r2 = res[4]; /* ANT2 rms x100 */
    u32 r3 = res[6]; /* ANT3 rms x100 */
    u32 rmax = r2 > r3 ? r2 : r3;
    /* Ignore O4 idle-scan 60 ms OFF muted probes */
    if (rmax < 500u) return;

    div->last_rms2 = r2;
    div->last_rms3 = r3;
    u32 cur_r = div->active_ant ? r3 : r2;
    u32 alt_r = div->active_ant ? r2 : r3;

    if (alt_r >= cur_r * 2u || (force_failover && alt_r * 100u >= cur_r * 115u)) {
        /* Immediate switch on >= +6 dB advantage or failover */
        div->active_ant ^= 1u;
        div->better_streak = 0u;
        div->unlock_streak = 0u;
    } else if (alt_r * 100u >= cur_r * 141u) {
        /* +3 dB hysteresis: require 2 consecutive probes before switching */
        if (++div->better_streak >= 2u) {
            div->active_ant ^= 1u;
            div->better_streak = 0u;
        }
    } else {
        div->better_streak = 0u;
    }
}

/* ---- Live hardware 5.8 GHz channel scan ---- */
static u32 run_live_scan(int fd, int scan_all, u32 *out_best_b, u32 *out_best_c, s32 *out_best_db)
{
    struct odji_rsp rsp;
    u32 rb = 0;
    s2_cmd(fd, CMD_SET_BW, 4u, 0, 0, 0, &rsp, &rb, 4u, 3000);

    mset(g_scan_rms, 0, sizeof(g_scan_rms));
    mset(g_scan_db,  0, sizeof(g_scan_db));
    mset(g_scan_hit, 0, sizeof(g_scan_hit));

    static char report[8192];
    char *rp = report;
    rp = buf_str(rp, "# ODJI Sparrow2 Live 5 GHz Hardware Channel Scan\n");
    rp = buf_str(rp, "# band ch freq_mhz nf_hex rms2 rms3 pk2 pk3 est_dbm hit\n");

    u32 scanned = 0;
    u32 rms_list[88];
    u32 best_rms = 0, best_b = 4, best_c = 4;
    s32 best_db = -110;

    for (u32 b = 0; b < 11u; b++) {
        if (!scan_all && b >= 5u && b != 9u) continue;
        for (u32 c = 0; c < 8u; c++) {
            u32 mhz = BAND_FREQ[b][c];
            u32 nf  = mhz_to_nf(mhz);
            if (nf == 0u) continue;
            u32 res[8] = {0};
            if (s2_cmd(fd, CMD_SCAN_CH, nf, 0x0003c000u, 0, 0, &rsp, res, sizeof(res), 4000) != 0)
                continue;
            u32 rms = res[4] > res[6] ? res[4] : res[6];
            s32 dbm = -112 + approx_20log10((rms / 10u) + 1u) - 10;
            if (dbm < -115) dbm = -115;
            if (dbm > -20)  dbm = -20;
            g_scan_rms[b][c] = rms;
            g_scan_db[b][c]  = dbm;
            if (scanned < 88u) rms_list[scanned] = rms;
            scanned++;
            if (rms > best_rms) { best_rms = rms; best_b = b; best_c = c; best_db = dbm; }
        }
    }

    for (u32 i = 0; i < scanned; i++) {
        for (u32 j = i + 1; j < scanned; j++) {
            if (rms_list[j] < rms_list[i]) {
                u32 t = rms_list[i]; rms_list[i] = rms_list[j]; rms_list[j] = t;
            }
        }
    }
    u32 med_rms = scanned ? rms_list[scanned / 2u] : 350u;
    u32 thresh  = med_rms * 2u + 400u;

    u32 hits = 0;
    for (u32 b = 0; b < 11u; b++) {
        for (u32 c = 0; c < 8u; c++) {
            if (g_scan_rms[b][c] == 0u) continue;
            if (g_scan_rms[b][c] >= thresh) { g_scan_hit[b][c] = 1u; hits++; }
            u32 nf = mhz_to_nf(BAND_FREQ[b][c]);
            rp = buf_str(rp, BAND_NAMES[b]); rp = buf_str(rp, " ");
            rp = buf_u64(rp, c + 1u);        rp = buf_str(rp, " ");
            rp = buf_u64(rp, BAND_FREQ[b][c]); rp = buf_str(rp, " 0x");
            rp = buf_hex16(rp, nf);          rp = buf_str(rp, " ");
            rp = buf_u64(rp, g_scan_rms[b][c] / 100u); rp = buf_str(rp, ".");
            if ((g_scan_rms[b][c] % 100u) < 10u) rp = buf_str(rp, "0");
            rp = buf_u64(rp, g_scan_rms[b][c] % 100u); rp = buf_str(rp, " ");
            rp = buf_s64(rp, g_scan_db[b][c]); rp = buf_str(rp, " ");
            rp = buf_u64(rp, g_scan_hit[b][c]); rp = buf_str(rp, "\n");
        }
    }
    update_scan_mask_hex();
    write_file_atomic(ODJI_DIR "/scan-results.txt.tmp", PATH_SCAN_TXT, report, (size_t)(rp - report));

    if (out_best_b) *out_best_b = best_b;
    if (out_best_c) *out_best_c = best_c;
    if (out_best_db) *out_best_db = best_db;

    char summary[160], *sp = summary;
    sp = buf_str(sp, "SCAN DONE: ch="); sp = buf_u64(sp, scanned);
    sp = buf_str(sp, " hits="); sp = buf_u64(sp, hits);
    sp = buf_str(sp, " med_rms="); sp = buf_u64(sp, med_rms / 100u);
    sp = buf_str(sp, " best="); sp = buf_str(sp, BAND_NAMES[best_b]); sp = buf_u64(sp, best_c + 1u);
    sp = buf_str(sp, "("); sp = buf_u64(sp, BAND_FREQ[best_b][best_c]); sp = buf_str(sp, "MHz ");
    sp = buf_s64(sp, best_db); sp = buf_str(sp, "dBm) mask="); sp = buf_str(sp, g_scan_mask_hex);
    sp = buf_str(sp, "\n");
    out_str(summary);
    return scanned;
}

static void restore_digital_mode(int fd)
{
    struct odji_rsp rsp;
    u32 rb = 0;
    s2_cmd(fd, CMD_RESTORE_DIGITAL, 0, 0, 0, 0, &rsp, &rb, 4u, 3000);
}

static void load_saved_scan_results(void)
{
    static char buf[8192];
    s64 fd = sys_open(PATH_SCAN_TXT, O_RDONLY, 0);
    if (fd < 0) return;
    s64 n = sys_read((int)fd, buf, sizeof(buf) - 1);
    sys_close((int)fd);
    if (n <= 0) return;
    buf[n] = 0;
    char *line = buf;
    while (*line) {
        char *nl = line;
        while (*nl && *nl != '\n' && *nl != '\r') nl++;
        char saved = *nl; *nl = 0;
        if (line[0] && line[0] != '#') {
            int bi = -1;
            for (int b = 0; b < 11; b++) if (BAND_NAMES[b][0] == line[0]) { bi = b; break; }
            if (bi >= 0 && line[1] == ' ') {
                const char *p = line + 2;
                int ch = parse_dec(p);
                for (int f = 0; f < 4 && *p; f++) {
                    while (*p && *p != ' ') p++;
                    while (*p == ' ') p++;
                }
                s32 dbm = parse_dec(p);
                while (*p && *p != ' ') p++;
                while (*p == ' ') p++;
                int hit = parse_dec(p);
                if (ch >= 1 && ch <= 8) {
                    g_scan_db[bi][ch - 1] = dbm;
                    g_scan_hit[bi][ch - 1] = (u8)(hit ? 1 : 0);
                }
            }
        }
        if (!saved) break;
        line = nl + 1;
        while (*line == '\n' || *line == '\r') line++;
    }
    update_scan_mask_hex();
}

static void sleep_us(u32 us){ struct timespec ts; ts.tv_sec=0; ts.tv_nsec=(s64)us*1000; sc6(SYS_nanosleep,(u64)&ts,0,0,0,0,0);}

/* ---- fix9: on-radio demod frame ------------------------------------------------------------
 * Reply payload of CMD_FM_DEMOD: 16-byte info {rms2_x10, rms3_x10, slot, nA} + nA bytes segment A
 * (time order) + remaining bytes segment B. Samples are int8, 64 counts/rad (s2_fm_disc.h), DC already
 * removed and start-up samples skipped by the M7. Returns dbm like process_iq_frame. Sets g_radio_bad
 * if the reply is malformed (main thread then falls back to raw I/Q). */
static s32 process_radio_frame(fm_cvbs_demod_t *dm, int *dinit, const u8 *raw, u32 nbytes, u32 *out_hsync, int *out_cvbs_ok, u32 *out_rms_x10)
{
    int cvbs_ok = 0;
    u32 rms_x10 = 0;
    if (out_hsync) *out_hsync = 0;
    if (nbytes < 16u) { g_radio_bad = 1; goto out; }
    const u32 *info = (const u32 *)raw;
    u32 slot = info[2], nA = info[3];
    if (slot > 1u || nA > nbytes - 16u) { g_radio_bad = 1; goto out; }
    rms_x10 = info[slot];
    u32 nB = nbytes - 16u - nA;
    __atomic_fetch_add(&g_rad_n, 1u, __ATOMIC_RELAXED);
    if (nA > 0u) {
        if (!*dinit) { fm_cvbs_init(dm, 15360000u, 1); *dinit = 1; }
        fm_cvbs_discontinuity(dm);
        u32 h_before = dm->hsync_count;
        fm_cvbs_process_bb8(dm, (const int8_t *)(raw + 16), nA);
        if (nB) {
            fm_cvbs_discontinuity(dm);
            fm_cvbs_process_bb8(dm, (const int8_t *)(raw + 16 + nA), nB);
        }
        u32 h_gain = dm->hsync_count - h_before;
        if (h_gain >= 20u) { cvbs_ok = 1; __atomic_fetch_add(&g_rad_ok, 1u, __ATOMIC_RELAXED); }
        if (out_hsync) { u32 sc = h_gain * 100u / 160u; *out_hsync = sc > 100u ? 100u : sc; }
    }
out:
    if (out_cvbs_ok) *out_cvbs_ok = cvbs_ok;
    if (out_rms_x10) *out_rms_x10 = rms_x10;
    s32 dbm = -112 + approx_20log10(rms_x10 + 1u) - 10;
    if (dbm < -115) dbm = -115;
    if (dbm > -20)  dbm = -20;
    return dbm;
}

/* ---- fix8: worker thread (clone, shared VM) -------------------------------------------------
 * Thread structure idea (capture thread / demod thread, double buffer) after gilankpam/kepyur
 * native/ (GPL-2.0). Only the demod+render half is moved; USB reads are unchanged. */
struct wjob { u8 *buf; u32 len, status, ant, freq, band, ch; int in_holdover; int radio; };
/* fix10 state */
static u32 g_win_units = 30u;      /* radio window in 64 KB units of I/Q (30 = 0x1e0000 = 16 ms = fix9); set-window N */
static u32 g_presend = 1u;         /* set-presend 0|1 */
static u32 g_sleep_radio = 0u;     /* ms slept after a radio window (fix9: 5); set-sleep N */
struct rxreq { u32 cmd, a0, a1, a2, a3; };
static struct rxreq g_rx_q;
static int g_rx_pend, g_rx_have, g_rx_have_ok;
static struct odji_rsp g_rx_rsp;
static u8 *g_rx_buf;
static u32 g_pre_hit, g_pre_miss, g_rx_freq, g_rx_ant;
struct wres { int valid; s32 dbm; u64 t_now; int probe; u32 sleep; int cvbs_ok; };
/* fix11: three capture buffers (window k in buffer k % 3; freed when its job is collected, before window k+3) */
static u8 g_iq_buf2[ANALOG_IQ_BYTES];
static u8 g_iq_buf3[ANALOG_IQ_BYTES];
static u8 g_iq_buf4[ANALOG_IQ_BYTES];
#define NBUF (MAXW + 1)   /* fix12: nw jobs in flight + the buffer being captured */
static u8 *g_bufs[NBUF] = { g_iq_buf, g_iq_buf2, g_iq_buf3, g_iq_buf4 };
static u32 g_wr;
static int g_pend;
static struct wjob g_pj;
struct wslot {
    struct wjob j; struct wres r;
    volatile u32 go, done;
    u32 tk;
    u64 job_us, dem_us, t_start, t_end, wait_us;
};
static struct wslot g_ws[MAXW];
static volatile u32 g_wexit;
static volatile u32 g_pub = 1u;    /* ticket allowed to run phase 2 next */
static u32 g_tk_next = 1u;
static u32 g_nw = 2u;              /* set-workers 1|2|3 */
static u32 g_gate = 1u;            /* fix12: set-gate 1 = WAIT_ACTIVE flag in radio-demod requests (fix11), 0 = off */
static u32 g_w_started;            /* bitmask of worker threads started (worker 2 starts lazily) */
static int g_inq[MAXW], g_inn;        /* slots in flight, oldest first */
static int g_raw_infl;
static u32 g_seed;                 /* fix12: bit i = slot i must copy its demod state from g_dm[0] before its next job */
static struct wres g_carry;
static u64 g_acc[16];
static u64 g_job_sum[MAXW]; static u32 g_job_n[MAXW];
static u32 g_join_blk, g_slot_busy;
static u32 frames, hsync;
static int ever_had_cvbs;
static u64 last_cvbs_us, last_st_us;
static struct diversity_ctx div;
static u8 g_wstack[MAXW][1u << 20] __attribute__((aligned(16)));
#ifdef HOSTTEST
static u32 g_host_spin_us;
#define HOST_LOG_N 4096u
struct host_log { u32 tk, slot; u64 t0, t_dem, t_pub; u32 seq; };
static struct host_log g_host_log[HOST_LOG_N];
#endif

static void copy_demod(fm_cvbs_demod_t *dst, const fm_cvbs_demod_t *src)
{
    u8 *db = (u8 *)dst; const u8 *sb = (const u8 *)src;
    for (u32 i = 0; i < sizeof(*dst); i++) db[i] = sb[i];
}

static void worker_job(u32 si)
{
    struct wslot *ws = &g_ws[si];
    struct wjob *j = &ws->j;
    fm_cvbs_demod_t *dm = &g_dm[si];
    u64 tj0 = now_us();
    ws->t_start = tj0;
    int cvbs_ok = 0; u32 rms_x10 = 0, hs = 0;
    u32 woff = calc_wrap_off(j->len, j->status);
    int skip_fft = j->in_holdover ? 2 : 1;
    s32 dbm;
    /* phase 1: demod, parallel (own state; raw path only ever runs alone on slot 0) */
    if (j->radio) dbm = process_radio_frame(dm, &g_dinit[si], j->buf, j->len, &hs, &cvbs_ok, &rms_x10);
    else          dbm = process_iq_frame(j->buf, j->len, woff, j->ant, 1, skip_fft, &hs, &cvbs_ok, &rms_x10);
#ifdef HOSTTEST
    { u64 e = now_us() + g_host_spin_us; while (now_us() < e) { } }
#endif
    u64 t_dem = now_us();
    ws->dem_us = t_dem - tj0;
    /* phase 2: strictly in ticket (= capture) order */
    while (__atomic_load_n(&g_pub, __ATOMIC_ACQUIRE) != ws->tk) sleep_us(100);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    u64 t_now = now_us();
    ws->wait_us = t_now - t_dem;
    g_dp = dm; hsync = hs;
    struct wres r; r.valid = 1; r.dbm = dbm; r.t_now = t_now; r.probe = 0; r.sleep = 0; r.cvbs_ok = cvbs_ok;
    if (cvbs_ok) {
        ever_had_cvbs = 1; last_cvbs_us = t_now; div.unlock_streak = 0u;
        frames++;
        render_canvas(1u, j->freq, BAND_NAMES[j->band], j->ch, dbm, j->ant, div.active_ant, hsync, frames, 1, 0);
        if (j->ant == 0u) {
            u32 interval = (dbm < -68) ? DIV_PROBE_FAST_N : DIV_PROBE_SLOW_N;
            if (++div.probe_ctr >= interval) { div.probe_ctr = 0u; r.probe = 1; }
        }
    } else {
        int is_rf_mute = (rms_x10 < 50u);
        u64 since_cvbs = ever_had_cvbs ? (t_now - last_cvbs_us) : (HOLDOVER_TOTAL_US + 1ULL);
        if (ever_had_cvbs && since_cvbs <= HOLDOVER_TOTAL_US) {
            if (is_rf_mute && since_cvbs <= HOLDOVER_SOFT_US) {
                r.sleep = 5;
            } else {
                int stage = (since_cvbs <= HOLDOVER_SOFT_US) ? 1 : 2;
                frames++;
                render_canvas(1u, j->freq, BAND_NAMES[j->band], j->ch, dbm, j->ant, div.active_ant, hsync, frames, 0, stage);
                if (j->ant == 0u && !is_rf_mute && ++div.unlock_streak >= 2u) r.probe = 2;
                r.sleep = j->radio ? g_sleep_radio : 5;
            }
        } else {
            if (skip_fft == 2 && !j->radio) {
                dbm = process_iq_frame(j->buf, j->len, woff, j->ant, 1, 0, &hs, &cvbs_ok, &rms_x10);
                hsync = hs;
                r.dbm = dbm;
            }
            if (!is_rf_mute || (t_now - last_st_us) >= 250000ULL) {
                frames++;
                render_canvas(1u, j->freq, BAND_NAMES[j->band], j->ch, dbm, j->ant, div.active_ant, hsync, frames, 0, 0);
            }
            if (j->ant == 0u && !is_rf_mute && ++div.probe_ctr >= 4u) { div.probe_ctr = 0u; r.probe = 2; }
            r.sleep = 15;
        }
    }
    ws->r = r;
#ifdef HOSTTEST
    g_host_log[(ws->tk - 1u) % HOST_LOG_N] = (struct host_log){ ws->tk, si, tj0, t_dem, t_now, g_canvas.hdr.seq };
#endif
    ws->t_end = now_us();
    ws->job_us = ws->t_end - tj0;
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&g_pub, ws->tk + 1u, __ATOMIC_RELEASE);
}

static __attribute__((noinline)) void worker_loop(u32 si)
{
    struct wslot *ws = &g_ws[si];
    for (;;) {
        while (!__atomic_load_n(&ws->go, __ATOMIC_ACQUIRE)) { if (__atomic_load_n(&g_wexit, __ATOMIC_RELAXED)) return; sleep_us(100); }
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        __atomic_store_n(&ws->go, 0u, __ATOMIC_RELAXED);
        worker_job(si);
        __atomic_thread_fence(__ATOMIC_RELEASE);
        __atomic_store_n(&ws->done, 1u, __ATOMIC_RELEASE);
    }
}
static __attribute__((noinline)) void worker_main0(void) { worker_loop(0); }
static __attribute__((noinline)) void worker_main1(void) { worker_loop(1); }
static __attribute__((noinline)) void worker_main2(void) { worker_loop(2); }

#ifdef HOSTTEST
extern int pthread_create(unsigned long *, const void *, void *(*)(void *), void *);
static void *host_tramp(void *p) { ((void (*)(void))p)(); return 0; }
static s64 start_thread(void (*fn)(void), void *stack_top)
{
    (void)stack_top; unsigned long t;
    return pthread_create(&t, 0, host_tramp, (void *)fn) == 0 ? 1 : -1;
}
#else
static s64 start_thread(void (*fn)(void), void *stack_top)
{
    register u64 x0 __asm__("x0") = 0x00050f00u; /* VM|FS|FILES|SIGHAND|THREAD|SYSVSEM */
    register u64 x1 __asm__("x1") = (u64)stack_top - 16;
    register u64 x2 __asm__("x2") = 0, x3 __asm__("x3") = 0, x4 __asm__("x4") = 0;
    register u64 x8 __asm__("x8") = 220;
    ((u64 *)x1)[0] = (u64)fn;
    __asm__ volatile(
        "svc #0\n"
        "cbnz x0, 1f\n"
        "ldr x5, [sp]\n"
        "blr x5\n"
        "mov x0, #0\n"
        "mov x8, #93\n"
        "svc #0\n"
        "1:\n"
        : "+r"(x0) : "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x8) : "x5", "memory", "cc");
    return (s64)x0;
}
#endif

/* ---- capture-thread side (only the capture/main thread calls these) ---- */
static void carry_clear(void) { g_carry.valid = 0; g_carry.probe = 0; g_carry.sleep = 0; }
static void collect_oldest(void)
{
    int si = g_inq[0]; for (int i = 1; i < g_inn; i++) g_inq[i - 1] = g_inq[i]; g_inn--;
    struct wslot *ws = &g_ws[si];
    if (!__atomic_load_n(&ws->done, __ATOMIC_ACQUIRE)) { g_join_blk++; while (!__atomic_load_n(&ws->done, __ATOMIC_ACQUIRE)) sleep_us(100); }
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    int pr = g_carry.valid ? g_carry.probe : 0;
    g_carry = ws->r;
    if (pr > g_carry.probe) g_carry.probe = pr;
    g_acc[5] += ws->job_us; g_acc[6] += ws->dem_us;
    g_job_sum[si] += ws->job_us; g_job_n[si]++;
}
static void quiesce_all(void) { while (g_inn > 0) collect_oldest(); }
static s64 start_thread(void (*fn)(void), void *stack_top);
static void worker_start(u32 i)
{
    static void (*const fns[MAXW])(void) = { worker_main0, worker_main1, worker_main2 };
    if (g_w_started >> i & 1u) return;
    if (start_thread(fns[i], g_wstack[i] + sizeof(g_wstack[i])) <= 0) { err_str("worker clone failed\n"); return; }
    g_w_started |= 1u << i;
}
/* fix12: change the worker count (1..MAXW). Joins everything, moves the latest demod state to slot 0,
 * marks slots 1.. for re-seeding from it, starts the extra thread if needed. */
static int set_workers(u32 w)
{
    if (w < 1u || w > MAXW) return -1;
    quiesce_all();
    for (u32 i = 1; i < w; i++) worker_start(i);
    if (!(g_w_started >> (w - 1u) & 1u)) return -1;   /* thread start failed: keep old count */
    if (w != g_nw) {
        if (g_dp != &g_dm[0]) { copy_demod(&g_dm[0], g_dp); g_dinit[0] = 1; g_dp = &g_dm[0]; }
        g_seed = ~1u;
    }
    g_nw = w;
    return 0;
}
static int carry_take(struct wres *out)
{
    if (!g_carry.valid) { out->valid = 0; return 0; }
    *out = g_carry; carry_clear(); return 1;
}
static void pipe_dispatch(void)
{
    int raw = !g_pj.radio;
    if (raw || g_raw_infl) quiesce_all();   /* raw path uses shared spectrum state: run alone */
    if (!raw) g_raw_infl = 0;
    int si = raw ? 0 : (int)(g_tk_next % g_nw);   /* fix12: round-robin by ticket over nw slots */
    for (;;) {   /* GUARD: slot-busy wait, counted as slot_busy in timing.txt (normally 0: we join down to nw-1 before dispatch), 2026-12-07 */
        int busy = 0;
        for (int i = 0; i < g_inn; i++) if (g_inq[i] == si) busy = 1;
        if (!busy) break;
        g_slot_busy++; collect_oldest();
    }
    if (!raw && si > 0 && (g_seed >> si & 1u)) {   /* state handover after a raw job / worker-count change */
        quiesce_all();
        if (g_dinit[0]) { copy_demod(&g_dm[si], &g_dm[0]); g_dinit[si] = 1; } else g_dinit[si] = 0;
        g_seed &= ~(1u << si);
    }
    if (raw) { g_raw_infl = 1; g_seed = ~1u; }
    struct wslot *ws = &g_ws[si];
    ws->j = g_pj; ws->tk = g_tk_next++; __atomic_store_n(&ws->done, 0u, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&ws->go, 1u, __ATOMIC_RELEASE);
    g_inq[g_inn++] = si;
}

/* fix10: read the reply of a pre-sent request now (before any other device command is sent) and keep it. */
static void drain_keep(int fd)
{
    if (!g_rx_pend) return;
    g_rx_pend = 0;
    g_rx_have_ok = (s2_recv(fd, g_rx_q.cmd, &g_rx_rsp, g_rx_buf, ANALOG_IQ_BYTES, 3000) == 0);
    g_rx_have = 1;
}


/* ======================= fix13 additions (all default OFF; no command given = fix12 behaviour) =======================
 * 1. gate-scan N   : measure the radio RX active/idle cycle with 1 ms CMD_SCAN_CH probes (see run_gate_scan)
 * 2. set-phase 1   : time radio-demod requests from a running phase estimate (see struct phase_st)
 * 3. mem-survey    : READ-ONLY survey of SHARERAM 0x73000000..0x73400000 via CMD_READ_MEM (decides set-double; see notes/fix13.md)
 * set-double is NOT implemented (no safe second buffer known; reuse variant does not fit ~51 ms) - notes/fix13.md. */

static u64 isqrt64(u64 x)
{
    u64 r = 0, b = 1ULL << 62;
    while (b > x) b >>= 2;
    while (b) { if (x >= r + b) { x -= r + b; r = (r >> 1) + b; } else r >>= 1; b >>= 2; }
    return r;
}

/* ---- 1. gate-scan: analysis (pure, host-testable) ---- */
#define GS_MAX 4096   /* GUARD: static sample-array size (4096 probes ~ >5 s at ~1.2 ms/probe); scan stops when full; 2026-12-08 */
#define GS_EDGES 64
struct gs_res {
    u32 ok;                   /* 1 = a cycle was found */
    u32 n, thr, rmin, rmax;   /* samples, threshold, min/max of max(rms2,rms3) (x100) */
    u32 nrise, nfall;
    u64 period_us, per_min, per_max, active_us, off_us;
    u64 last_rise_us;         /* absolute now_us() clock */
    u64 rise[GS_EDGES], fall[GS_EDGES];
};
/* t[i] = probe midpoint (us, any clock), r[i] = max(rms2,rms3) x100. Edge = midpoint between the two samples around the change. */
static void gs_analyze(const u64 *t, const u32 *r, u32 n, struct gs_res *o)
{
    u8 *z = (u8 *)o; for (size_t i = 0; i < sizeof(*o); i++) z[i] = 0;
    o->n = n;
    if (n < 8u) return;
    u32 mn = 0xffffffffu, mx = 0;
    for (u32 i = 0; i < n; i++) { if (r[i] < mn) mn = r[i]; if (r[i] > mx) mx = r[i]; }
    o->rmin = mn; o->rmax = mx;
    if (mx < 2u * (mn ? mn : 1u)) return;                      /* no bimodal signal: continuous or all muted */
    o->thr = (u32)isqrt64((u64)(mn ? mn : 1u) * (u64)mx);      /* geometric mean of low and high level */
    u32 st = r[0] >= o->thr;
    for (u32 i = 1; i + 1u < n; i++) {
        u32 a = r[i] >= o->thr;
        if (a != st && (r[i + 1u] >= o->thr) == a) {            /* change must persist for 2 samples (glitch filter) */
            u64 te = (t[i - 1u] + t[i]) / 2u;
            if (a) { if (o->nrise < GS_EDGES) o->rise[o->nrise] = te; o->nrise++; }
            else   { if (o->nfall < GS_EDGES) o->fall[o->nfall] = te; o->nfall++; }
            st = a;
        }
    }
    u32 nr = o->nrise < GS_EDGES ? o->nrise : GS_EDGES, nf = o->nfall < GS_EDGES ? o->nfall : GS_EDGES;
    if (nr < 2u || nf < 1u) return;
    u64 pmin = ~0ULL, pmax = 0;
    for (u32 i = 1; i < nr; i++) { u64 d = o->rise[i] - o->rise[i - 1u]; if (d < pmin) pmin = d; if (d > pmax) pmax = d; }
    o->period_us = (o->rise[nr - 1u] - o->rise[0]) / (nr - 1u);
    o->per_min = pmin; o->per_max = pmax;
    u64 as = 0, ac = 0, os = 0, oc = 0;
    for (u32 i = 0; i < nr; i++) for (u32 j = 0; j < nf; j++) if (o->fall[j] > o->rise[i]) { as += o->fall[j] - o->rise[i]; ac++; break; }
    for (u32 j = 0; j < nf; j++) for (u32 i = 0; i < nr; i++) if (o->rise[i] > o->fall[j]) { os += o->rise[i] - o->fall[j]; oc++; break; }
    if (ac) o->active_us = as / ac;
    if (oc) o->off_us = os / oc;
    o->last_rise_us = o->rise[nr - 1u];
    o->ok = 1;
}

/* ---- 2. phase tracker (pure, host-testable) ----
 * E = estimated absolute time (now_us clock) of one ACTIVE-phase start; P = cycle period. Edges at E + k*P.
 * A capture is aimed to START at E + margin + k*P. Sync (gated) requests use the hook's own wait-for-active loop
 * and teach E: capture start S = header_time - capture_len - TAIL; the hook finds the open gate up to ~10 ms late
 * (1 ms probe + 8 ms delay steps), so E = S - LATE. Every sync_n windows (and after any short reply) one gated window
 * re-syncs. Between syncs the request carries NO wait-for-active flag and is sent at the planned time. */
#define PH_TAIL_US 1000u    /* capture end -> header sent (rms scan etc.), guess */
#define PH_LATE_US 4000u    /* mean lateness of the hook's gate detection, guess */
struct phase_st {
    u32 on, valid, margin, sync_n, since, force, freq, best_len;
    u32 P, L;                 /* period (us), request-send -> capture-start latency (us) */
    u64 E;
    /* counters for timing.txt (reset every 20 windows) */
    u32 n_sync, n_ungated, n_part, n_wait, n_err; s64 err_sum; u64 wait_sum;
};
static struct phase_st g_ph = { 0, 0, 4000u, 10u, 0, 0, 0, 0, 110000u, 3000u, 0, 0, 0, 0, 0, 0, 0, 0 };
static u32 g_gscan_ms, g_memsurvey;
static s64 g_ph_last_err;

static int ph_next_gated(const struct phase_st *p) { return !(p->valid && p->since < p->sync_n && !p->force); }
/* absolute time at which the (ungated) request must be sent so the capture starts at the next planned slot */
static u64 ph_send_at(const struct phase_st *p, u64 now)
{
    u64 base = p->E + p->margin;
    u64 need = now + p->L;
    u64 k = need <= base ? 0 : (need - base + p->P - 1u) / p->P;
    return base + k * p->P - p->L;
}
static s64 ph_round_div(s64 a, s64 b) { return (a >= 0 ? a + b / 2 : a - b / 2) / b; }
/* call right after a reply was received. gated = request carried WAIT_ACTIVE. returns signed phase error (us) for gated syncs, 0 otherwise */
static s64 ph_after_reply(struct phase_st *p, int gated, u32 rsp_len, u64 t_send, u64 t_hdr, u32 cap_us)
{
    s64 err = 0;
    u64 S = t_hdr - cap_us - PH_TAIL_US;
    if (gated) {
        s64 m = (s64)(S - PH_LATE_US) - (s64)p->E;
        if (p->valid) {
            s64 k = ph_round_div(m, (s64)p->P);
            s64 d = m - k * (s64)p->P;
            err = d;
            if (k >= 1) { s64 dp = d / (4 * k); if (dp > 300) dp = 300; if (dp < -300) dp = -300; s64 np = (s64)p->P + dp; if (np < 60000) np = 60000; if (np > 160000) np = 160000; p->P = (u32)np; }
            p->E = (u64)((s64)p->E + k * (s64)p->P + d / 2);
            p->err_sum += d; p->n_err++;
        } else {
            p->E = S - PH_LATE_US; p->valid = 1;
        }
        p->since = 0; p->force = 0; p->n_sync++;
    } else {
        p->since++; p->n_ungated++;
        if (p->best_len && rsp_len * 5u < p->best_len * 4u) { p->force = 1; p->n_part++; }   /* < 80% of best: edge-cut window */
        else {
            s64 lm = (s64)(t_hdr - t_send) - (s64)cap_us - (s64)PH_TAIL_US;
            if (lm >= 0 && lm <= 40000) p->L = (u32)((s64)p->L + (lm - (s64)p->L) / 4);
        }
    }
    if (rsp_len > p->best_len) p->best_len = rsp_len; else p->best_len -= p->best_len / 256u;
    return err;
}
static void ph_reset(struct phase_st *p) { p->valid = 0; p->since = 0; p->force = 0; p->best_len = 0; }
static void ph_wait_before_send(struct phase_st *p)
{
    u64 now = now_us();
    u64 at = ph_send_at(p, now);
    if (at > now) { u64 w = at - now; if (w > 200000u) w = 200000u; sleep_us((u32)w); p->wait_sum += w; p->n_wait++; }   /* GUARD: never sleep >200 ms on a bad estimate; 2026-12-08 */
}

/* ---- 1. gate-scan: capture ----
 * RADIO CALL USED: CMD_SCAN_CH (11), the same call diversity_probe() already sends every 6-18 frames, with a1 = 0x1e000 B
 * = 15360 samples = 1 ms at 15.36 MS/s (the hook's own gate probe in run_iq_capture uses exactly this length through the same
 * run_iq_capture_once). Hook side: tune_5g_sync(nf) -> rewrites the L1C scan-slot words with the SAME nf (a no-op value;
 * it returns at once because L1C_RF_CUR_NF already == nf, no 35 ms settle), then a 1 ms 2-antenna DMA capture into the
 * existing I/Q buffer, then rms of both antennas in the reply (32 B, no bulk payload). Nothing else is touched.
 * Back-to-back probes, so the step is the USB round trip (probe 1 ms + command turnaround); each timestamp is recorded. */
static u64 g_gs_t[GS_MAX]; static u32 g_gs_r[GS_MAX], g_gs_r2[GS_MAX], g_gs_r3[GS_MAX], g_gs_ns[GS_MAX], g_gs_st[GS_MAX], g_gs_rtt[GS_MAX];
static char g_gs_txt[GS_MAX * 40u + 4096u];
static struct gs_res g_gr;
static void run_gate_scan(int fd, u32 nf, u32 ms)
{
    if (ms < 100u) ms = 100u;
    if (ms > 5000u) ms = 5000u;
    u32 n = 0; u64 t_start = now_us(); int fail = 0;
    while (n < GS_MAX && (now_us() - t_start) < (u64)ms * 1000u) {
        struct odji_rsp rsp; u32 res[8] = {0};
        u64 t0 = now_us();
        if (s2_cmd(fd, CMD_SCAN_CH, nf, 0x0001e000u, 0, 0, &rsp, res, sizeof(res), 2000) != 0) { fail = 1; break; }
        u64 t1 = now_us();
        g_gs_t[n] = (t0 + t1) / 2u; g_gs_rtt[n] = (u32)(t1 - t0);
        g_gs_r2[n] = res[4]; g_gs_r3[n] = res[6]; g_gs_r[n] = res[4] > res[6] ? res[4] : res[6];
        g_gs_ns[n] = res[2]; g_gs_st[n] = res[3];
        n++;
    }
    struct gs_res *gr = &g_gr;
    gs_analyze(g_gs_t, g_gs_r, n, gr);
    char *p = g_gs_txt;
    p = buf_str(p, "# fix13 gate-scan: CMD_SCAN_CH 1 ms probes (a1=0x1e000), nf=0x"); p = buf_hex16(p, nf);
    p = buf_str(p, " requested_ms="); p = buf_u64(p, ms);
    p = buf_str(p, " samples="); p = buf_u64(p, n);
    p = buf_str(p, fail ? " ABORTED_ON_USB_ERROR\n" : "\n");
    p = buf_str(p, "# cycle_found="); p = buf_u64(p, gr->ok);
    p = buf_str(p, " thr="); p = buf_u64(p, gr->thr);
    p = buf_str(p, " rms_min="); p = buf_u64(p, gr->rmin);
    p = buf_str(p, " rms_max="); p = buf_u64(p, gr->rmax);
    p = buf_str(p, " rises="); p = buf_u64(p, gr->nrise);
    p = buf_str(p, " falls="); p = buf_u64(p, gr->nfall); p = buf_str(p, "\n");
    p = buf_str(p, "# period_us="); p = buf_u64(p, gr->period_us);
    p = buf_str(p, " period_min_us="); p = buf_u64(p, gr->per_min);
    p = buf_str(p, " period_max_us="); p = buf_u64(p, gr->per_max);
    p = buf_str(p, " active_us="); p = buf_u64(p, gr->active_us);
    p = buf_str(p, " off_us="); p = buf_u64(p, gr->off_us);
    p = buf_str(p, " last_rise_abs_us="); p = buf_u64(p, gr->last_rise_us);
    p = buf_str(p, " last_rise_phase_us="); p = buf_u64(p, gr->period_us ? gr->last_rise_us % gr->period_us : 0);
    p = buf_str(p, " probe_step_us_avg="); p = buf_u64(p, n > 1 ? (g_gs_t[n - 1u] - g_gs_t[0]) / (n - 1u) : 0); p = buf_str(p, "\n");
    p = buf_str(p, "# rise_times_us_rel:"); for (u32 i = 0; i < gr->nrise && i < GS_EDGES; i++) { p = buf_str(p, " "); p = buf_u64(p, gr->rise[i] - g_gs_t[0]); } p = buf_str(p, "\n");
    p = buf_str(p, "# fall_times_us_rel:"); for (u32 i = 0; i < gr->nfall && i < GS_EDGES; i++) { p = buf_str(p, " "); p = buf_u64(p, gr->fall[i] - g_gs_t[0]); } p = buf_str(p, "\n");
    p = buf_str(p, "# t_us_rel rtt_us rms2_x100 rms3_x100 nsamp st active\n");
    for (u32 i = 0; i < n; i++) {
        p = buf_u64(p, g_gs_t[i] - g_gs_t[0]); p = buf_str(p, " "); p = buf_u64(p, g_gs_rtt[i]); p = buf_str(p, " ");
        p = buf_u64(p, g_gs_r2[i]); p = buf_str(p, " "); p = buf_u64(p, g_gs_r3[i]); p = buf_str(p, " ");
        p = buf_u64(p, g_gs_ns[i]); p = buf_str(p, " "); p = buf_u64(p, g_gs_st[i]); p = buf_str(p, g_gs_r[i] >= gr->thr && gr->ok ? " 1\n" : " 0\n");
    }
    write_file_atomic(ODJI_DIR "/gatecycle.tmp", ODJI_DIR "/gatecycle.txt", g_gs_txt, (size_t)(p - g_gs_txt));
    if (gr->ok && gr->period_us >= 60000u && gr->period_us <= 160000u) {   /* feed set-phase */
        g_ph.P = (u32)gr->period_us; g_ph.E = gr->last_rise_us; g_ph.valid = 1; g_ph.since = 0; g_ph.force = 0;
    }
}

/* ---- 3. mem-survey: READ-ONLY, CMD_READ_MEM in 64 KB blocks over SHARERAM (hook allows 0x73000000..0x73400000, s2_addr_guard.h) ----
 * per block: 3 reads (back-to-back, back-to-back, +100 ms) -> zero-word share, FNV hash, words changed between reads 1-2 and 2-3.
 * Blocks that are all-zero and never change are candidates for a second capture buffer; changing blocks are in use. The capture
 * buffer itself 0x731d8000..0x733b8000 is expected to differ. NOTHING is written to the radio. ~13 s without video. */
static u8 g_ms_buf[3][65536];
static char g_ms_txt[8192];
static void run_mem_survey(int fd)
{
    char *p = g_ms_txt;
    p = buf_str(p, "# fix13 mem-survey READ-ONLY CMD_READ_MEM 64 KB blocks. addr zero_words(of 16384) fnv1 changed_1to2 changed_2to3 -- capture buffer is 0x731d8000..0x733b8000\n");
    for (u32 blk = 0; blk < 64u; blk++) {
        u32 addr = 0x73000000u + blk * 0x10000u; u32 ok = 1;
        for (int r = 0; r < 3 && ok; r++) {
            struct odji_rsp rsp;
            if (r == 2) sleep_ms(100);
            if (s2_cmd(fd, CMD_READ_MEM, addr, 0x10000u, 0, 0, &rsp, g_ms_buf[r], 0x10000u, 2000) != 0 || rsp.len != 0x10000u || rsp.status != 0u) ok = 0;
        }
        p = buf_str(p, "0x"); p = buf_hex16(p, addr >> 16); p = buf_str(p, "0000 ");
        if (!ok) { p = buf_str(p, "FAILED\n"); break; }
        const u32 *a = (const u32 *)g_ms_buf[0], *b = (const u32 *)g_ms_buf[1], *c = (const u32 *)g_ms_buf[2];
        u32 z = 0, c12 = 0, c23 = 0, h = 2166136261u;
        for (u32 i = 0; i < 16384u; i++) { if (!a[i]) z++; if (a[i] != b[i]) c12++; if (b[i] != c[i]) c23++; h = (h ^ a[i]) * 16777619u; }
        p = buf_u64(p, z); p = buf_str(p, " "); p = buf_hex16(p, h >> 16); p = buf_hex16(p, h); p = buf_str(p, " ");
        p = buf_u64(p, c12); p = buf_str(p, " "); p = buf_u64(p, c23); p = buf_str(p, "\n");
    }
    write_file_atomic(ODJI_DIR "/memsurvey.tmp", ODJI_DIR "/memsurvey.txt", g_ms_txt, (size_t)(p - g_ms_txt));
}


/* ======================= fix14 additions: r32 / w32 debug peek-poke (default OFF; no command = fix13 behaviour) =======================
 * analog.cmd:  r32 ADDR [COUNT]   read COUNT (1..64) words via CMD_R32, append "r32 0xADDR 0xVALUE" lines to peek.txt
 *              w32 ADDR VAL       write ONE word via CMD_W32, only if ADDR is 4-aligned, inside 0x71200000..0x712FFFFF (L1C DTCM; ITCM
 *                                 0x710xxxxx writes crash the radio) and s2_is_write_forbidden(ADDR) is false (TX chain / CP-TX release
 *                                 registers; same predicate and constants as OpenDJI s2_addr_guard.h, MIT). Old value is read first, then write,
 *                                 then read back; all three are logged. Every refusal is logged too (no silent drops).
 * The parser only QUEUES; the queue is executed on the USB-owning thread in the gate-scan block, after quiesce_all()+drain_keep(),
 * so request ordering/seq of the capture loop is untouched. Receive-only policy kept: TX registers can never be written. */
#define PEEK_Q       16
#define PEEK_MAXCNT  64u   /* GUARD: max words per r32 (the brief's limit; sizes the stack/log buffers; over-limit is refused and logged, not clamped), 2026-12-08 */
#define PEEK_W_LO    0x71200000u
#define PEEK_W_HI    0x712fffffu
#define S2_TXDFE_LO  0x52080000u
#define S2_TXDFE_HI  0x520a0000u
#define S2_CPTX_LO   0x50013150u
#define S2_CPTX_HI   0x50013160u
static int s2_is_write_forbidden(u32 addr)
{
    if (addr >= S2_TXDFE_LO && addr < S2_TXDFE_HI) return 1;
    if (addr >= S2_CPTX_LO  && addr < S2_CPTX_HI)  return 1;
    return 0;
}
enum { PK_NONE = 0, PK_R32 = 1, PK_W32 = 2, PK_REFUSE = 3 };
struct peek_cmd { u32 kind, addr, val, count; const char *why; char txt[72]; };
static struct peek_cmd g_peek[PEEK_Q];
static u32 g_peek_n, g_peek_dropped;

/* strict hex: optional 0x, 1..8 digits, then space/tab/NUL. returns 0 ok */
static int peek_hex(const char **sp, u32 *out)
{
    const char *s = *sp; u32 v = 0; int nd = 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    for (;; s++) {
        char c = *s; u32 d;
        if (c >= '0' && c <= '9') d = (u32)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (u32)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (u32)(c - 'A' + 10);
        else break;
        if (++nd > 8) return -1;
        v = (v << 4) | d;
    }
    if (!nd || (*s && *s != ' ' && *s != '\t')) return -1;
    *out = v; *sp = s;
    return 0;
}
static const char *peek_skip(const char *s) { while (*s == ' ' || *s == '\t') s++; return s; }

/* reason a w32 to addr must be refused, or 0 if allowed (pure, host-tested) */
static const char *peek_w32_why(u32 addr)
{
    if (addr & 3u) return "not 4-aligned";
    if (addr < PEEK_W_LO || addr > PEEK_W_HI) return "outside 0x71200000..0x712FFFFF (L1C DTCM only)";
    if (s2_is_write_forbidden(addr)) return "s2_is_write_forbidden (TX chain)";
    return 0;
}

/* parse one analog.cmd line. 0 = not a peek command; 1 = peek command (kind PK_R32/PK_W32, or PK_REFUSE with c->why) */
static int peek_parse(const char *line, struct peek_cmd *c)
{
    int w = starts_with(line, "w32 "), r = starts_with(line, "r32 ");
    mset(c, 0, sizeof(*c));
    if (!w && !r) return 0;
    { u32 i = 0; while (line[i] && i < sizeof(c->txt) - 1u) { c->txt[i] = line[i]; i++; } c->txt[i] = 0; }
    const char *p = peek_skip(line + 4);
    if (peek_hex(&p, &c->addr)) { c->kind = PK_REFUSE; c->why = "bad ADDR"; return 1; }
    p = peek_skip(p);
    if (r) {
        c->count = 1;
        if (*p) {
            s32 n = parse_dec(p);
            if (n < 1 || n > (s32)PEEK_MAXCNT) { c->kind = PK_REFUSE; c->why = "COUNT not 1..64"; return 1; }
            c->count = (u32)n;
        }
        if (c->addr & 3u) { c->kind = PK_REFUSE; c->why = "not 4-aligned"; return 1; }
        if (c->addr > 0u - c->count * 4u) { c->kind = PK_REFUSE; c->why = "range wraps"; return 1; }
        c->kind = PK_R32; return 1;
    }
    if (peek_hex(&p, &c->val)) { c->kind = PK_REFUSE; c->why = "bad or missing VAL"; return 1; }
    c->why = peek_w32_why(c->addr);
    c->kind = c->why ? PK_REFUSE : PK_W32;
    return 1;
}

/* called from the analog.cmd parser; returns 1 if the line was a peek command */
static int peek_queue(const char *line)
{
    struct peek_cmd c;
    if (!peek_parse(line, &c)) return 0;
    if (g_peek_n >= PEEK_Q) { g_peek_dropped++; return 1; }   /* counted and logged by run_peek_queue */
    g_peek[g_peek_n++] = c;
    return 1;
}

static char *peek_ts(char *p)
{
    struct timespec ts = {0, 0};
    sc6(SYS_clock_gettime, 0 /* CLOCK_REALTIME */, (u64)&ts, 0, 0, 0, 0);
    p = buf_u64(p, (u64)ts.tv_sec); *p++ = '.';
    u32 ms = (u32)(ts.tv_nsec / 1000000); *p++ = (char)('0' + ms / 100); *p++ = (char)('0' + (ms / 10) % 10); *p++ = (char)('0' + ms % 10);
    *p++ = ' '; *p = 0; return p;
}
static char *peek_h8(char *p, u32 v) { p = buf_str(p, "0x"); p = buf_hex16(p, v >> 16); return buf_hex16(p, v); }
static void peek_append(const char *s, size_t n)
{
    s64 f = sys_open(ODJI_DIR "/peek.txt", O_WRONLY | O_CREAT | 02000 /* O_APPEND */, 0644);
    if (f < 0) return;
    sys_write((int)f, s, n); sys_close((int)f);
}
/* words read via the hook's CMD_R32; 0 ok */
static int peek_rd(int fd, u32 addr, u32 count, u32 *out, u32 *status)
{
    struct odji_rsp rsp; *status = 0;
    if (s2_cmd(fd, CMD_R32, addr, count, 0, 0, &rsp, out, count * 4u, 2000) != 0) { *status = 0xffffffffu; return -1; }
    *status = rsp.status;
    return (rsp.status == 0u && rsp.len == count * 4u) ? 0 : -1;
}

static char g_peek_txt[PEEK_MAXCNT * 48u + 512u];
static void run_peek_queue(int fd)
{
    u32 n = g_peek_n; g_peek_n = 0;
    if (g_peek_dropped) {
        char *p = peek_ts(g_peek_txt); p = buf_str(p, "REFUSED peek queue full, dropped "); p = buf_u64(p, g_peek_dropped); p = buf_str(p, " command(s)\n");
        g_peek_dropped = 0; peek_append(g_peek_txt, (size_t)(p - g_peek_txt));
    }
    for (u32 i = 0; i < n; i++) {
        struct peek_cmd c = g_peek[i]; u32 st = 0, v[PEEK_MAXCNT];
        char *p = g_peek_txt; *p = 0;
        if (c.kind == PK_REFUSE) {
            p = peek_ts(p); p = buf_str(p, "REFUSED '"); p = buf_str(p, c.txt); p = buf_str(p, "': "); p = buf_str(p, c.why); p = buf_str(p, "\n");
        } else if (c.kind == PK_R32) {
            if (peek_rd(fd, c.addr, c.count, v, &st) != 0) {
                p = peek_ts(p); p = buf_str(p, "r32 FAILED addr="); p = peek_h8(p, c.addr); p = buf_str(p, " status="); p = peek_h8(p, st); p = buf_str(p, "\n");
            } else {
                for (u32 k = 0; k < c.count; k++) {
                    p = peek_ts(p); p = buf_str(p, "r32 "); p = peek_h8(p, c.addr + k * 4u); p = buf_str(p, " "); p = peek_h8(p, v[k]); p = buf_str(p, "\n");
                }
            }
        } else {   /* PK_W32 */
            u32 old = 0, nw = 0, rb = 0, st1 = 0, st2 = 0;
            struct odji_rsp rsp;
            if (peek_rd(fd, c.addr, 1, &old, &st1) != 0) {
                p = peek_ts(p); p = buf_str(p, "w32 ABORTED (old-value read failed) addr="); p = peek_h8(p, c.addr); p = buf_str(p, " status="); p = peek_h8(p, st1); p = buf_str(p, "\n");
            } else {
                int wr = s2_cmd(fd, CMD_W32, c.addr, c.val, 0, 0, &rsp, &rb, 4u, 3000);
                if (wr != 0 || rsp.status != 0u) {
                    p = peek_ts(p); p = buf_str(p, "w32 FAILED addr="); p = peek_h8(p, c.addr); p = buf_str(p, " status="); p = peek_h8(p, wr ? 0xffffffffu : rsp.status); p = buf_str(p, "\n");
                } else {
                    if (peek_rd(fd, c.addr, 1, &nw, &st2) != 0) nw = 0xdeadbeefu;
                    p = peek_ts(p); p = buf_str(p, "w32 "); p = peek_h8(p, c.addr); p = buf_str(p, " old "); p = peek_h8(p, old);
                    p = buf_str(p, " new "); p = peek_h8(p, c.val); p = buf_str(p, " readback "); p = peek_h8(p, rb);
                    p = buf_str(p, " reread "); p = peek_h8(p, nw); p = buf_str(p, "\n");
                }
            }
        }
        peek_append(g_peek_txt, (size_t)(p - g_peek_txt));
    }
}

int c_main(int argc, char **argv)
{
    sys_mkdir(ODJI_DIR, 0777);
    load_saved_scan_results();

    int mode_scan_once = 0;
    int scan_all = 0;
    int mode_analog_test = 0;
    u32 test_freq = 5806u;
    u32 test_frames = 8u;
    const char *ppm_out = NULL;

    for (int i = 1; i < argc; i++) {
        if (streq(argv[i], "--scan-once")) {
            mode_scan_once = 1;
            if (i + 1 < argc && streq(argv[i + 1], "all")) { scan_all = 1; i++; }
            else if (i + 1 < argc && streq(argv[i + 1], "common")) { scan_all = 0; i++; }
        } else if (streq(argv[i], "--analog") && i + 1 < argc) {
            mode_analog_test = 1;
            test_freq = (u32)parse_dec(argv[++i]);
        } else if (streq(argv[i], "--frames") && i + 1 < argc) {
            test_frames = (u32)parse_dec(argv[++i]);
        } else if (streq(argv[i], "--ppm") && i + 1 < argc) {
            ppm_out = argv[++i];
        } else if (streq(argv[i], "--help") || streq(argv[i], "-h")) {
            out_str("Usage: s2_sdr_daemon [--daemon | --scan-once [common|all] | --analog <MHz> [--frames N] [--ppm file]]\n");
            return 0;
        }
    }

    int fd = open_sparrow2_bulk10();
    if (fd < 0) {
        err_str("ERROR: Sparrow2 2ca3:1020 usb0bulk10 not available (run s2_ap_bringup.py first)\n");
        return 1;
    }

    struct odji_rsp rsp;
    u32 pinfo[8] = {0};
    if (s2_cmd(fd, CMD_PING, 0, 0, 0, 0, &rsp, pinfo, sizeof(pinfo), 3000) != 0) {
        err_str("ERROR: Sparrow2 AP hook ping failed\n");
        close_sparrow2_bulk10(fd);
        return 1;
    }

    u64 t_start = now_us();

    /* Mode 1: One-shot live 5 GHz hardware channel scan + canvas snapshot */
    if (mode_scan_once) {
        u32 bb = 4, bc = 4; s32 bdb = -100;
        run_live_scan(fd, scan_all, &bb, &bc, &bdb);
        u32 nf = mhz_to_nf(BAND_FREQ[bb][bc]);
        u32 tres[2] = {0};
        s2_cmd(fd, CMD_TUNE_5G, nf, 0, 0, 0, &rsp, tres, sizeof(tres), 3000);
        u32 hsync = 0, rms_x10 = 0;
        int cvbs_ok = 0;
        if (s2_cmd(fd, CMD_IQ_CAPTURE, 0x00103100u, 0x0003c000u, 0x0cu, 0xffffu,
                   &rsp, g_iq_buf, sizeof(g_iq_buf), 4000) == 0) {
            u32 woff = calc_wrap_off(rsp.len, rsp.status);
            bdb = process_iq_frame(g_iq_buf, rsp.len, woff, 0u, 0, 0, &hsync, &cvbs_ok, &rms_x10);
        }
        render_canvas(1u, BAND_FREQ[bb][bc], BAND_NAMES[bb], bc + 1u, bdb, 0u, 0u, hsync, 1u, cvbs_ok, 0);
        if (ppm_out) save_canvas_ppm(ppm_out);
        write_analog_status(bdb > -84 ? 1 : 0, bdb, 1u, (u32)((now_us() - t_start) / 1000000ULL));
        close_sparrow2_bulk10(fd);
        return 0;
    }

    /* Mode 2: Live analog RX test on a chosen frequency for N frames + optional PPM */
    if (mode_analog_test) {
        u32 nf = mhz_to_nf(test_freq);
        if (!nf) { err_str("ERROR: freq out of calibrated 5 GHz range\n"); close_sparrow2_bulk10(fd); return 2; }
        u32 rb = 0, tres[2] = {0};
        s2_cmd(fd, CMD_SET_BW, 4u, 0, 0, 0, &rsp, &rb, 4u, 3000);
        s2_cmd(fd, CMD_TUNE_5G, nf, 0, 0, 0, &rsp, tres, sizeof(tres), 3000);
        s32 dbm = -105; u32 hsync = 0, rms_x10 = 0; int cvbs_ok = 0;
        for (u32 f = 1u; f <= test_frames; f++) {
            s32 f_dbm = -110;
            for (int tries = 0; tries < 3; tries++) {
                if (s2_cmd(fd, CMD_IQ_CAPTURE, 0x00103100u, ANALOG_IQ_BYTES, 0x04u,
                           IQ_FLAG_WAIT_ACTIVE | 0xffffu,
                           &rsp, g_iq_buf, sizeof(g_iq_buf), 4000) == 0) {
                    u32 woff = calc_wrap_off(rsp.len, rsp.status);
                    f_dbm = process_iq_frame(g_iq_buf, rsp.len, woff, 1u, 1, 1, &hsync, &cvbs_ok, &rms_x10);
                    if (cvbs_ok || f_dbm > -80) break;
                }
                sleep_ms(12);
            }
            if (f_dbm > dbm || f == 1u) dbm = f_dbm;
            render_canvas(1u, test_freq, "A", 4u, dbm, 1u, 0u, hsync, f, cvbs_ok, 0);
        }
        if (ppm_out) save_canvas_ppm(ppm_out);
        write_analog_status(cvbs_ok || dbm > -84 ? 1 : 0, dbm, test_frames,
                            (u32)((now_us() - t_start) / 1000000ULL));
        char msg[160], *mp = msg;
        mp = buf_str(mp, "ANALOG RX OK freq="); mp = buf_u64(mp, test_freq);
        mp = buf_str(mp, "MHz nf=0x"); mp = buf_hex16(mp, nf);
        mp = buf_str(mp, " frames="); mp = buf_u64(mp, test_frames);
        mp = buf_str(mp, " sig="); mp = buf_s64(mp, dbm);
        mp = buf_str(mp, "dBm hsync="); mp = buf_u64(mp, g_demod.hsync_count);
        mp = buf_str(mp, " vsync="); mp = buf_u64(mp, g_demod.vsync_count);
        mp = buf_str(mp, " cvbs="); mp = buf_u64(mp, (u64)cvbs_ok);
        mp = buf_str(mp, "\n");
        out_str(msg);
        close_sparrow2_bulk10(fd);
        return 0;
    }

    /* Mode 3: Full continuous background daemon */
    out_str("s2_sdr_daemon v2 online (Sparrow2 USB3 5GHz SDR <-> ODJI analog-menu)\n");
    int cur_mode = 0;      /* 0=digital, 1=analog */
    u32 cur_freq = 5806u;
    u32 cur_band = 4u;
    u32 cur_ch   = 5u;
    u32 cur_ant  = 0u;     /* 0=AUTO diversity, 1=ANT2, 2=ANT3 */
    s32 cur_dbm  = -105;
    size_t cmd_pos = 0u;

    /* Holdover & diversity state */
    u64 last_cmd_us   = 0ULL;
    diversity_reset(&div);
    worker_start(0); worker_start(1);
    if ((g_w_started & 3u) != 3u) return 1;

    {
        static char tmpc[8192];
        s64 cfd = sys_open(PATH_ANALOG_CMD, O_RDONLY, 0);
        if (cfd >= 0) {
            s64 n = sys_read((int)cfd, tmpc, sizeof(tmpc));
            if (n > 0) cmd_pos = (size_t)n;
            sys_close((int)cfd);
        }
    }
    write_analog_status(0, cur_dbm, 0u, 0u);

    for (;;) {
        u64 t_now = now_us();
        if (cur_mode != 1 && g_inn) { quiesce_all(); carry_clear(); }   /* fix11: no job in flight outside analog mode */

        /* 1-2. Poll menu.cmd + analog.cmd at least every 40 ms (keeps <40 ms UI responsiveness without hot-loop syscall overhead) */
        if (cur_mode == 0 || (t_now - last_cmd_us) >= 40000ULL) {
            last_cmd_us = t_now;

            char mbuf[64];
            s64 mfd = sys_open(PATH_MENU_CMD, O_RDONLY, 0);
            if (mfd >= 0) {
                s64 mn = sys_read((int)mfd, mbuf, sizeof(mbuf) - 1);
                sys_close((int)mfd);
                sys_unlink(PATH_MENU_CMD);
                if (mn > 0) {
                    quiesce_all(); carry_clear();   /* fix11: menu commands touch shared state */
                    mbuf[mn] = 0;
                    if (starts_with(mbuf, "analog") || starts_with(mbuf, "open")) {
                        s64 tfd = sys_open(PATH_ANALOG_ON, O_WRONLY | O_CREAT | O_TRUNC, 0666);
                        if (tfd >= 0) sys_close((int)tfd);
                    } else if (starts_with(mbuf, "close")) {
                        sys_unlink(PATH_ANALOG_ON);
                    } else if (starts_with(mbuf, "status")) {
                        write_analog_status(cur_mode && (ever_had_cvbs || cur_dbm > -84), cur_dbm, frames,
                                            (u32)((t_now - t_start) / 1000000ULL));
                    }
                }
            }

            static char cbuf[16384];
            s64 cfd = sys_open(PATH_ANALOG_CMD, O_RDONLY, 0);
            if (cfd >= 0) {
                s64 cn = sys_read((int)cfd, cbuf, sizeof(cbuf) - 1);
                sys_close((int)cfd);
                if (cn > 0) {
                    cbuf[cn] = 0;
                    if ((size_t)cn < cmd_pos) cmd_pos = 0u;
                    if ((size_t)cn != cmd_pos) { quiesce_all(); carry_clear(); drain_keep(fd); }   /* fix10: new commands may talk to the device; fix11: and touch shared state */
                    char *line = cbuf + cmd_pos;
                    while (*line) {
                        char *nl = line;
                        while (*nl && *nl != '\n' && *nl != '\r') nl++;
                        char saved = *nl;
                        *nl = 0;
                        if (starts_with(line, "set-mode analog")) {
                            const char *fp = line;
                            while (*fp && !starts_with(fp, "freq ")) fp++;
                            if (starts_with(fp, "freq ")) cur_freq = (u32)parse_dec(fp + 5);
                            const char *bp = line;
                            while (*bp && !starts_with(bp, "band ")) bp++;
                            if (starts_with(bp, "band ")) {
                                for (u32 bi = 0; bi < 11u; bi++)
                                    if (BAND_NAMES[bi][0] == bp[5]) cur_band = bi;
                            }
                            const char *cp = line;
                            while (*cp && !starts_with(cp, "ch ")) cp++;
                            if (starts_with(cp, "ch ")) cur_ch = (u32)parse_dec(cp + 3);

                            u32 nf = mhz_to_nf(cur_freq);
                            if (nf) {
                                u32 rb = 0, tres[2] = {0};
                                s2_cmd(fd, CMD_SET_BW, 4u, 0, 0, 0, &rsp, &rb, 4u, 3000);
                                s2_cmd(fd, CMD_TUNE_5G, nf, 0, 0, 0, &rsp, tres, sizeof(tres), 3000);
                                cur_mode = 1;
                                /* Reset demodulator, holdover, spectrum peak, and probe best antenna immediately */
                                for (int di = 0; di < MAXW; di++) g_dinit[di] = 0;
                                ever_had_cvbs  = 0;
                                last_cvbs_us   = 0ULL;
                                mset(g_psd_peak, 0, sizeof(g_psd_peak));
                                diversity_reset(&div);
                                if (cur_ant == 0u) diversity_probe(fd, nf, 1, &div);
                            }
                        } else if (starts_with(line, "set-mode digital")) {
                            cur_mode = 0;
                            for (int di = 0; di < MAXW; di++) g_dinit[di] = 0;
                            ever_had_cvbs  = 0;
                            restore_digital_mode(fd);
                            render_canvas(0u, cur_freq, BAND_NAMES[cur_band], cur_ch, -110,
                                          cur_ant, div.active_ant, 0u, ++frames, 0, 0);
                        } else if (starts_with(line, "search ")) {
                            int do_all = starts_with(line + 7, "all");
                            u32 bb = cur_band, bc = cur_ch > 0 ? cur_ch - 1u : 0u;
                            run_live_scan(fd, do_all, &bb, &bc, &cur_dbm);
                            cur_band = bb; cur_ch = bc + 1u; cur_freq = BAND_FREQ[bb][bc];
                            for (int di = 0; di < MAXW; di++) g_dinit[di] = 0;
                            ever_had_cvbs  = 0;
                            u32 nf = mhz_to_nf(cur_freq);
                            if (nf) {
                                u32 tres[2] = {0};
                                s2_cmd(fd, CMD_TUNE_5G, nf, 0, 0, 0, &rsp, tres, sizeof(tres), 3000);
                                if (cur_ant == 0u) diversity_probe(fd, nf, 1, &div);
                            }
                            render_canvas(cur_mode ? 1u : 2u, cur_freq, BAND_NAMES[cur_band], cur_ch,
                                          cur_dbm, cur_ant, div.active_ant, hsync, ++frames, 0, 0);
                        } else if (starts_with(line, "set-demod ")) {
                            if (starts_with(line + 10, "radio")) { g_radio_demod = 1; g_radio_fb = 0; g_radio_fb_why = ""; }
                            else if (starts_with(line + 10, "arm")) { g_radio_demod = 0; g_radio_fb = 0; g_radio_fb_why = ""; }
                        } else if (starts_with(line, "set-window ")) {
                            u32 w = (u32)parse_dec(line + 11);   /* fix10: radio window, 64 KB units, 30 = 16 ms (default) */
                            if (w >= 4u && w <= 30u) g_win_units = w;
                        } else if (starts_with(line, "set-workers ")) {
                            u32 w = (u32)parse_dec(line + 12);   /* fix11/12: 1 = fix10 flow, 2 = two demod threads (default), 3 = three */
                            set_workers(w);
                        } else if (starts_with(line, "set-gate ")) {
                            g_gate = (u32)parse_dec(line + 9) ? 1u : 0u;   /* fix12: 1 = WAIT_ACTIVE in radio requests (default), 0 = off */
                        } else if (starts_with(line, "gate-scan ")) {
                            g_gscan_ms = (u32)parse_dec(line + 10);   /* fix13: run a gate-scan of N ms at the next analog pass */
                        } else if (starts_with(line, "set-phase-margin ")) {
                            g_ph.margin = (u32)parse_dec(line + 17);  /* us after the planned edge at which the capture should start */
                        } else if (starts_with(line, "set-phase-sync ")) {
                            u32 v = (u32)parse_dec(line + 15); if (v >= 1u) g_ph.sync_n = v;   /* gated re-sync every v windows */
                        } else if (starts_with(line, "set-phase-period ")) {
                            u32 v = (u32)parse_dec(line + 17); if (v >= 60000u && v <= 160000u) g_ph.P = v;   /* us */
                        } else if (starts_with(line, "set-phase ")) {
                            g_ph.on = (u32)parse_dec(line + 10) ? 1u : 0u; if (!g_ph.on) ph_reset(&g_ph);   /* fix13: 1 = phase-timed requests (default 0) */
                        } else if (peek_queue(line)) {
                            /* fix14: r32/w32 queued; run between windows below */
                        } else if (starts_with(line, "mem-survey")) {
                            g_memsurvey = 1;   /* fix13: read-only SHARERAM survey at the next analog pass */
                        } else if (starts_with(line, "set-presend ")) {
                            g_presend = (u32)parse_dec(line + 12) ? 1u : 0u;
                        } else if (starts_with(line, "set-sleep ")) {
                            u32 w = (u32)parse_dec(line + 10); if (w <= 50u) g_sleep_radio = w;
                        } else if (starts_with(line, "set-skip ")) {
                            g_skip_pairs = (u32)parse_dec(line + 9) * 1536u; /* argument in 0.1 ms */
                        } else if (starts_with(line, "set-antenna ")) {
                            cur_ant = (u32)parse_dec(line + 12);
                            if (cur_ant == 0u) {
                                u32 nf = mhz_to_nf(cur_freq);
                                if (cur_mode == 1 && nf) diversity_probe(fd, nf, 1, &div);
                            }
                        } else if (starts_with(line, "capture")) {
                            if (s2_cmd(fd, CMD_IQ_CAPTURE, 0x00103100u, 0x000f0000u, 0x0cu, 0xffffu,
                                       &rsp, g_iq_buf, sizeof(g_iq_buf), 5000) == 0) {
                                char cpath[96], *cp = cpath;
                                cp = buf_str(cp, ODJI_DIR "/capture_");
                                cp = buf_u64(cp, cur_freq);
                                cp = buf_str(cp, "MHz.iq");
                                write_file_atomic(ODJI_DIR "/capture.tmp", cpath, g_iq_buf, rsp.len);
                            }
                        }
                        if (!saved) break;
                        line = nl + 1;
                        while (*line == '\n' || *line == '\r') line++;
                    }
                    cmd_pos = (size_t)cn;
                }
            }
        }

        /* 3. ANALOG live receive loop (fix8: demod+render of window k-1 runs in a worker thread
         * while this thread does the unchanged sync USB dump of window k). */
        if (cur_mode != 1 && g_pend) g_pend = 0;
        if (cur_mode != 1) g_rx_have = 0;
        if (cur_mode == 1) {
            /* poll block above ran with the worker idle (joined at end of last pass) */
            if (g_pend && (g_pj.freq != cur_freq || g_pj.ant != cur_ant)) g_pend = 0;
            int dispatched = 0;
            if (g_pend) { g_pend = 0; pipe_dispatch(); dispatched = 1; }
            u32 amask;
            if (cur_ant == 1u)      amask = 0x04u;
            else if (cur_ant == 2u) amask = 0x08u;
            else                    amask = div.active_ant ? 0x08u : 0x04u;

            u64 since_cvbs = ever_had_cvbs ? (t_now - last_cvbs_us) : (HOLDOVER_TOTAL_US + 1ULL);
            int in_holdover = ever_had_cvbs && (since_cvbs <= HOLDOVER_TOTAL_US);
            u32 sf_arg = in_holdover ? (IQ_FLAG_WAIT_ACTIVE | 0xffffu) : 0xffffu;
            u8 *cbuf = g_bufs[g_wr];

            if (g_ph.freq != cur_freq) { g_ph.freq = cur_freq; ph_reset(&g_ph); }   /* fix13: phase learned per channel */
            u64 tc0 = now_us();
            /* fix9: radio demod only once locked/holding (first lock always via the raw path) */
            int use_radio = g_radio_demod && in_holdover;
            struct rxreq want;
            if (use_radio) { want.cmd = CMD_FM_DEMOD; want.a0 = g_win_units << 16; want.a1 = amask; want.a2 = g_skip_pairs; want.a3 = (g_gate && g_ph.on) ? (ph_next_gated(&g_ph) ? sf_arg : 0xffffu) : (g_gate ? sf_arg : 0xffffu); }   /* fix12: set-gate 0 drops WAIT_ACTIVE (radio only) */
            else           { want.cmd = CMD_IQ_CAPTURE; want.a0 = 0x00103100u; want.a1 = ANALOG_IQ_BYTES; want.a2 = amask; want.a3 = sf_arg; }
            int ok, pre_used = 0, fresh_rx = 0;
            u32 maxlen = ANALOG_IQ_BYTES;
            /* fix10: is the reply of a pre-sent identical request waiting (or already read)? */
            if ((g_rx_pend || g_rx_have) &&
                (g_rx_buf != cbuf || g_rx_q.cmd != want.cmd || g_rx_q.a0 != want.a0 || g_rx_q.a1 != want.a1 ||
                 g_rx_q.a2 != want.a2 || g_rx_q.a3 != want.a3 || g_rx_freq != cur_freq || g_rx_ant != cur_ant)) {
                /* stale/mismatching pre-sent window: read it out and throw it away */
                if (g_rx_pend) { g_rx_pend = 0; if (s2_recv(fd, g_rx_q.cmd, &rsp, g_rx_buf, ANALOG_IQ_BYTES, 3000) != 0) { close_sparrow2_bulk10(fd); sleep_ms(250); fd = open_sparrow2_bulk10(); } }
                g_rx_have = 0; g_pre_miss++;
            }
            if (g_rx_have) {
                rsp = g_rx_rsp; ok = g_rx_have_ok; g_rx_have = 0; pre_used = 1; g_pre_hit++;
            } else if (g_rx_pend) {
                g_rx_pend = 0;
                ok = (s2_recv(fd, want.cmd, &rsp, cbuf, maxlen, 3000) == 0); pre_used = 1; g_pre_hit++; fresh_rx = 1;
            } else {
                if (use_radio && g_gate && g_ph.on && !(want.a3 & IQ_FLAG_WAIT_ACTIVE)) ph_wait_before_send(&g_ph);   /* fix13 */
                ok = (s2_cmd(fd, want.cmd, want.a0, want.a1, want.a2, want.a3, &rsp, cbuf, maxlen, 3000) == 0);
                fresh_rx = 1;
            }
            if (use_radio && !ok) {
                g_radio_fb_why = "cmd-error-or-timeout";
                g_radio_demod = 0; g_radio_fb = 1;
                err_str("fix9: CMD_FM_DEMOD failed, falling back to raw I/Q (set-demod radio to retry)\n");
            }
            u64 tc1 = now_us();
            if (ok && fresh_rx && use_radio && g_gate && g_ph.on) {   /* fix13: learn phase from this reply BEFORE the next request is decided */
                u32 cap_us = (u32)(((u64)g_win_units * 8192u * 1000u) / 15360u);
                s64 pe = ph_after_reply(&g_ph, (want.a3 & IQ_FLAG_WAIT_ACTIVE) != 0u, rsp.len, g_t_hdr - g_t_rh, g_t_hdr, cap_us);
                g_ph_last_err = pe;
            }
            /* fix10: put the NEXT request on the wire now (sync OUT of 24 bytes); the device starts the next
             * window while this thread joins the worker / sleeps / polls. Reply is read next pass. */
            if (ok && g_presend && cur_mode == 1) {
                u32 nrad = g_radio_demod && (ever_had_cvbs && (now_us() - last_cvbs_us) <= HOLDOVER_TOTAL_US);
                u32 nam = (cur_ant == 1u) ? 0x04u : (cur_ant == 2u) ? 0x08u : (div.active_ant ? 0x08u : 0x04u);
                u32 nsf = nrad ? ((g_gate ? IQ_FLAG_WAIT_ACTIVE : 0u) | 0xffffu) : sf_arg;
                if (nrad && g_gate && g_ph.on && !ph_next_gated(&g_ph)) { nsf = 0xffffu; ph_wait_before_send(&g_ph); }   /* fix13: ungated, timed from the phase estimate */
                if (nrad) { g_rx_q.cmd = CMD_FM_DEMOD; g_rx_q.a0 = g_win_units << 16; g_rx_q.a1 = nam; g_rx_q.a2 = g_skip_pairs; g_rx_q.a3 = nsf; }
                else      { g_rx_q.cmd = CMD_IQ_CAPTURE; g_rx_q.a0 = 0x00103100u; g_rx_q.a1 = ANALOG_IQ_BYTES; g_rx_q.a2 = nam; g_rx_q.a3 = nsf; }
                g_rx_buf = g_bufs[(g_wr + 1u) % NBUF]; g_rx_freq = cur_freq; g_rx_ant = cur_ant;
                if (s2_send(fd, g_rx_q.cmd, g_rx_q.a0, g_rx_q.a1, g_rx_q.a2, g_rx_q.a3) == 0) g_rx_pend = 1;
            }
            u64 tc1b = now_us();
            while (g_inn > (dispatched ? (int)g_nw - 1 : 0)) collect_oldest();   /* fix11: oldest result (nw=1: window k-1 as fix10) */
            struct wres res; carry_take(&res);
            u64 tc2 = now_us();
            if (g_radio_bad) {
                g_radio_bad = 0; g_radio_demod = 0; g_radio_fb = 1; g_radio_fb_why = "bad-reply";
                err_str("fix9: CMD_FM_DEMOD reply malformed, falling back to raw I/Q\n");
            }
            u64 tsl = 0, tpr = 0;
            u64 *acc = g_acc; static u64 last_t0; static u32 n;
            acc[0] += g_t_req1 - g_t_req0;                         /* request send (bulk OUT) */
            acc[1] += g_t_hdr - g_t_rx0;                           /* blocked reading the header */
            acc[2] += g_t_end - g_t_hdr;                           /* payload reads */
            acc[3] += tc1 - tc0;                                   /* whole capture step */
            acc[4] += tc2 - tc1b;                                  /* join wait */
            acc[7] += rsp.len;
            acc[8] += pre_used;
            acc[9] += tc1b - tc1;                                  /* pre-send cost */
            if (last_t0) acc[10] += tc0 - last_t0;
            acc[14] += g_t_rh;
            last_t0 = tc0;
            u64 tc3 = now_us();
            if (res.valid) {
                res.valid = 0;
                cur_dbm = res.dbm;
                t_now = res.t_now;
                u64 tp0 = now_us();
                if (res.probe) { quiesce_all(); drain_keep(fd); }   /* fix11: probe retunes antennas + changes div state */
                if (res.probe == 1) diversity_probe(fd, mhz_to_nf(cur_freq), 0, &div);
                else if (res.probe == 2) diversity_probe(fd, mhz_to_nf(cur_freq), 1, &div);
                tpr = now_us() - tp0;
                u64 ts0 = now_us();
                if (res.sleep) sleep_ms(res.sleep);
                tsl = now_us() - ts0;
                if ((t_now - last_st_us) >= 250000ULL) {
                    last_st_us = t_now;
                    int link_up = res.cvbs_ok || (ever_had_cvbs && (t_now - last_cvbs_us) <= HOLDOVER_TOTAL_US);
                    write_analog_status(link_up, cur_dbm, frames,
                                        (u32)((t_now - t_start) / 1000000ULL));
                }
            }
            if (g_peek_n || g_peek_dropped) { quiesce_all(); drain_keep(fd); run_peek_queue(fd); }   /* fix14: r32/w32, same quiesce as gate-scan */
            if ((g_gscan_ms || g_memsurvey) && mhz_to_nf(cur_freq)) {   /* fix13: diagnostics; same quiesce as a diversity probe */
                quiesce_all(); drain_keep(fd);
                if (g_gscan_ms) { u32 ms = g_gscan_ms; g_gscan_ms = 0; run_gate_scan(fd, mhz_to_nf(cur_freq), ms); }
                if (g_memsurvey) { g_memsurvey = 0; run_mem_survey(fd); }
            }
            acc[11] += tsl; acc[12] += tpr; acc[13] += now_us() - tc3;   /* sleep, probe, whole post-join block */
            if (++n == 20) {
                char tb[1024], *tp = tb;
                tp = buf_str(tp, "fix12 windows=20 us_avg:");
                tp = buf_str(tp, " period="); tp = buf_u64(tp, acc[10] / 19);
                tp = buf_str(tp, " cap_step="); tp = buf_u64(tp, acc[3] / 20);
                tp = buf_str(tp, " req_send="); tp = buf_u64(tp, acc[0] / 20);
                tp = buf_str(tp, " hdr_wait="); tp = buf_u64(tp, acc[1] / 20);
                tp = buf_str(tp, " t_req_hdr="); tp = buf_u64(tp, acc[14] / 20);
                tp = buf_str(tp, " gate="); tp = buf_u64(tp, g_gate);
                if (g_ph.on) {   /* fix13: only when set-phase is on, so the default line is unchanged */
                    tp = buf_str(tp, " phase=1 ph_sync="); tp = buf_u64(tp, g_ph.n_sync);
                    tp = buf_str(tp, " ph_ungated="); tp = buf_u64(tp, g_ph.n_ungated);
                    tp = buf_str(tp, " ph_partial="); tp = buf_u64(tp, g_ph.n_part);
                    tp = buf_str(tp, " ph_err_us_avg="); tp = buf_s64(tp, g_ph.n_err ? g_ph.err_sum / (s64)g_ph.n_err : 0);
                    tp = buf_str(tp, " ph_err_last_us="); tp = buf_s64(tp, g_ph_last_err);
                    tp = buf_str(tp, " ph_wait_us_avg="); tp = buf_u64(tp, g_ph.n_wait ? g_ph.wait_sum / g_ph.n_wait : 0);
                    tp = buf_str(tp, " ph_L_us="); tp = buf_u64(tp, g_ph.L);
                    tp = buf_str(tp, " ph_P_us="); tp = buf_u64(tp, g_ph.P);
                    tp = buf_str(tp, " ph_margin_us="); tp = buf_u64(tp, g_ph.margin);
                    g_ph.n_sync = g_ph.n_ungated = g_ph.n_part = g_ph.n_wait = g_ph.n_err = 0; g_ph.err_sum = 0; g_ph.wait_sum = 0;
                }
                tp = buf_str(tp, " payload="); tp = buf_u64(tp, acc[2] / 20);
                tp = buf_str(tp, " presend="); tp = buf_u64(tp, acc[9] / 20);
                tp = buf_str(tp, " join_wait="); tp = buf_u64(tp, acc[4] / 20);
                tp = buf_str(tp, " post_join="); tp = buf_u64(tp, acc[13] / 20);
                tp = buf_str(tp, " sleep="); tp = buf_u64(tp, acc[11] / 20);
                tp = buf_str(tp, " probe="); tp = buf_u64(tp, acc[12] / 20);
                tp = buf_str(tp, " job="); tp = buf_u64(tp, acc[5] / 20);
                tp = buf_str(tp, " demod="); tp = buf_u64(tp, acc[6] / 20);
                tp = buf_str(tp, " reply_bytes="); tp = buf_u64(tp, acc[7] / 20);
                tp = buf_str(tp, " presend_used="); tp = buf_u64(tp, acc[8]);
                tp = buf_str(tp, "/20 hit_total="); tp = buf_u64(tp, g_pre_hit);
                tp = buf_str(tp, " miss_total="); tp = buf_u64(tp, g_pre_miss);
                tp = buf_str(tp, " win_units="); tp = buf_u64(tp, g_win_units);
                tp = buf_str(tp, " presend_on="); tp = buf_u64(tp, g_presend);
                tp = buf_str(tp, " sleep_radio_ms="); tp = buf_u64(tp, g_sleep_radio);
                tp = buf_str(tp, " workers="); tp = buf_u64(tp, g_nw);
                tp = buf_str(tp, " job_t0="); tp = buf_u64(tp, g_job_n[0] ? g_job_sum[0] / g_job_n[0] : 0);
                tp = buf_str(tp, " job_t1="); tp = buf_u64(tp, g_job_n[1] ? g_job_sum[1] / g_job_n[1] : 0);
                tp = buf_str(tp, " job_t2="); tp = buf_u64(tp, g_job_n[2] ? g_job_sum[2] / g_job_n[2] : 0);
                tp = buf_str(tp, " jobs_t0="); tp = buf_u64(tp, g_job_n[0]);
                tp = buf_str(tp, " jobs_t1="); tp = buf_u64(tp, g_job_n[1]);
                tp = buf_str(tp, " jobs_t2="); tp = buf_u64(tp, g_job_n[2]);
                tp = buf_str(tp, " join_blocked="); tp = buf_u64(tp, g_join_blk);
                tp = buf_str(tp, " slot_busy="); tp = buf_u64(tp, g_slot_busy);
                for (int ji = 0; ji < MAXW; ji++) { g_job_sum[ji] = 0; g_job_n[ji] = 0; }
                tp = buf_str(tp, "\n");
                write_file_atomic(ODJI_DIR "/timing.tmp", ODJI_DIR "/timing.txt", tb, (size_t)(tp - tb));
                n = 0; for (int q = 0; q < 16; q++) acc[q] = 0;
            }
            if (ok) {
                g_pj.buf = cbuf; g_pj.len = rsp.len; g_pj.status = rsp.status;
                g_pj.ant = cur_ant; g_pj.freq = cur_freq; g_pj.band = cur_band; g_pj.ch = cur_ch;
                g_pj.in_holdover = in_holdover; g_pj.radio = use_radio;
                g_pend = 1;
                g_wr = (g_wr + 1u) % NBUF;
            } else {
                close_sparrow2_bulk10(fd);
                sleep_ms(250);
                fd = open_sparrow2_bulk10();
            }
        } else {
            static u32 idle_ticks;
            if ((++idle_ticks % 20u) == 0u) {
                write_analog_status(0, -110, frames, (u32)((t_now - t_start) / 1000000ULL));
            }
            sleep_ms(50);
        }
    }
}

#ifndef HOSTTEST
__attribute__((naked)) void _start(void)
{
    __asm__ volatile(
        "ldr x0, [sp]\n"
        "add x1, sp, #8\n"
        "bl c_main\n"
        "mov x8, #94\n"
        "svc #0\n"
    );
}
#endif
