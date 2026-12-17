/*
 * hk_trend.h - curves over time from the data log (hk_datalog.h): live, and back through
 * everything the log still holds.
 *
 *   static HkTrend tr = { .x = 24, .y = 84, .w = 976, .h = 400, .lo = 0, .hi = 100, .divs = 5,
 *                         .pen = { { 0, C_TEXT }, { 1, C_S400, 1 } }, .npen = 2,
 *                         .bit = { 2 }, .nbit = 1, .span_s = 60 };
 *   log_start(COLS, 3, 1000, 24);                  in setup(): the numbers above are its columns
 *   bg_capture() ... trend_draw(&tr, 1);           after the screen's static parts
 *   trend_draw(&tr, 0);                            in tick()
 *   trend_down(&tr, x, y), trend_move(...), trend_up(...)      in the touch callbacks
 *   trend_span(&tr, 600); trend_live(&tr);         from buttons
 *
 * Every pen shares ONE scale, so put only values of the same unit in one trend and use a second
 * trend under it for another unit. hi <= lo lets the scale follow what is visible. A bit is not a
 * curve but a lane under them: filled while it is on, dark while off, empty where nothing is known.
 *
 * Drag to go back in time, touch for a cursor that shows the values there, touch it again to
 * remove it. Where the PLC did not answer, or the panel was off, there is a gap and no line
 * across it. When many samples fall on one pixel the line covers all of them from the lowest to
 * the highest, so a short peak shows in a 24-hour view too.
 *
 * .dash = 1 draws a dashed step line, for a set point: it holds its value until the next change.
 */
#ifndef HK_TREND_H
#define HK_TREND_H
#include "hk_text.h"
#include "hk_datalog.h"

#define TR_MAXPEN 4
#define TR_MAXW   1280
#define TR_LANE   26               /* height of a bit's lane */
#define TR_GAP    8                /* between the curves and the first lane */
#define TR_KEY    46               /* height of the line of names and values on top */
#define TR_FOOT   28               /* room for the times at the bottom */

typedef struct { int col; uint32_t c; int dash; } HkPen;
typedef struct {
    int x, y, w, h;                /* everything: names, scale, curves, times */
    double lo, hi;                 /* the scale, in the value as shown (12.3, not 123) */
    int divs;                      /* lines across, 5 when 0 */
    HkPen pen[TR_MAXPEN]; int npen;
    int bit[TR_MAXPEN], nbit;
    int span_s;                    /* seconds from left to right */
    int margin;                    /* room for the scale's numbers and the lanes' names, 72 when 0 */
    long long end, cursor;         /* ms of the clock; end 0 = live, cursor 0 = none. The widget sets them */
    int down, panned, x0; long long end0;
    uint64_t seen; long long at;   /* what is drawn */
} HkTrend;

typedef struct { int x, y, w, h; } HkBox;
HK HkBox trend_plot(const HkTrend *t)
{
    int m = t->margin ? t->margin : 72;
    return (HkBox){ t->x + m, t->y + TR_KEY, t->w - m, t->h - TR_KEY - TR_FOOT - (t->nbit ? t->nbit * TR_LANE + TR_GAP : 0) };
}
HK int trend_bottom(const HkTrend *t) { return t->y + t->h - TR_FOOT; }     /* of the lanes, or of the curves when there are none */

HK long long log_ms(const HkLogRow *r) { return (long long)r->t * 1000 + r->ms; }
HK double trend_val(const HkLogRow *r, int col)
{
    double v = log_col[col].is_signed ? (int16_t)r->v[col] : r->v[col];
    for (int i = 0; i < log_col[col].dec; i++) v /= 10;
    return v;
}

/* The row number (counted from the program's first) at or before a time; -1 = none. The rows are
 * in order of time, unless somebody set the clock back. */
