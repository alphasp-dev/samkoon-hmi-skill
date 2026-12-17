/*
 * hk_datalog.h - log PLC values once a second (or at any period) and write them out as CSV.
 *
 *   static const HkLogCol COLS[] = { { "FLOW", { 'D', 100 }, 1, 0 }, { "PUMP", { 'Y', 0 } } };
 *   log_start(COLS, 2, 1000, 24);                 in setup(), after plc_watch(): 24 hours, 1 s
 *   usb_export("FLOW", log_csv, NULL);            from a button (hk_usb.h)
 *
 * Every address must also be in the app's plc_watch() list. A value the PLC did not answer is
 * an empty cell, never the old value or 0.
 *
 * The rows are in a ring in RAM: when it is full the oldest go. It is a file in /tmp, so the log
 * survives a crash, a hang and a new build of the program. 24 hours at 1 s take 3.3 MB of RAM and
 * make a CSV of about 6 MB with 8 values.
 *
 *   log_keep(60);                                 before log_start(): survive a power cut too
 *
 * writes the new rows to the flash every 60 s (at least 10), so at most the last minute is lost.
 * It needs as much room on /user_data as in RAM, and writes 3.5 MB a day at 1 s.
 *
 * hk_trend.h draws curves from the log.
 */
#ifndef HK_DATALOG_H
#define HK_DATALOG_H
#include "hk_plc.h"
#include "hk_store.h"

#define LOG_MAXCOL 16

typedef struct {
    const char *label;             /* the column's heading; UTF-8, no comma */
    Addr a;
    int dec;                       /* decimals: 1 writes 123 as 12.3 */
    int is_signed;
} HkLogCol;

typedef struct { uint32_t t; uint16_t ms, ok; uint16_t v[LOG_MAXCOL]; } HkLogRow;   /* ok: one bit a column */
typedef struct { uint32_t magic, layout, cap, pad; uint64_t total; HkLogRow row[]; } HkLogRing;

HK pthread_mutex_t log_mx = PTHREAD_MUTEX_INITIALIZER;
HK HkLogRing *log_ring;
HK const HkLogCol *log_col;
HK int log_ncol, log_period, log_keep_s, log_fd = -1, log_turn;
HK uint64_t log_kept;              /* rows that are on the flash */

/* How many rows there are and when the oldest was taken (the unit's clock). */
HK long long log_rows(time_t *first)
{
    if (!log_ring) return 0;
    pthread_mutex_lock(&log_mx);
    uint64_t n = log_ring->total, cap = log_ring->cap;
    uint64_t from = n > cap ? n - cap : 0;
    if (first) *first = n ? (time_t)log_ring->row[from % cap].t : 0;
    pthread_mutex_unlock(&log_mx);
    return (long long)(n - from);
}

HK void log_sample(void)
{
    HkLogRow r = { 0 };
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    r.t = (uint32_t)ts.tv_sec;
    r.ms = (uint16_t)(ts.tv_nsec / 1000000);
    for (int i = 0; i < log_ncol; i++) {
        int v = 0, ok = log_col[i].a.area == 'D' ? get_word(log_col[i].a.n, &v, 0) : get_bit(log_col[i].a, &v);
        if (ok) { r.v[i] = (uint16_t)v; r.ok |= (uint16_t)(1u << i); }
    }
    pthread_mutex_lock(&log_mx);
    log_ring->row[log_ring->total % log_ring->cap] = r;
    log_ring->total++;
    pthread_mutex_unlock(&log_mx);
}

HK void *log_thread(void *arg)
{
    struct timespec next;
    (void)arg;
    clock_gettime(CLOCK_MONOTONIC, &next);
    for (;;) {                                        /* on a fixed beat, whatever the screen is doing */
        next.tv_sec += log_period / 1000;
        next.tv_nsec += (log_period % 1000) * 1000000L;
        if (next.tv_nsec >= 1000000000L) { next.tv_sec++; next.tv_nsec -= 1000000000L; }
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL) == EINTR) { }
        log_sample();
    }
    return NULL;
}

