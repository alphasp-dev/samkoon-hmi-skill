/*
 * hk_alarm.h - alarms on PLC bits and values, acknowledged by the operator, with a history on
 * the panel's flash that survives a power cut.
 *
 *   static const HkAlarm ALARMS[] = {
 *       { 1, "อุณหภูมิสูงเกิน", { 'D', 100 }, ALM_ABOVE, 800, 780, 1000, 1 },
 *       { 2, "มอเตอร์โอเวอร์โหลด", { 'M', 102 }, ALM_ON },
 *       { 3, "PLC ไม่ตอบ", { 0 }, ALM_NO_PLC },
 *   };
 *   alarm_start(ALARMS, 3, 1);                        in setup(); the 1 = beep until acknowledged
 *   alarm_count(&active, &waiting);                   in tick(); alarm_version() changes with every event
 *   HkAlmLine l[8]; n = alarm_list(l, 8);             what needs a person now, newest first
 *   n = alarm_history(l, 8, skip);                    everything that happened, newest first
 *   alarm_ack(no); alarm_ack_all();                   from a button
 *   alarm_silence(600);                               no beeps for 600 s, 0 = beep again; the alarms go on
 *
 * An alarm stays in alarm_list() while its condition is true, and after that until somebody has
 * acknowledged it, so one that came and went is not missed. It is looked at 10 times a second on a
 * thread of its own, whatever the screen is doing. The PLC is read every 100 ms: a bit that is on
 * for less than that can be missed, so let the PLC's program hold it.
 *
 * While the PLC does not answer nothing is known, so no alarm comes or goes, except ALM_NO_PLC.
 * That one waits 3 s, and after a start up to 30 s for the PLC's first answer, because the panel's
 * network comes up about 10 s after the program: otherwise every power-on would bring it.
 * A new alarm lights a dark screen. Every address must also be in the app's plc_watch() list.
 *
 * The number (1 to 999) is what the history knows an alarm by: keep it when the text changes, and
 * do not give it to another alarm. The history keeps the text as it was.
 *
 * The flash: the last 2048 events, each with its own checksum, written within 1 s of happening.
 * After a restart the alarms go on where they were: one that is still there is not a second event,
 * one that is gone gets its end, and what nobody had acknowledged still waits.
 */
#ifndef HK_ALARM_H
#define HK_ALARM_H
#include "hk_plc.h"
#include "hk_panel.h"
#include "hk_gateway.h"
#include "hk_store.h"
#include <limits.h>

#define ALM_MAX  200
#define ALM_KEEP 2048              /* events on the flash: 256 KB */
#define ALM_TEXT 100               /* bytes; a Thai letter is 3 */
#ifndef ALM_BEEP_EVERY
#define ALM_BEEP_EVERY 2000        /* ms from beep to beep while an alarm waits */
#endif
#ifndef ALM_START_GRACE
#define ALM_START_GRACE 30000      /* ms: after a start, ALM_NO_PLC waits for the first answer this long */
#endif

enum { ALM_ON, ALM_OFF, ALM_ABOVE, ALM_BELOW, ALM_NO_PLC };
typedef struct {
    int no;
    const char *text;
    Addr a;
    int kind;                      /* ALM_ON: the bit is 1 */
    int limit, back;               /* ABOVE: comes when the value is over limit, goes when it is back at `back` or less
                                    * (BELOW: the other way). limit = back lets a value at the limit flutter */
    int delay_ms;                  /* must last this long before it counts; 0 for NO_PLC means 3000 */
    int dec;                       /* decimals of the value in lists and CSV */
} HkAlarm;

typedef struct {
    int no;                        /* 0 in the history = the program (the panel) was started */
    char text[ALM_TEXT];
    int active, acked;             /* in alarm_list() at least one of active, !acked */
    int has_val, val, dec;         /* ABOVE and BELOW: the value when it came */
    time_t on, off, ack;           /* the unit's clock; 0 = not yet, or not known */
} HkAlmLine;

/* ---- one event as it is on the flash */
enum { AEV_START = 1, AEV_ON, AEV_OFF, AEV_ACK };
typedef struct {
    uint32_t seq, crc, t;
    uint16_t ms, no;
    uint8_t ev, has_val, dec, pad;
    int32_t val;
    char text[ALM_TEXT];
    uint32_t pad2;
} HkAlmRec;
_Static_assert(sizeof(HkAlmRec) == 128, "an event is 128 bytes");