HK long long trend_find(long long ms)
{
    if (!log_ring || !log_ring->total) return -1;
    long long hi = (long long)log_ring->total - 1, lo = log_ring->total > log_ring->cap ? (long long)(log_ring->total - log_ring->cap) : 0, first = lo;
    while (lo < hi) {
        long long mid = (lo + hi + 1) / 2;
        if (log_ms(&log_ring->row[mid % log_ring->cap]) <= ms) lo = mid; else hi = mid - 1;
    }
    return lo == first && log_ms(&log_ring->row[lo % log_ring->cap]) > ms ? -1 : lo;
}

HK long long trend_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* The smallest of 1, 2, 5 x 10^n that is at least v. */
HK double trend_nice(double v)
{
    double p = pow(10, floor(log10(v > 0 ? v : 1)));
    return v <= p * 1.0001 ? p : v <= 2.0001 * p ? 2 * p : v <= 5.0001 * p ? 5 * p : 10 * p;
}

HK const char *trend_time(char *s, size_t n, long long ms, const char *fmt)
{
    time_t t = (time_t)(ms / 1000);
    struct tm tm;
    gmtime_r(&t, &tm);             /* the unit keeps local time in its clock (units/<model>.md) */
    strftime(s, n, fmt, &tm);
    return s;
}

/* Names and values on top: at the cursor, or the newest. Looking at the past without a cursor there
 * are no values, only which stretch of time it is. */
HK void trend_key(HkTrend *t)
{
    char s[48], e[24];
    int x = t->x, yb = t->y + 26, past = t->end && !t->cursor;
    restore_bg(t->x, t->y, t->w, TR_KEY - 11);
    long long k = t->cursor ? trend_find(t->cursor) : past ? -1 : log_ring && log_ring->total ? (long long)log_ring->total - 1 : -1;
    const HkLogRow *r = k >= 0 ? &log_ring->row[k % log_ring->cap] : NULL;
    if (r && t->cursor && t->cursor - log_ms(r) > 2LL * log_period) r = NULL;         /* the cursor stands in a gap */
    for (int i = 0; i < t->npen; i++) {
        const HkPen *p = &t->pen[i];
        for (int q = 0; q < 28; q++) if (!p->dash || q % 10 < 6) fill(x + q, yb - 7, 1, 3, p->c);
        x += 36;
        ft_text(x, yb, log_col[p->col].label, 20, FT_REGULAR, C_S500);
        x += ft_width(log_col[p->col].label, 20, FT_REGULAR) + 10;
        if (r && r->ok >> p->col & 1) snprintf(s, sizeof s, "%.*f", log_col[p->col].dec, trend_val(r, p->col)); else snprintf(s, sizeof s, past ? "" : "----");
        ft_text(x, yb, s, 24, FT_BOLD, C_TEXT);
        x += (ft_width(*s ? s : "00.0", 24, FT_BOLD) / 24 + 1) * 24 + 24;                          /* in steps, so that a digit more does not move the rest */
    }
    if (t->cursor) trend_time(s, sizeof s, t->cursor, "%d/%m %H:%M:%S");
    else if (past) {
        const char *hm = t->span_s < 300 ? "%H:%M:%S" : "%H:%M";
        long long a = t->end - t->span_s * 1000LL;
        snprintf(s, sizeof s, "%s %s", trend_time(e, sizeof e, a, "%d/%m"), trend_time((char[12]){ 0 }, 12, a, hm));
        size_t n = strlen(s);
        int other_day = t->end / 86400000 != a / 86400000;
        snprintf(s + n, sizeof s - n, " - %s%s", other_day ? trend_time(e, sizeof e, t->end, "%d/%m ") : "", trend_time((char[12]){ 0 }, 12, t->end, hm));
    }
    if (t->cursor || past) ft_text_r(t->x + t->w, yb, s, 22, FT_BOLD, C_TEXT);
    present(t->x, t->y, t->w, TR_KEY - 11);
}