/* ---- the copy on the flash: two headers in turn, then the rows at the same places as in RAM. The
 * rows go first and the header only when they are there, so a header never counts a row that is
 * not. The header that is being written when the power goes is not the one that was valid. */
typedef struct { uint32_t magic, layout, cap, crc; uint64_t total; } HkLogHead;
#define LOG_ROWS_AT 8192
HK void log_keep(int seconds) { log_keep_s = seconds < 10 ? 10 : seconds; }

HK int log_head_ok(const HkLogHead *h)
{
    HkLogHead t = *h;
    t.crc = 0;
    return h->magic == 0x31474F4C && store_crc(0, &t, sizeof t) == h->crc;
}

HK int log_flush(void)
{
    pthread_mutex_lock(&log_mx);
    uint64_t end = log_ring->total, cap = log_ring->cap, k = log_kept;
    pthread_mutex_unlock(&log_mx);
    if (end == k) return 0;
    if (end - k > cap) k = end - cap;
    while (k < end) {                                  /* a mapped file: no copy needed, and a row does not change */
        uint64_t slot = k % cap, n = end - k < cap - slot ? end - k : cap - slot;
        if (pwrite(log_fd, &log_ring->row[slot], (size_t)n * sizeof(HkLogRow), (off_t)(LOG_ROWS_AT + slot * sizeof(HkLogRow))) != (ssize_t)(n * sizeof(HkLogRow))) return -1;
        k += n;
    }
    if (fdatasync(log_fd) < 0) return -1;
    HkLogHead h = { log_ring->magic, log_ring->layout, log_ring->cap, 0, end };
    h.crc = store_crc(0, &h, sizeof h);
    if (pwrite(log_fd, &h, sizeof h, log_turn * 4096) != (ssize_t)sizeof h || fdatasync(log_fd) < 0) return -1;
    log_turn ^= 1;
    log_kept = end;
    return 0;
}

HK void *log_keeper(void *arg)
{
    int told = 0;
    (void)arg;
    for (;; sleep((unsigned)log_keep_s)) {             /* at once too: a program restarted again and again would never get there */
        int bad = log_flush() < 0;
        if (bad && !told) printf("datalog: cannot write to the flash: %s\n", strerror(errno));
        told = bad;
    }
    return NULL;
}