HK pthread_mutex_t alm_mx = PTHREAD_MUTEX_INITIALIZER;
HK pthread_cond_t alm_cv = PTHREAD_COND_INITIALIZER;
HK const HkAlarm *alm_tab;
HK int alm_n, alm_beep;
HK struct {
    long long since;               /* the condition is true since, 0 = it is not */
    int line;                      /* its newest line in alm_hist, -1 = none any more */
    unsigned nth;                  /* that line's number: newer is higher; 0 = it never came */
    HkAlmLine now;                 /* the same line, kept here however long the history grows */
} alm_st[ALM_MAX];
HK HkAlmRec *alm_rec;              /* the events, a ring by seq */
HK uint32_t alm_seq, alm_written;  /* the next number; how far the flash is */
HK HkAlmLine *alm_hist;            /* one line an occurrence, a ring by alm_nhist */
HK unsigned alm_nhist, alm_ver;
HK int alm_fd = -1;
HK long long alm_quiet;            /* no beeps before this, on now_ms()'s clock */
HK long long alm_t0;               /* when alarm_start() ran, on the same clock */
HK int alm_linked;                 /* the PLC has answered since then */

HK uint32_t alm_crc(const HkAlmRec *r)
{
    HkAlmRec t = *r;
    t.crc = 0;
    return store_crc(0, &t, sizeof t);
}
HK int alm_index(int no) { for (int i = 0; i < alm_n; i++) if (alm_tab[i].no == no) return i; return -1; }
HK unsigned alarm_version(void) { return __atomic_load_n(&alm_ver, __ATOMIC_RELAXED); }

/* Bring the list and the alarms' states up to date with one event: a new one, or one read back
 * from the flash. With alm_mx held. */
HK void alm_apply(const HkAlmRec *r)
{
    int i = r->no ? alm_index(r->no) : -1, at = -1;
    if (r->ev == AEV_START || r->ev == AEV_ON) {
        HkAlmLine *l = &alm_hist[at = (int)(alm_nhist++ % ALM_KEEP)];
        for (int k = 0; k < alm_n; k++) if (alm_st[k].line == at) alm_st[k].line = -1;    /* the ring came round */
        *l = (HkAlmLine){ .no = r->no, .active = r->ev == AEV_ON, .acked = r->ev == AEV_START, .has_val = r->has_val,
                          .val = r->val, .dec = r->dec, .on = (time_t)r->t };
        memcpy(l->text, r->text, ALM_TEXT);
        if (i >= 0) { alm_st[i].line = at; alm_st[i].nth = alm_nhist; alm_st[i].now = *l; }
    } else {
        HkAlmLine *both[2] = { i >= 0 && alm_st[i].nth ? &alm_st[i].now : NULL, NULL };
        if (i >= 0) at = alm_st[i].line;
        else for (unsigned k = alm_nhist; at < 0 && k-- > 0 && alm_nhist - k <= ALM_KEEP; )     /* an alarm this program no longer has */
            if (alm_hist[k % ALM_KEEP].no == r->no) at = (int)(k % ALM_KEEP);
        if (at >= 0) both[1] = &alm_hist[at];
        for (int k = 0; k < 2; k++) {
            if (!both[k]) continue;
            if (r->ev == AEV_OFF) { both[k]->active = 0; both[k]->off = (time_t)r->t; }
            else { both[k]->acked = 1; both[k]->ack = (time_t)r->t; }
        }
    }
    __atomic_add_fetch(&alm_ver, 1, __ATOMIC_RELAXED);
}

/* A new event. With alm_mx held. */
HK void alm_event(int i, int ev, int has_val, int val)
{
    static const char *const E[] = { "", "started", "ON", "off", "acknowledged" };
    HkAlmRec r;
    struct timespec ts;
    memset(&r, 0, sizeof r);
    clock_gettime(CLOCK_REALTIME, &ts);
    r.seq = alm_seq++;
    r.t = (uint32_t)ts.tv_sec; r.ms = (uint16_t)(ts.tv_nsec / 1000000);
    r.ev = (uint8_t)ev;
    if (i >= 0) {
        r.no = (uint16_t)alm_tab[i].no;
        r.has_val = (uint8_t)has_val; r.val = val; r.dec = (uint8_t)alm_tab[i].dec;
        snprintf(r.text, sizeof r.text, "%s", alm_tab[i].text);
        for (size_t n = strlen(alm_tab[i].text) < sizeof r.text ? 0 : strlen(r.text); n > 0; n--)      /* cut between two letters */
            if (((uint8_t)alm_tab[i].text[n] & 0xC0) != 0x80) { memset(r.text + n, 0, sizeof r.text - n); break; }
    }
    r.crc = alm_crc(&r);
    alm_rec[r.seq % ALM_KEEP] = r;
    alm_apply(&r);
    pthread_cond_signal(&alm_cv);
    if (i >= 0) printf("alarm %d %s: %s\n", alm_tab[i].no, E[ev], alm_tab[i].text);
}