HK void trend_plot_draw(HkTrend *t)
{
    static struct { float lo, hi, first, last; } c[TR_MAXPEN][TR_MAXW];
    static uint8_t has[TR_MAXPEN][TR_MAXW], cut[TR_MAXPEN][TR_MAXW], lane[TR_MAXPEN][TR_MAXW];
    HkBox b = trend_plot(t);
    if (!log_ring || t->npen > TR_MAXPEN || t->nbit > TR_MAXPEN || b.w < 10 || b.w > TR_MAXW || t->span_s < 1) return;
    const long long span = t->span_s * 1000LL, t1 = t->end ? t->end : trend_now(), t0 = t1 - span;
    const int period = log_period, sparse = span / period < b.w / 2;
    memset(has, 0, sizeof has); memset(cut, 0, sizeof cut); memset(lane, 0, sizeof lane);

    /* ---- the rows of this stretch of time, one from before it included, column by column */
    long long from = trend_find(t0), to = trend_find(t1), prev = 0;
    if (from < 0) from = log_ring->total > log_ring->cap ? (long long)(log_ring->total - log_ring->cap) : 0;
    double vmin = 1e18, vmax = -1e18;
    for (long long k = from; k <= to; k++) {
        const HkLogRow *r = &log_ring->row[k % log_ring->cap];
        long long ms = log_ms(r);
        int gap = prev && ms - prev > period * 5LL / 2, col = (int)((ms - t0) * b.w / span);
        prev = ms;
        if (!r->t || col >= b.w) continue;
        int until = (int)((ms + period - t0) * b.w / span);                       /* a lane holds its state for one period */
        for (int i = 0; i < t->nbit; i++) {
            if (!(r->ok >> t->bit[i] & 1)) continue;
            int on = r->v[t->bit[i]] & 1;
            for (int q = col < 0 ? 0 : col; q <= until && q < b.w; q++)
                if (on) lane[i][q] = 2;                                             /* on at any moment of this pixel shows */
                else if (q > col || !lane[i][q]) lane[i][q] = 1;
        }
        if (col < 0) continue;
        for (int i = 0; i < t->npen; i++) {
            int lc = t->pen[i].col;
            if (gap) cut[i][col] = 1;
            if (!(r->ok >> lc & 1)) { cut[i][col] = 1; continue; }
            float v = (float)trend_val(r, lc);
            if (!has[i][col]) { has[i][col] = 1; c[i][col].lo = c[i][col].hi = c[i][col].first = v; }
            if (v < c[i][col].lo) c[i][col].lo = v;
            if (v > c[i][col].hi) c[i][col].hi = v;
            c[i][col].last = v;
            vmin = fmin(vmin, v); vmax = fmax(vmax, v);
        }
    }

    /* ---- the scale */
    int divs = t->divs > 0 ? t->divs : 5;
    double lo = t->lo, hi = t->hi;
    if (hi <= lo) {
        if (vmax < vmin) { vmin = 0; vmax = 1; }
        double step = trend_nice(fmax(vmax - vmin, fmax(fabs(vmax) * 0.02, 0.1)) / divs);
        lo = floor(vmin / step) * step;
        while (lo + divs * step < vmax) { step = trend_nice(step * 1.01); lo = floor(vmin / step) * step; }
        hi = lo + divs * step;
    }
    double step = (hi - lo) / divs;
    int dec = step >= 1 && fabs(step - round(step)) < 1e-6 ? 0 : step >= 0.1 ? 1 : 2;

    restore_bg(t->x, b.y - 10, t->w, t->y + t->h - b.y + 10);
    fill(b.x, b.y, b.w, b.h, C_WELL);
    for (int i = 0; i <= divs; i++) {
        char s[24];
        int y = b.y + (int)((b.h - 1) * (double)i / divs + 0.5);
        fill(b.x, y, b.w, 1, C_S200);
        snprintf(s, sizeof s, "%.*f", dec, hi - i * step);
        ft_text_r(b.x - 10, y + 7, s, 18, FT_REGULAR, C_S500);
    }
    static const int STEPS[] = { 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600, 7200, 10800, 21600, 43200, 86400 };
    int ts = STEPS[15], bottom = trend_bottom(t);
    for (int i = 15; i >= 0; i--) if (STEPS[i] * 1000LL * b.w / span >= 110) ts = STEPS[i];
    for (long long m = (t0 / 1000 / ts + 1) * ts * 1000LL; m <= t1; m += ts * 1000LL) {
        char s[16];
        int x = b.x + (int)((m - t0) * b.w / span);
        fill(x, b.y, 1, bottom - b.y, C_S200);
        trend_time(s, sizeof s, m, ts < 60 ? "%H:%M:%S" : "%H:%M");
        int w = ft_width(s, 18, FT_REGULAR);
        if (x - w / 2 >= b.x - 10 && x + w / 2 <= t->x + t->w) ft_text_c(x, bottom + 22, s, 18, FT_REGULAR, C_S500);
    }

    /* ---- the curves */
#define TR_Y(v) (b.y + (b.h - 1) * (1 - clampd(((v) - lo) / (hi - lo), 0, 1)))
    for (int i = 0; i < t->npen; i++) {
        const uint32_t col = t->pen[i].c;
        int at = -1;                                               /* the last column with a value, -1 after a gap */
        for (int q = 0; q < b.w; q++) {
            if (cut[i][q] && !has[i][q]) { at = -1; continue; }
            if (!has[i][q]) continue;
            if (cut[i][q]) at = -1;
            double y0 = TR_Y(c[i][q].hi), y1 = TR_Y(c[i][q].lo);
            if (t->pen[i].dash) {
                int ya = at >= 0 ? (int)(TR_Y(c[i][at].last) + 0.5) : 0;
                if (at >= 0) for (int x = at; x < q; x++) if (((b.x + x) & 15) < 9) fill(b.x + x, ya, 1, 2, col);
                if (at >= 0) { y0 = fmin(y0, ya); y1 = fmax(y1, ya); }
                if (y1 - y0 > 1) fill(b.x + q, (int)(y0 + 0.5), 2, (int)(y1 - y0 + 2), col);
            } else if (sparse) {
                if (at >= 0) line_aa(b.x + at, TR_Y(c[i][at].last), b.x + q, TR_Y(c[i][q].first), 2, col, 255);
                else disc_aa(b.x + q, TR_Y(c[i][q].first), 1.2, col);
                if (y1 - y0 > 1) fill(b.x + q, (int)(y0 + 0.5), 2, (int)(y1 - y0 + 1), col);
            } else {
                if (at == q - 1 && at >= 0) {                      /* touch the column before, so that a steep edge has no hole */
                    double a0 = TR_Y(c[i][at].hi), a1 = TR_Y(c[i][at].lo);
                    if (y0 > a1) y0 = a1;
                    if (y1 < a0) y1 = a0;
                } else if (at >= 0) line_aa(b.x + at, TR_Y(c[i][at].last), b.x + q, TR_Y(c[i][q].first), 2, col, 255);
                fill(b.x + q, (int)(y0 + 0.5), 1, (int)(y1 - y0 + 2.5), col);
            }
            at = q;
        }
    }

    /* ---- the bits */
    for (int i = 0; i < t->nbit; i++) {
        int y = b.y + b.h + TR_GAP + i * TR_LANE;
        ft_text_r(b.x - 10, y + 20, log_col[t->bit[i]].label, 18, FT_REGULAR, C_S500);
        for (int q = 0; q < b.w; q++) if (lane[i][q]) fill(b.x + q, y + 8, 1, TR_LANE - 12, lane[i][q] == 2 ? C_T500 : C_S100);
    }

    /* ---- the cursor */
    if (t->cursor >= t0 && t->cursor <= t1) {
        long long k = trend_find(t->cursor);
        const HkLogRow *r = k >= 0 ? &log_ring->row[k % log_ring->cap] : NULL;
        int x = b.x + (int)((t->cursor - t0) * b.w / span);
        fill(x, b.y, 1, bottom - b.y, C_TEXT);
        for (int i = 0; r && t->cursor - log_ms(r) <= 2LL * period && i < t->npen; i++)
            if (r->ok >> t->pen[i].col & 1) { disc_aa(x, TR_Y(trend_val(r, t->pen[i].col)), 6, C_WELL); disc_aa(x, TR_Y(trend_val(r, t->pen[i].col)), 4, t->pen[i].c); }
    }
#undef TR_Y
    present(t->x, b.y - 10, t->w, t->y + t->h - b.y + 10);
}

