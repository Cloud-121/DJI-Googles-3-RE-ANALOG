/* fix11 host test (x86, pthreads): replays a synthetic/recorded FM-demod stream through the real
 * daemon demod+render path (same source, -DHOSTTEST) with set-workers 1 vs 2.
 * Build: see fix11_hosttest.sh.  Usage: fix11_hosttest [windows] [demod_extra_us] [capture_us] [dumpfile]
 * Models the capture thread loop of the daemon: dispatch(k-1) -> "USB capture" k (sleep) -> collect to nw-1. */
#include "s2_sdr_daemon_fix12.c"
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

int main(int argc, char **argv)
{
    int windows = argc > 1 ? atoi(argv[1]) : 240;
    g_host_spin_us = argc > 2 ? (u32)atoi(argv[2]) : 25000;
    u32 cap_us = argc > 3 ? (u32)atoi(argv[3]) : 20000;
    int real = 0;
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
    bad += g_poll_back;
    printf("RESULT: %s\n", bad ? "FAIL" : "PASS (order/seq)");
    __atomic_store_n(&g_wexit, 1u, __ATOMIC_RELAXED);
    return bad ? 1 : 0;
}