/* Is the condition true: 1, 0, or -1 = not known. */
HK int alm_test(const HkAlarm *a, int active, int *val)
{
    int v = 0;
    *val = 0;
    if (a->kind == ALM_NO_PLC) {
        char s[8];
        const char *state;
        int lvl;
        plc_link(s, sizeof s, 1, &state, &lvl);
        return lvl == 0;
    }
    if (a->kind == ALM_ON || a->kind == ALM_OFF) return get_bit(a->a, &v) ? v == (a->kind == ALM_ON) : -1;
    if (!get_word(a->a.n, &v, 1)) return -1;
    *val = v;
    if (a->kind == ALM_ABOVE) return active ? v > a->back : v > a->limit;
    return active ? v < a->back : v < a->limit;
}

HK void alm_totals(int *active, int *waiting, int *sounding)
{
    int a = 0, w = 0, s = 0;
    for (int i = 0; i < alm_n; i++) {
        int up = alm_st[i].now.active, unseen = !alm_st[i].now.acked;
        a += up; w += unseen; s += up && unseen;
    }
    if (active) *active = a;
    if (waiting) *waiting = w;
    if (sounding) *sounding = s;
}

HK void *alm_thread(void *arg)
{
    long long beep_at = 0;
    int sa = -1, sw = -1;
    (void)arg;
    for (;; usleep(100000)) {
        long long t = now_ms();
        int a, w, loud, came = 0, quiet;
        pthread_mutex_lock(&alm_mx);
        quiet = t < alm_quiet;
        for (int i = 0; i < alm_n; i++) {
            int val, is = alm_test(&alm_tab[i], alm_st[i].now.active, &val), hv = alm_tab[i].kind == ALM_ABOVE || alm_tab[i].kind == ALM_BELOW;
            int wait = alm_tab[i].delay_ms ? alm_tab[i].delay_ms : alm_tab[i].kind == ALM_NO_PLC ? 3000 : 0;
            if (is < 0) { alm_st[i].since = 0; continue; }
            if (alm_tab[i].kind == ALM_NO_PLC && !alm_linked) {   /* the panel's network comes up about 10 s after the program */
                char s[8];
                const char *st;
                int lvl;
                plc_link(s, sizeof s, 1, &st, &lvl);
                if (lvl == 2) alm_linked = 1;                       /* ONLINE; 1 = still connecting */
                else if (!alm_st[i].now.active && t - alm_t0 < ALM_START_GRACE) { alm_st[i].since = 0; continue; }
            }
            if (alm_st[i].now.active) { if (!is) alm_event(i, AEV_OFF, hv, val); alm_st[i].since = 0; continue; }
            if (!is) { alm_st[i].since = 0; continue; }
            if (!alm_st[i].since) alm_st[i].since = t;
            if (t - alm_st[i].since >= wait) { alm_event(i, AEV_ON, hv, val); came = 1; }
        }
        alm_totals(&a, &w, &loud);
        pthread_mutex_unlock(&alm_mx);
        if (came) panel_wake_soon("an alarm");
        if (alm_beep && loud && !quiet && t >= beep_at) { panel_beep(150); beep_at = t + ALM_BEEP_EVERY; }   /* one that flutters does not beep more often */
        if (a != sa || w != sw) { tag_set("alarms", sa = a); tag_set("alarms_waiting", sw = w); }   /* for gateway.json */
    }
    return NULL;
}

/* Its own thread, because the flash can take a while. Events that come within the same second go
 * together, so an alarm that flutters all day cannot wear the flash out (docs/alarms.md). */
HK void *alm_writer(void *arg)
{
    HkAlmRec buf[64];
    int told = 0;
    (void)arg;
    for (;; usleep(1000000)) {
        pthread_mutex_lock(&alm_mx);
        while (alm_written == alm_seq) pthread_cond_wait(&alm_cv, &alm_mx);
        for (int bad = 0; alm_written != alm_seq && !bad; ) {
            uint32_t from = alm_written, n = 0, slot = from % ALM_KEEP;
            while (n < 64 && from + n != alm_seq && slot + n < ALM_KEEP) { buf[n] = alm_rec[(from + n) % ALM_KEEP]; n++; }
            pthread_mutex_unlock(&alm_mx);
            bad = pwrite(alm_fd, buf, n * sizeof buf[0], (off_t)(slot * sizeof buf[0])) != (ssize_t)(n * sizeof buf[0]);
            if (bad && !told) { told = 1; printf("alarm: cannot write the history: %s\n", strerror(errno)); }
            pthread_mutex_lock(&alm_mx);
            if (!bad) { alm_written = from + n; told = 0; }
        }
        pthread_mutex_unlock(&alm_mx);
        if (fdatasync(alm_fd) < 0 && !told) { told = 1; printf("alarm: cannot write the history: %s\n", strerror(errno)); }
    }
    return NULL;
}