/* Draws what changed; force draws all of it. Live, the curves move when a pixel's worth of time has
 * passed, at most once a second and at least every 5 s. 1 = something was drawn. */
HK int trend_draw(HkTrend *t, int force)
{
    if (!log_ring) return 0;
    long long now = now_ms(), every = t->span_s * 1000LL / (t->w > 0 ? t->w : 1);
    int more = log_ring->total != t->seen, did = 0;
    every = every < 1000 ? 1000 : every > 5000 ? 5000 : every;
    if (every < log_period) every = log_period;
    if (force || (more && !t->cursor)) { trend_key(t); did = 1; }
    if (force || (!t->end && more && now - t->at >= every - 50)) { trend_plot_draw(t); t->at = now; did = 1; }
    t->seen = log_ring->total;
    return did;
}

HK void trend_live(HkTrend *t) { t->end = t->cursor = 0; trend_draw(t, 1); }
HK int trend_is_live(const HkTrend *t) { return !t->end; }

/* Another stretch of time: around the cursor when there is one, else up to the same right edge. */
HK void trend_span(HkTrend *t, int seconds)
{
    t->span_s = seconds;
    if (t->cursor) { long long e = t->cursor + seconds * 500LL; t->end = e >= trend_now() ? 0 : e; }
    trend_draw(t, 1);
}

