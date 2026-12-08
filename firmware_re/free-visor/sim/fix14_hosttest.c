/* fix14 host test (x86, pthreads): replays a synthetic/recorded FM-demod stream through the real
 * daemon demod+render path (same source, -DHOSTTEST) with set-workers 1 vs 2.
 * Build: see fix11_hosttest.sh.  Usage: fix11_hosttest [windows] [demod_extra_us] [capture_us] [dumpfile]
 * Models the capture thread loop of the daemon: dispatch(k-1) -> "USB capture" k (sleep) -> collect to nw-1. */
#include "s2_sdr_daemon_fix14.c"
/* libc headers clash with the daemon's freestanding type/struct definitions: declare by hand */
extern int printf(const char *, ...);
extern int atoi(const char *);
extern double sin(double), atan2(double, double);
extern int open(const char *, int, ...);
extern long read(int, void *, unsigned long);
extern int close(int);
extern int mkdir(const char *, unsigned);
extern int usleep(unsigned);
extern void *memset(void *, int, unsigned long);
extern void *memcpy(void *, const void *, unsigned long);
extern int pthread_create(unsigned long *, const void *, void *(*)(void *), void *);
extern int pthread_join(unsigned long, void **);

#define WIN_N 115200
static u8 g_frame[2][16 + WIN_N];
static volatile int g_stop;
static volatile u32 g_poll_bad, g_poll_max, g_poll_n, g_poll_back;

static void make_synth(u8 *f, int variant)
{
    u32 *info = (u32 *)f; info[0] = 2000; info[1] = 2000; info[2] = 0; info[3] = WIN_N;
    int8_t *b = (int8_t *)(f + 16);
    const int line = 983;                       /* 64 us at 15.36 MS/s */
    for (int i = 0; i < WIN_N; i++) {
        int x = (i + variant * 311) % line;
        int v;
        if (x < 72) v = -90;                    /* hsync tip (4.7 us) */
        else if (x < 140) v = 0;                /* back porch */
        else v = 20 + (int)(50.0 * sin((i + variant * 17) * 0.0007)) + ((i * 7 + variant) % 9);
        b[i] = (int8_t)v;
    }
}

static int load_dump(const char *path, u8 *f)
{   /* real recording: s16 I,Q pairs (8 B/pair; first two s16 used) -> int8 atan2*64/pi*... */
    int fd = open(path, O_RDONLY); if (fd < 0) return -1;
    static u8 raw[921664]; long n = read(fd, raw, sizeof raw); close(fd);
    if (n < 8 * (WIN_N + 1)) return -1;
    u32 *info = (u32 *)f; info[0] = 2000; info[1] = 2000; info[2] = 0; info[3] = WIN_N;
    int8_t *b = (int8_t *)(f + 16); const short *p = (const short *)raw;
    double pi = 0, pq = 0;
    for (int i = 0; i < WIN_N; i++) {
        double I = p[i * 4], Q = p[i * 4 + 1];
        double re = I * pi + Q * pq, im = Q * pi - I * pq;
        b[i] = (int8_t)(atan2(im, re) * 64.0 / 3.14159265);
        pi = I; pq = Q;
    }
    return 0;
}

static void *poller(void *a)
{
    (void)a; u32 last = 0;
    while (!g_stop) {
        int fd = open(PATH_CANVAS_BIN, O_RDONLY);
        if (fd >= 0) {
            u8 h[16]; if (read(fd, h, 16) == 16) {
                u32 seq; seq = *(u32 *)(h + 12);
                g_poll_n++;
                if (seq < last) g_poll_back++;
                if (seq > last) last = seq;
                if (seq > g_poll_max) g_poll_max = seq;
            }
            close(fd);
        }
        usleep(300);
    }
    return 0;
}

struct runres { double wall_per_win_ms, job_ms, dem_ms; int overlap2, overlap_pairs, order_bad, seq_bad, frames_bad, windows; u32 first_seq; };

static void reset_state(void)
{
    g_inn = 0; g_pub = g_tk_next; g_raw_infl = 0; g_seed = ~1u; g_carry.valid = 0; g_wr = 0; g_pend = 0;
    g_acc[5] = g_acc[6] = 0; for (int di = 0; di < MAXW; di++) g_dinit[di] = 0;
}