/* ---- for the screen */

/* No beeps for that many seconds. The alarms are shown and recorded as before, and when the time is
 * over the beeps come back by themselves: a panel cannot be left silent by mistake. */
HK void alarm_silence(int seconds)
{
    pthread_mutex_lock(&alm_mx);
    alm_quiet = seconds > 0 ? now_ms() + seconds * 1000LL : 0;
    pthread_mutex_unlock(&alm_mx);
    if (seconds > 0) printf("alarm: no beeps for %d s\n", seconds); else printf("alarm: beeps again\n");
}
HK int alarm_silent(void)          /* the seconds that are left, 0 = it beeps */
{
    pthread_mutex_lock(&alm_mx);
    long long left = alm_quiet - now_ms();
    pthread_mutex_unlock(&alm_mx);
    return left > 0 ? (int)((left + 999) / 1000) : 0;
}

/* How many conditions are true now, and how many alarms nobody has acknowledged yet. */
HK void alarm_count(int *active, int *waiting)
{
    pthread_mutex_lock(&alm_mx);
    alm_totals(active, waiting, NULL);
    pthread_mutex_unlock(&alm_mx);
}

HK int alarm_list(HkAlmLine *out, int max)
{
    int n = 0;
    unsigned under = UINT_MAX;
    pthread_mutex_lock(&alm_mx);
    while (n < max) {                                    /* the newest that is older than the last one taken */
        int best = -1;
        for (int i = 0; i < alm_n; i++)
            if ((alm_st[i].now.active || !alm_st[i].now.acked) && alm_st[i].nth < under && (best < 0 || alm_st[i].nth > alm_st[best].nth)) best = i;
        if (best < 0) break;
        under = alm_st[best].nth;
        out[n++] = alm_st[best].now;
    }
    pthread_mutex_unlock(&alm_mx);
    return n;
}

HK int alarm_history_rows(void) { pthread_mutex_lock(&alm_mx); int n = alm_nhist < ALM_KEEP ? (int)alm_nhist : ALM_KEEP; pthread_mutex_unlock(&alm_mx); return n; }
HK int alarm_history(HkAlmLine *out, int max, int skip)
{
    int n = 0;
    pthread_mutex_lock(&alm_mx);
    int rows = alm_nhist < ALM_KEEP ? (int)alm_nhist : ALM_KEEP;
    for (int k = skip; n < max && k < rows; k++) out[n++] = alm_hist[(alm_nhist - 1 - (unsigned)k) % ALM_KEEP];
    pthread_mutex_unlock(&alm_mx);
    return n;
}

/* Somebody has seen it. Alarms already acknowledged are passed over. */
HK void alarm_ack(int no)
{
    pthread_mutex_lock(&alm_mx);
    int i = alm_index(no);
    if (i >= 0 && !alm_st[i].now.acked) alm_event(i, AEV_ACK, 0, 0);
    pthread_mutex_unlock(&alm_mx);
}
HK void alarm_ack_all(void)
{
    pthread_mutex_lock(&alm_mx);
    for (int i = 0; i < alm_n; i++) if (!alm_st[i].now.acked) alm_event(i, AEV_ACK, 0, 0);
    pthread_mutex_unlock(&alm_mx);
}