/* After a start of the unit the ring in RAM is empty: fill it from the flash. */
HK void log_restore(void)
{
    char path[128];
    HkLogHead h[2], *b = NULL;
    int dir = store_dir();
    log_fd = dir < 0 ? -1 : open(store_path("datalog", path, sizeof path), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (log_fd < 0) { printf("datalog: no copy on the flash: %s\n", strerror(errno)); return; }
    fsync(dir);
    close(dir);
    for (int i = 0; i < 2; i++)
        if (pread(log_fd, &h[i], sizeof h[i], i * 4096) == (ssize_t)sizeof h[i] && log_head_ok(&h[i]) && h[i].layout == log_ring->layout &&
            h[i].cap == log_ring->cap && (!b || h[i].total > b->total)) b = &h[i];
    if (!b) { if (ftruncate(log_fd, 0) < 0) perror(path); log_kept = 0; return; }
    log_turn = b == &h[0];                             /* the newest header is not the next one to be written */
    if (log_ring->total >= b->total) { log_kept = b->total; return; }       /* only the program was restarted */
    size_t n = (size_t)(b->total < b->cap ? b->total : b->cap) * sizeof(HkLogRow), got = 0;
    for (ssize_t r; got < n && (r = pread(log_fd, (char *)log_ring->row + got, n - got, (off_t)(LOG_ROWS_AT + got))) > 0; ) got += (size_t)r;
    if (got != n) { printf("datalog: the copy on the flash is short, not used\n"); memset(log_ring->row, 0, n); log_kept = 0; return; }
    /* Rows that were written over the oldest ones just before the power went, with no header yet:
     * they are newer than the newest row that counts. Empty them. */
    uint32_t last = log_ring->row[(b->total - 1) % b->cap].t;
    if (b->total > b->cap)
        for (uint64_t k = b->total - b->cap; k < b->total - b->cap / 2 && log_ring->row[k % b->cap].t > last; k++) memset(&log_ring->row[k % b->cap], 0, sizeof(HkLogRow));
    log_ring->total = log_kept = b->total;
}

HK int log_start(const HkLogCol *cols, int n, int period_ms, int hours)
{
    char path[96];
    pthread_t t;
    if (n < 1 || n > LOG_MAXCOL || period_ms < 100 || hours < 1) { fprintf(stderr, "datalog: 1 to %d columns, 100 ms or more\n", LOG_MAXCOL); return -1; }
    uint32_t cap = (uint32_t)(hours * 3600LL * 1000 / period_ms), h = 2166136261u;
    for (int i = 0; i < n; i++) {                     /* other columns = another log, not a mix of both */
        uint32_t k[3] = { (uint32_t)cols[i].a.area, (uint32_t)cols[i].a.n, (uint32_t)period_ms };
        for (int j = 0; j < 3; j++) h = (h ^ k[j]) * 16777619u;
    }
    size_t size = sizeof(HkLogRing) + (size_t)cap * sizeof(HkLogRow);
    snprintf(path, sizeof path, "/tmp/%s.datalog", hk_name);
    int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0 || ftruncate(fd, (off_t)size) < 0) { perror(path); return -1; }
    HkLogRing *r = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (r == MAP_FAILED) { perror("datalog"); return -1; }
    if (r->magic != 0x31474F4C || r->layout != h || r->cap != cap) {
        r->magic = 0x31474F4C; r->layout = h; r->cap = cap; r->total = 0;
    }
    log_ring = r; log_col = cols; log_ncol = n; log_period = period_ms;
    if (log_keep_s) log_restore();
    printf("datalog: %d values every %d ms, room for %u rows, %lld kept from before\n", n, period_ms, cap, log_rows(NULL));
    if (pthread_create(&t, NULL, log_thread, NULL) != 0) { fprintf(stderr, "datalog: no thread\n"); return -1; }
    pthread_detach(t);
    if (log_fd >= 0 && pthread_create(&t, NULL, log_keeper, NULL) == 0) pthread_detach(t);
    return 0;
}

/* An HkUsbWriter: every row, oldest first. UTF-8 with a byte-order mark and CRLF line ends, so
 * that Excel opens it with Thai headings intact. */
HK int log_csv(FILE *f, void *arg)
{
    (void)arg;
    if (!log_ring) return -1;
    fputs("\xEF\xBB\xBFTIME", f);
    for (int i = 0; i < log_ncol; i++) fprintf(f, ",%s", log_col[i].label);
    fputs("\r\n", f);
    pthread_mutex_lock(&log_mx);
    uint64_t end = log_ring->total, cap = log_ring->cap, k = end > cap ? end - cap : 0;
    pthread_mutex_unlock(&log_mx);
    for (; k < end; k++) {
        HkLogRow r;
        pthread_mutex_lock(&log_mx);
        int gone = log_ring->total > cap && k < log_ring->total - cap;     /* overwritten meanwhile */
        r = log_ring->row[k % cap];
        pthread_mutex_unlock(&log_mx);
        if (gone || !r.t) continue;
        struct tm tm;
        time_t t = (time_t)r.t;
        char s[32];
        gmtime_r(&t, &tm);
        strftime(s, sizeof s, "%Y-%m-%d %H:%M:%S", &tm);
        fputs(s, f);
        for (int i = 0; i < log_ncol; i++) {
            int v = log_col[i].is_signed ? (int16_t)r.v[i] : r.v[i], d = log_col[i].dec, p = 1;
            if (!(r.ok >> i & 1)) { fputc(',', f); continue; }
            for (int q = 0; q < d; q++) p *= 10;
            if (d) fprintf(f, ",%s%d.%0*d", v < 0 ? "-" : "", abs(v) / p, d, abs(v) % p);
            else fprintf(f, ",%d", v);
        }
        if (fputs("\r\n", f) < 0) return -1;
    }
    return ferror(f) ? -1 : 0;
}

#endif