static struct runres run(u32 nw, int windows, u32 cap_us, int real)
{
    struct runres rr; memset(&rr, 0, sizeof rr);
    set_workers(nw); reset_state();
    u32 tk0 = g_tk_next; u32 fr0 = frames;
    u64 t0 = now_us();
    for (int k = 0; k < windows; k++) {
        int dispatched = 0;
        if (g_pend) { g_pend = 0; pipe_dispatch(); dispatched = 1; }
        u8 *cb = g_bufs[g_wr];
        { u64 e = now_us() + cap_us; while (now_us() < e) usleep(200); }   /* sync USB read of window k */
        memcpy(cb, g_frame[real ? (k & 1) : (k & 1)], sizeof g_frame[0]);
        g_pj.buf = cb; g_pj.len = sizeof g_frame[0]; g_pj.status = 0; g_pj.ant = 1; g_pj.freq = 5806; g_pj.band = 4; g_pj.ch = 5;
        g_pj.in_holdover = 1; g_pj.radio = 1;
        g_pend = 1; g_wr = (g_wr + 1u) % NBUF;
        while (g_inn > (dispatched ? (int)g_nw - 1 : 0)) collect_oldest();
        struct wres res; carry_take(&res);
    }
    if (g_pend) { g_pend = 0; pipe_dispatch(); }
    quiesce_all();
    u64 t1 = now_us();
    rr.windows = windows;
    rr.wall_per_win_ms = (double)(t1 - t0) / windows / 1000.0;
    rr.job_ms = (double)g_acc[5] / windows / 1000.0; rr.dem_ms = (double)g_acc[6] / windows / 1000.0;
    /* checks from the per-ticket log */
    u32 lastseq = 0; u64 last_pub = 0;
    for (int k = 0; k < windows; k++) {
        struct host_log *l = &g_host_log[(tk0 + k - 1u) % HOST_LOG_N];
        if (l->tk != tk0 + k) { rr.order_bad++; continue; }
        if (l->t_pub < last_pub) rr.order_bad++;       /* publish times must follow ticket order */
        last_pub = l->t_pub;
        if (k == 0) rr.first_seq = l->seq;
        if (l->seq <= lastseq && k) rr.seq_bad++;
        if (k && l->seq != lastseq + 1u) rr.frames_bad++;
        lastseq = l->seq;
        if (k) {   /* overlap of job k with job k-1: start of k before end(demod) of k-1 */
            struct host_log *p = &g_host_log[(tk0 + k - 2u) % HOST_LOG_N];
            if (l->t0 < p->t_pub) rr.overlap_pairs++;
        }
        if (k > 1) {   /* job k starts before job k-2 published: needs 3 threads */
            struct host_log *p2 = &g_host_log[(tk0 + k - 3u) % HOST_LOG_N];
            if (l->t0 < p2->t_pub) rr.overlap2++;
        }
    }
    (void)fr0;
    return rr;
}


/* ---- fix14 unit tests: gate-scan analysis and phase tracker against a modelled gated radio ---- */
static u32 lcg_s = 12345; static u32 lcg(void) { lcg_s = lcg_s * 1664525u + 1013904223u; return lcg_s >> 8; }
static int test_gs(void)
{
    static u64 t[GS_MAX]; static u32 r[GS_MAX]; u32 n = 0; u64 T0 = 5000000, P = 107300, A = 51200;
    for (u64 tt = 0; tt < 1000000 && n < GS_MAX; tt += 1200 + lcg() % 200, n++) {
        t[n] = T0 + tt; u64 ph = (tt + 33000) % P;
        r[n] = ph < A ? 4000 + lcg() % 500 : 30 + lcg() % 40;
    }
    static struct gs_res g; gs_analyze(t, r, n, &g);
    printf("gs_analyze: n=%u ok=%u thr=%u rises=%u falls=%u period=%llu (true %llu) active=%llu (true %llu) off=%llu min/max period %llu/%llu\n",
           n, g.ok, g.thr, g.nrise, g.nfall, (unsigned long long)g.period_us, (unsigned long long)P, (unsigned long long)g.active_us, (unsigned long long)A,
           (unsigned long long)g.off_us, (unsigned long long)g.per_min, (unsigned long long)g.per_max);
    int bad = !g.ok || g.period_us < P - 1500 || g.period_us > P + 1500 || g.active_us < A - 2500 || g.active_us > A + 2500;
    for (u32 i = 0; i < n; i++) r[i] = 4000;   /* continuous RX: must report no cycle */
    gs_analyze(t, r, n, &g); if (g.ok) { printf("gs_analyze: FALSE cycle on continuous signal\n"); bad = 1; }
    return bad;
}
/* radio model: true cycle Pt, active At, edge at e0 + k*Pt. hook gate finds the open gate 0..10 ms late. */
static int test_phase(u64 Pt, u32 sync_n, u32 use_scan)
{
    struct phase_st p = g_ph; p.on = 1; p.sync_n = sync_n; p.P = 110000; p.valid = 0; p.L = 3000; p.since = 0; p.force = 0; p.best_len = 0;
    u64 At = 51000, e0 = 1000000, now = 2000000, cap = 16000; u32 full = 0, part = 0, ng = 0, nsy = 0; u64 first = now, waited = 0;
    if (use_scan) { p.P = (u32)Pt; p.E = e0 + 7 * Pt; p.valid = 1; }
    int k_ok = 1;
    for (int w = 0; w < 400; w++) {
        int gated = ph_next_gated(&p); u64 tsend = now, cstart;
        if (!gated) { u64 at = ph_send_at(&p, now); if (at > now) { waited += at - now; now = at; } tsend = now; cstart = tsend + 3500; }
        else {   /* hook: wait for open gate (late 0..10 ms) */
            u64 c = tsend + 2000, ph = (c - e0) % Pt; u64 ec = c - ph;                 /* last edge */
            cstart = ph < At - cap ? c : ec + Pt + (lcg() % 10000); if (ph < At - cap) cstart = c + (lcg() % 3000); }
        u64 ph = (cstart - e0) % Pt; u32 rl = (ph + cap + 1000 <= At) ? 100000 : 50000;   /* edge-cut window = shorter reply */
        u64 thdr = cstart + cap + 1000 + 500;
        ph_after_reply(&p, gated, rl, tsend, thdr, (u32)cap);
        if (rl == 100000) full++; else part++;
        if (gated) nsy++; else ng++;
        now = thdr + 45000;   /* payload / demod / join */
    }
    printf("phase model Pt=%llu sync_n=%u scan=%u: full=%u partial=%u gated=%u ungated=%u wall/window=%.1f ms  est P=%u L=%u waited/window=%.1f ms\n",
           (unsigned long long)Pt, sync_n, use_scan, full, part, nsy, ng, (double)(now - first) / 400000.0, p.P, p.L, (double)waited / 400000.0);
    (void)k_ok; return full < 360;
}