/* For usb_export("ALARM", alarm_csv, NULL): oldest first, opens in Excel. */
HK int alarm_csv(FILE *f, void *arg)
{
    (void)arg;
    fputs("\xEF\xBB\xBFNO,ALARM,ON,ACKNOWLEDGED,OFF,VALUE\r\n", f);
    for (int k = alarm_history_rows() - 1; k >= 0; k--) {
        HkAlmLine l;
        char s[3][24] = { "", "", "" };
        if (alarm_history(&l, 1, k) != 1) continue;
        const time_t t[3] = { l.on, l.ack, l.off };
        for (int i = 0; i < 3; i++) if (t[i]) { struct tm tm; gmtime_r(&t[i], &tm); strftime(s[i], sizeof s[i], "%Y-%m-%d %H:%M:%S", &tm); }
        for (char *p = l.text; *p; p++) if (*p == ',' || *p == '"') *p = ' ';
        fprintf(f, "%d,%s,%s,%s,%s,", l.no, l.no ? l.text : "(START)", s[0], s[1], s[2]);
        if (l.has_val) { int p = 1; for (int i = 0; i < l.dec; i++) p *= 10; fprintf(f, l.dec ? "%s%d.%0*d" : "%s%d", l.val < 0 ? "-" : "", abs(l.val) / p, l.dec, abs(l.val) % p); }
        if (fputs("\r\n", f) < 0) return -1;
    }
    return ferror(f) ? -1 : 0;
}

/* In setup(). beep: the buzzer sounds every 2 s while an alarm is there that nobody acknowledged. */
HK int alarm_start(const HkAlarm *tab, int n, int beep)
{
    char path[128];
    pthread_t t;
    if (n < 1 || n > ALM_MAX) { fprintf(stderr, "alarm: 1 to %d alarms\n", ALM_MAX); return -1; }
    for (int i = 0; i < n; i++) {
        int bad = tab[i].no < 1 || tab[i].no > 999 || ((tab[i].kind == ALM_ABOVE) && tab[i].back > tab[i].limit) ||
                  ((tab[i].kind == ALM_BELOW) && tab[i].back < tab[i].limit) ||
                  ((tab[i].kind == ALM_ABOVE || tab[i].kind == ALM_BELOW) && tab[i].a.area != 'D');
        for (int k = 0; k < i; k++) if (tab[k].no == tab[i].no) bad = 1;
        if (bad) { fprintf(stderr, "alarm: %d (%s): its number, or limit and back, are not valid\n", tab[i].no, tab[i].text); return -1; }
        alm_st[i].line = -1; alm_st[i].now.acked = 1;
    }
    alm_tab = tab; alm_n = n; alm_beep = beep; alm_t0 = now_ms();
    alm_rec = calloc(ALM_KEEP, sizeof *alm_rec);
    alm_hist = calloc(ALM_KEEP, sizeof *alm_hist);
    if (!alm_rec || !alm_hist) { fprintf(stderr, "alarm: out of memory\n"); return -1; }
    if (beep && pn_open() == 0) pn_tone();                /* here, before there are two threads */

    int dir = store_dir();
    alm_fd = dir < 0 ? -1 : open(store_path("alarms", path, sizeof path), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (alm_fd < 0) printf("alarm: no history on the flash: %s\n", strerror(errno));
    else {
        HkAlmRec r;
        uint32_t top = 0, bad = 0, good = 0;
        for (int k = 0; k < ALM_KEEP && pread(alm_fd, &r, sizeof r, (off_t)k * (off_t)sizeof r) == sizeof r; k++) {
            if (r.crc != alm_crc(&r) || r.seq % ALM_KEEP != (uint32_t)k || !r.seq) { bad += r.seq || r.crc; continue; }
            alm_rec[k] = r;
            good++;
            if (r.seq > top) top = r.seq;
        }
        alm_seq = top + 1;
        for (uint32_t q = top > ALM_KEEP - 1 ? top - (ALM_KEEP - 1) : 1; good && q <= top; q++)
            if (alm_rec[q % ALM_KEEP].seq == q) alm_apply(&alm_rec[q % ALM_KEEP]);
        /* A program that keeps crashing must not push the alarms out with its starts: of many in a
         * row the first and the last stay. */
        if (top > 1 && alm_rec[top % ALM_KEEP].ev == AEV_START && alm_rec[(top - 1) % ALM_KEEP].ev == AEV_START && alm_nhist) { alm_seq = top; alm_nhist--; }
        fsync(dir);
        printf("alarm: %u events from the flash", good);
        if (bad) printf(", %u damaged and left out", bad);
        printf("\n");
    }
    if (dir >= 0) close(dir);
    if (!alm_seq) alm_seq = 1;                            /* 0 marks an empty place */
    alm_written = alm_seq;
    pthread_mutex_lock(&alm_mx);
    alm_event(-1, AEV_START, 0, 0);
    pthread_mutex_unlock(&alm_mx);
    if (pthread_create(&t, NULL, alm_thread, NULL) != 0) { fprintf(stderr, "alarm: no thread\n"); return -1; }
    pthread_detach(t);
    if (alm_fd >= 0 && pthread_create(&t, NULL, alm_writer, NULL) == 0) pthread_detach(t);
    return 0;
}

#endif