/* ---- touch: down returns 1 when the finger is on the curves, and the others follow it then. */
HK int trend_down(HkTrend *t, int x, int y)
{
    HkBox b = trend_plot(t);
    t->down = x >= b.x && x < b.x + b.w && y >= b.y && y < trend_bottom(t);
    t->panned = 0; t->x0 = x;
    t->end0 = t->end ? t->end : trend_now();
    return t->down;
}
HK void trend_move(HkTrend *t, int x, int y)
{
    HkBox b = trend_plot(t);
    (void)y;
    if (!t->down || !log_ring || !log_ring->total || (!t->panned && abs(x - t->x0) < 14)) return;
    t->panned = 1;
    long long span = t->span_s * 1000LL, now = trend_now(), e = t->end0 - (long long)(x - t->x0) * span / b.w;
    uint64_t first = log_ring->total > log_ring->cap ? log_ring->total - log_ring->cap : 0;
    long long oldest = log_ms(&log_ring->row[first % log_ring->cap]);
    if (e < oldest + span / 4) e = oldest + span / 4;
    t->end = e >= now - span / 200 ? 0 : e;                        /* pushed to the right edge: live again */
    if (now_ms() - t->at >= 30) { trend_draw(t, 1); t->at = now_ms(); }
}
HK void trend_up(HkTrend *t, int x, int y)
{
    HkBox b = trend_plot(t);
    (void)y;
    if (!t->down) return;
    t->down = 0;
    if (!t->panned) {
        long long span = t->span_s * 1000LL, t1 = t->end ? t->end : trend_now();
        long long at = t1 - span + (long long)(x - b.x) * span / b.w;
        t->cursor = t->cursor && llabs(at - t->cursor) * b.w < 16 * span ? 0 : at;
    }
    trend_draw(t, 1);
}

#endif