/* fix14: parser + refusal rules of r32/w32 (pure logic, no USB) */
static int pk_expect(const char *line, int kind, u32 addr, u32 val, u32 count, const char *why_sub)
{
    struct peek_cmd c; int h = peek_parse(line, &c);
    int ok = (kind == PK_NONE) ? (h == 0) : (h == 1 && c.kind == (u32)kind && (kind == PK_REFUSE || (c.addr == addr && c.val == val && c.count == count)));
    if (ok && why_sub) { const char *w = c.why ? c.why : ""; int f = 0; for (const char *s = w; *s && !f; s++) { const char *a = s, *b = why_sub; while (*b && *a == *b) { a++; b++; } if (!*b) f = 1; } ok = f; }
    if (!ok) printf("peek test FAIL: '%s' kind=%u why=%s\n", line, h ? c.kind : 99u, c.why ? c.why : "-");
    return !ok;
}
static int test_peek(void)
{
    int bad = 0;
    bad += pk_expect("r32 71286ab0", PK_R32, 0x71286ab0u, 0, 1, 0);
    bad += pk_expect("r32 0x71286ab0 8", PK_R32, 0x71286ab0u, 0, 8, 0);
    bad += pk_expect("r32 0x71286ab0 64", PK_R32, 0x71286ab0u, 0, 64, 0);
    bad += pk_expect("r32 0x71286ab0 65", PK_REFUSE, 0, 0, 0, "COUNT");
    bad += pk_expect("r32 0x71286ab0 0", PK_REFUSE, 0, 0, 0, "COUNT");
    bad += pk_expect("r32 0x71286ab2", PK_REFUSE, 0, 0, 0, "aligned");
    bad += pk_expect("r32 zzz", PK_REFUSE, 0, 0, 0, "ADDR");
    bad += pk_expect("r32 fffffff0 8", PK_REFUSE, 0, 0, 0, "wraps");
    bad += pk_expect("r32 0x50000000", PK_R32, 0x50000000u, 0, 1, 0);          /* reads outside DTCM are fine (hook allow-list decides) */
    bad += pk_expect("w32 0x71286ab0 0x12345678", PK_W32, 0x71286ab0u, 0x12345678u, 0, 0);
    bad += pk_expect("w32 71200000 0", PK_W32, 0x71200000u, 0, 0, 0);          /* first DTCM word */
    bad += pk_expect("w32 712ffffc 1", PK_W32, 0x712ffffcu, 1, 0, 0);          /* last DTCM word */
    bad += pk_expect("w32 71300000 1", PK_REFUSE, 0, 0, 0, "outside");
    bad += pk_expect("w32 711fffff0 1", PK_REFUSE, 0, 0, 0, "ADDR");           /* 9 digits */
    bad += pk_expect("w32 71030124 1", PK_REFUSE, 0, 0, 0, "outside");         /* ITCM */
    bad += pk_expect("w32 71286ab1 1", PK_REFUSE, 0, 0, 0, "aligned");
    bad += pk_expect("w32 52080000 1", PK_REFUSE, 0, 0, 0, "outside");         /* TXDFE */
    bad += pk_expect("w32 50013150 1", PK_REFUSE, 0, 0, 0, "outside");         /* CP/TX release */
    bad += pk_expect("w32 71286ab0", PK_REFUSE, 0, 0, 0, "VAL");
    bad += pk_expect("w32 71286ab0 xyz", PK_REFUSE, 0, 0, 0, "VAL");
    bad += pk_expect("set-mode analog", PK_NONE, 0, 0, 0, 0);
    bad += pk_expect("gate-scan 1000", PK_NONE, 0, 0, 0, 0);
    bad += pk_expect("r32", PK_NONE, 0, 0, 0, 0);                              /* no argument separator: not ours, falls through as before */
    /* the TX predicate itself, whatever the DTCM window says */
    bad += !s2_is_write_forbidden(0x52080000u) + !s2_is_write_forbidden(0x520affffu - 0x1ffffu + 0u) + !s2_is_write_forbidden(0x5001315cu);
    bad += s2_is_write_forbidden(0x520a0000u) + s2_is_write_forbidden(0x5001314cu) + s2_is_write_forbidden(0x50013160u) + s2_is_write_forbidden(0x71286ab0u);
    /* queue: fills to PEEK_Q, then counts drops; w/ no command the queue stays empty */
    g_peek_n = 0; g_peek_dropped = 0;
    for (int i = 0; i < PEEK_Q + 3; i++) peek_queue("r32 71286ab0");
    bad += (g_peek_n != PEEK_Q) + (g_peek_dropped != 3u) + (peek_queue("mem-survey") != 0);
    g_peek_n = 0; g_peek_dropped = 0;
    printf("fix14 peek parser tests: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}

int main(int argc, char **argv)
{
    int windows = argc > 1 ? atoi(argv[1]) : 240;
    g_host_spin_us = argc > 2 ? (u32)atoi(argv[2]) : 25000;
    u32 cap_us = argc > 3 ? (u32)atoi(argv[3]) : 20000;
    int real = 0; int ubad = test_peek(); ubad += test_gs(); ubad += test_phase(103000, 10, 0); ubad += test_phase(110000, 10, 1); ubad += test_phase(98000, 6, 0); printf("fix14 unit tests: %s\n", ubad ? "FAIL" : "PASS");
    mkdir(ODJI_DIR, 0777);
    sys_unlink(PATH_CANVAS_BIN);   /* stale file from an earlier run would look like seq going backwards */
    if (argc > 4 && load_dump(argv[4], g_frame[0]) == 0 && load_dump(argv[4], g_frame[1]) == 0) real = 1;
    if (!real) { make_synth(g_frame[0], 0); make_synth(g_frame[1], 1); }
    diversity_reset(&div);
    worker_start(0); worker_start(1);
    unsigned long pt; pthread_create(&pt, 0, poller, 0);
    printf("input=%s windows=%d demod_extra_us=%u capture_us=%u\n", real ? argv[4] : "synthetic", windows, g_host_spin_us, cap_us);
    enum { NR = 6 }; u32 nws[NR] = { 1, 2, 3, 2, 3, 1 };
    struct runres rs[NR];
    for (int i = 0; i < NR; i++) rs[i] = run(nws[i], windows, cap_us, real);
    for (int i = 0; i < NR; i++)
        printf("workers=%u  wall/window=%.2f ms  job=%.2f ms (demod %.2f)  overlap_k_k-1=%d/%d overlap_k_k-2=%d/%d  publish_order_bad=%d seq_not_increasing=%d seq_step_not_1=%d\n",
               nws[i], rs[i].wall_per_win_ms, rs[i].job_ms, rs[i].dem_ms, rs[i].overlap_pairs, windows - 1, rs[i].overlap2, windows - 2, rs[i].order_bad, rs[i].seq_bad, rs[i].frames_bad);
    g_stop = 1; pthread_join(pt, 0);
    printf("canvas poller: %u reads, max seq %u, backwards steps seen %u\n", g_poll_n, g_poll_max, g_poll_back);
    int bad = 0;
    for (int i = 0; i < NR; i++) bad += rs[i].order_bad + rs[i].seq_bad + rs[i].frames_bad;
    bad += g_poll_back + ubad;
    printf("RESULT: %s\n", bad ? "FAIL" : "PASS (order/seq)");
    __atomic_store_n(&g_wexit, 1u, __ATOMIC_RELAXED);
    return bad ? 1 : 0;
}
