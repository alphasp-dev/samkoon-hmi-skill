/*
 * hk_process.h - process graphics: a dial gauge, pipes with moving flow, a pump with a turning
 * impeller, a valve (ISA bowtie) and a tank with its level.
 *
 * Each widget has a static part, drawn once into the screen's background between bg_reset()
 * and bg_capture() (the dial, the pipe casings, the vessel), and a dynamic part, redrawn when
 * its value changes (the needle, the flow, the impeller, the liquid). The dynamic part restores
 * its own pixels from bgimg first, so nothing is ever drawn twice over itself.
 *
 * Teal is state: a value arc, flow in a pipe, a pump that reports running, an open valve,
 * liquid. A stopped pump, a closed valve, an empty pipe are steel. Motion only while the
 * state it shows is true: dashes move only while flow > 0, the impeller turns only while the
 * PLC says the pump runs.
 *
 * When a frame redraws several widgets, redraw the devices (pump, valve) before the pipes:
 * a device's box can touch the end of a pipe, and the pipe redraw puts the flow back.
 */
#ifndef HK_PROCESS_H
#define HK_PROCESS_H
#include "hk_text.h"

/* Restore a disc of radius r from bgimg (the inside of a round device, never its surround). */
HK void restore_disc(double cx, double cy, double r)
{
    for (int y = (int)floor(cy - r); y <= (int)ceil(cy + r); y++) {
        double dy = y - cy, hw = r * r - dy * dy;
        if (hw < 0) continue;
        hw = sqrt(hw);
        int x0 = (int)ceil(cx - hw), x1 = (int)floor(cx + hw);
        restore_bg(x0, y, x1 - x0 + 1, 1);
    }
}

/* ================================================================ gauge
 * A 270-degree dial: min at 7:30, max at 4:30, through 12 o'clock. The 7-segment readout sits
 * in the gap at the bottom. */
#define GAUGE_A0 (0.75 * M_PI)
#define GAUGE_A1 (2.25 * M_PI)

typedef struct {
    int cx, cy, r;           /* centre, outer radius */
    double min, max;
    int majors, minors;      /* labelled intervals; minor ticks per interval */
    double hi;               /* the HIGH zone runs from hi to max (a band outside the track); > max = none */
    const char *unit;        /* under the readout, e.g. "L/MIN" */
    int dec;                 /* decimals in the readout and in the labels' step (labels use 0) */
    char shown[48];          /* what is drawn now, so an unchanged value is not redrawn */
} HkGauge;

HK double gauge_angle(const HkGauge *g, double v)
{
    double f = g->max > g->min ? (v - g->min) / (g->max - g->min) : 0;
    return GAUGE_A0 + clampd(f, 0, 1) * (GAUGE_A1 - GAUGE_A0);
}

static inline int gauge_track_r(const HkGauge *g) { return g->r - 20; }
static inline const Seg7 *gauge_seg(const HkGauge *g) { return g->r >= 100 ? &SEG_SMALL : &SEG_TINY; }

/* The dial face, track, ticks, labels and HIGH band. Draw into the background. */
HK void gauge_static(const HkGauge *g)
{
    int rt = gauge_track_r(g), ls = g->r >= 100 ? 2 : 1;
    disc_aa(g->cx, g->cy, g->r, C_WELL);
    ring(g->cx, g->cy, g->r - 1, 2, C_S200);
    arc_aa(g->cx, g->cy, rt, 8, GAUGE_A0, GAUGE_A1, C_S200, 255);
    if (g->hi < g->max) arc_aa(g->cx, g->cy, rt + 8, 2, gauge_angle(g, g->hi), GAUGE_A1, C_S400, 255);
    int n = g->majors * (g->minors > 0 ? g->minors : 1);
    for (int i = 0; i <= n; i++) {
        double a = GAUGE_A0 + (GAUGE_A1 - GAUGE_A0) * i / n, c = cos(a), s = sin(a);
        int major = g->minors <= 0 || i % g->minors == 0;
        double r0 = rt - 8, r1 = major ? rt - 20 : rt - 14;
        line_aa(g->cx + c * r0, g->cy + s * r0, g->cx + c * r1, g->cy + s * r1, major ? 2 : 1,
                major ? C_S400 : C_S300, 255);
        if (!major) continue;
        char t[16];
        snprintf(t, sizeof t, "%g", g->min + (g->max - g->min) * i / n);
        double rl = rt - 20 - (ls == 2 ? 22 : 12);
        int lx = (int)(g->cx + c * rl), ly = (int)(g->cy + s * rl);
        text(lx - tw(t, ls) / 2, ly - 4 * ls, t, ls, C_S400);
    }
    const Seg7 *sg = gauge_seg(g);
    if (g->unit) text_c(g->cx, g->cy + g->r * 46 / 100 + sg->h + 8, g->unit, ls, C_S400);
}

/* The value arc, the set-point mark (NAN = none), the needle and the readout. Draws and
 * presents only when something visible changed (or force). Returns 1 if it drew. */
HK int gauge_draw(HkGauge *g, double v, int valid, double mark, int force)
{
    char key[48];
    double a = gauge_angle(g, v);
    snprintf(key, sizeof key, "%d|%.3f|%.*f|%.3f", valid, a, g->dec, v, isnan(mark) ? -1.0 : gauge_angle(g, mark));
    if (!force && !strcmp(key, g->shown)) return 0;
    snprintf(g->shown, sizeof g->shown, "%s", key);

    int rt = gauge_track_r(g), cx = g->cx, cy = g->cy;
    restore_disc(cx, cy, g->r - 3);
    if (valid && a > GAUGE_A0 + 0.002)
        arc_aa(cx, cy, rt, 8, GAUGE_A0, a, v >= g->hi ? C_T300 : C_T500, 255);
    if (!isnan(mark)) {                                   /* a small triangle inside the track */
        double m = gauge_angle(g, mark), c = cos(m), s = sin(m), r0 = rt - 6, r1 = rt - 18;
        double p[6] = { cx + c * r0, cy + s * r0,
                        cx + c * r1 - s * 6, cy + s * r1 + c * 6,
                        cx + c * r1 + s * 6, cy + s * r1 - c * 6 };
        convex_aa(p, 3, C_TEXT, 255);
    }

    const Seg7 *sg = gauge_seg(g);
    char t[24];
    int cells = 4, ry = cy + g->r * 46 / 100;
    if (valid) snprintf(t, sizeof t, "%.*f", g->dec, v); else snprintf(t, sizeof t, "----");
    int wseg = seg_width(sg, t, cells);
    if (valid) {
        double c = cos(a), s = sin(a);
        line_aa(cx - c * 14, cy - s * 14, cx + c * (rt - 10), cy + s * (rt - 10), 3, C_TEXT, 255);
    }
    disc_aa(cx, cy, 9, C_S300);
    disc_aa(cx, cy, 4, C_WELL);
    fill(cx - wseg / 2 - 6, ry - 6, wseg + 12, sg->h + 12, C_WELL);   /* the readout wins over the needle */
    if (valid) seg_text(sg, cx + wseg / 2, ry, t, cells, C_TEXT, 0);
    else for (int i = 0; i < cells; i++) {                           /* dashes: middle segments only */
        int pitch = sg->w + sg->gap, x0 = cx + wseg / 2 - cells * pitch + sg->gap;
        seg_cell(sg, x0 + i * pitch, ry, 0x7F, 0, 0, C_GHOST, 255);
        seg_cell(sg, x0 + i * pitch, ry, SEG_MINUS, 0, 0, C_S400, 255);
    }
    present(cx - g->r, cy - g->r, 2 * g->r + 1, 2 * g->r + 1);
    return 1;
}

/* ================================================================ pipes
 * A pipe is a polyline of horizontal and vertical runs. Round joins come from round line
 * ends. Flow is a dash pattern moving along the bore from the first point to the last. */
#define PIPE_D 18                /* outside diameter */
#define PIPE_BORE 10             /* the dark bore the flow is drawn in */
#define PIPE_DASH 14             /* flow: dash on, gap off, thickness */
#define PIPE_GAP 12
#define PIPE_FLOW_T 6

typedef struct { int n; int x[8], y[8]; } HkPipe;

/* Casings of every pipe first, then every bore, so tees and crossings join cleanly. */
HK void pipe_static(const HkPipe *p, int np)
{
    for (int k = 0; k < np; k++)
        for (int i = 0; i + 1 < p[k].n; i++)
            line_aa(p[k].x[i], p[k].y[i], p[k].x[i + 1], p[k].y[i + 1], PIPE_D, C_S300, 255);
    for (int k = 0; k < np; k++)
        for (int i = 0; i + 1 < p[k].n; i++)
            line_aa(p[k].x[i], p[k].y[i], p[k].x[i + 1], p[k].y[i + 1], PIPE_D - 4, C_S100, 255);
    for (int k = 0; k < np; k++)
        for (int i = 0; i + 1 < p[k].n; i++)
            line_aa(p[k].x[i], p[k].y[i], p[k].x[i + 1], p[k].y[i + 1], PIPE_BORE, C_WELL, 255);
}

/* The box one run's flow is drawn in: the bore and the dashes' round ends at a joint. A
 * pipe's two free ends meet a device (or end in the open), so the box stops at the end point
 * there and the flow stops PIPE_END short of it: the redraw never touches the device. */
#define PIPE_END 4
static inline void pipe_run_box(const HkPipe *p, int i, int *x, int *y, int *w, int *h)
{
    int m = PIPE_BORE / 2 + 1;
    int ma = i == 0 ? 0 : m, mb = i + 2 == p->n ? 0 : m;        /* margin at point i, at point i + 1 */
    int ax = p->x[i], ay = p->y[i], bx = p->x[i + 1], by = p->y[i + 1];
    int x0, x1, y0, y1;
    if (ay == by) {                                                /* horizontal run */
        x0 = ax < bx ? ax - ma : bx - mb; x1 = ax < bx ? bx + mb : ax + ma;
        y0 = ay - m; y1 = ay + m;
    } else {                                                       /* vertical run */
        y0 = ay < by ? ay - ma : by - mb; y1 = ay < by ? by + mb : ay + ma;
        x0 = ax - m; x1 = ax + m;
    }
    *x = x0; *y = y0; *w = x1 - x0 + 1; *h = y1 - y0 + 1;
}

/* Redraw the bore of a pipe: empty, or with flow dashes at `phase` (pixels; increase it to
 * move the flow forward). Presents the pipe. */
HK void pipe_flow(const HkPipe *p, double phase, int on)
{
    int x, y, w, h;
    for (int i = 0; i + 1 < p->n; i++) { pipe_run_box(p, i, &x, &y, &w, &h); restore_bg(x, y, w, h); }
    if (on) {
        const double per = PIPE_DASH + PIPE_GAP;
        double S = 0, total = 0;
        for (int i = 0; i + 1 < p->n; i++) total += hypot(p->x[i + 1] - p->x[i], p->y[i + 1] - p->y[i]);
        phase = fmod(phase, per);
        if (phase < 0) phase += per;
        for (int i = 0; i + 1 < p->n; i++) {
            double dx = p->x[i + 1] - p->x[i], dy = p->y[i + 1] - p->y[i], L = hypot(dx, dy);
            if (L <= 0) continue;
            double lo = fmax(S, PIPE_END), hi = fmin(S + L, total - PIPE_END);
            for (double d0 = floor((S - phase) / per) * per + phase; d0 < S + L; d0 += per) {
                double a = fmax(d0, lo), b = fmin(d0 + PIPE_DASH, hi);
                if (b - a < 0.5) continue;
                double ua = (a - S) / L, ub = (b - S) / L;
                line_aa(p->x[i] + dx * ua, p->y[i] + dy * ua, p->x[i] + dx * ub, p->y[i] + dy * ub,
                        PIPE_FLOW_T, C_T400, 255);
            }
            S += L;
        }
    }
    for (int i = 0; i + 1 < p->n; i++) { pipe_run_box(p, i, &x, &y, &w, &h); present(x, y, w, h); }
}

/* ================================================================ pump
 * A round casing on a foot, inlet on the left and outlet on the right at the centre line. */
typedef struct { int cx, cy, r; } HkPump;

HK void pump_static(const HkPump *p)
{
    double f[8] = { p->cx - p->r * 0.55, p->cy + p->r * 0.6, p->cx + p->r * 0.55, p->cy + p->r * 0.6,
                    p->cx + p->r * 0.9, p->cy + p->r + 10, p->cx - p->r * 0.9, p->cy + p->r + 10 };
    convex_aa(f, 4, C_S200, 255);                                 /* the foot */
    disc_aa(p->cx, p->cy, p->r, C_S300);
    disc_aa(p->cx, p->cy, p->r - 3, C_WELL);
}

/* The impeller at angle (radians): teal while the PLC reports the pump running, steel
 * otherwise. Turn the angle only while running. */
HK void pump_draw(const HkPump *p, double angle, int running)
{
    restore_disc(p->cx, p->cy, p->r - 3.5);
    uint32_t c = running ? C_T400 : C_S400;
    double rb = p->r - 9, w = p->r * 0.16;
    for (int k = 0; k < 4; k++) {                                 /* four swept blades */
        double a = angle + k * M_PI / 2, a2 = a + 0.45;
        double q[8] = {
            p->cx + cos(a + M_PI / 2) * w * 0.6, p->cy + sin(a + M_PI / 2) * w * 0.6,
            p->cx + cos(a - M_PI / 2) * w * 0.6, p->cy + sin(a - M_PI / 2) * w * 0.6,
            p->cx + cos(a2) * rb - cos(a2 + M_PI / 2) * w * 0.4, p->cy + sin(a2) * rb - sin(a2 + M_PI / 2) * w * 0.4,
            p->cx + cos(a2) * rb + cos(a2 + M_PI / 2) * w * 0.4, p->cy + sin(a2) * rb + sin(a2 + M_PI / 2) * w * 0.4,
        };
        convex_aa(q, 4, c, 255);
    }
    disc_aa(p->cx, p->cy, p->r * 0.22, running ? C_T300 : C_S500);
    disc_aa(p->cx, p->cy, p->r * 0.08, C_WELL);
    present(p->cx - p->r, p->cy - p->r, 2 * p->r + 1, 2 * p->r + 1);
}

/* ================================================================ valve
 * ISA bowtie on a horizontal pipe, with its actuator above. s = half the bowtie's width. */
typedef struct { int cx, cy, s; } HkValve;

HK void valve_static(const HkValve *v)
{
    fill(v->cx - 1, v->cy - v->s - 6, 3, v->s + 6, C_S300);                       /* stem */
    chamfer_fill(v->cx - v->s * 3 / 4, v->cy - v->s - 26, v->s * 3 / 2, 20, 4, C_S100, C_S100);
    chamfer_line(v->cx - v->s * 3 / 4, v->cy - v->s - 26, v->s * 3 / 2, 20, 4, C_S300, 255);
}

HK void valve_draw(const HkValve *v, int open)
{
    int s = v->s, hh = s * 7 / 10;
    restore_bg(v->cx - s - 2, v->cy - hh - 2, 2 * s + 5, 2 * hh + 5);
    double l[6] = { v->cx - s, v->cy - hh, v->cx - s, v->cy + hh, v->cx, v->cy };
    double r[6] = { v->cx + s, v->cy - hh, v->cx + s, v->cy + hh, v->cx, v->cy };
    if (open) {
        convex_aa(l, 3, C_T500, 255);
        convex_aa(r, 3, C_T500, 255);
    } else {
        convex_aa(l, 3, C_S400, 255);
        convex_aa(r, 3, C_S400, 255);
        double li[6] = { v->cx - s + 3, v->cy - hh + 5, v->cx - s + 3, v->cy + hh - 5, v->cx - 5, v->cy };
        double ri[6] = { v->cx + s - 3, v->cy - hh + 5, v->cx + s - 3, v->cy + hh - 5, v->cx + 5, v->cy };
        convex_aa(li, 3, C_S100, 255);
        convex_aa(ri, 3, C_S100, 255);
    }
    present(v->cx - s - 2, v->cy - hh - 2, 2 * s + 5, 2 * hh + 5);
}

/* ================================================================ tank
 * A vertical vessel with rounded ends and a scale on its right. */
typedef struct { int x, y, w, h; } HkTank;

static inline int tank_rr(const HkTank *t) { return t->w / 4; }

HK void tank_static(const HkTank *t)
{
    rrect_fill(t->x, t->y, t->w, t->h, tank_rr(t), C_WELL, C_WELL, t->y);
    rrect_line(t->x, t->y, t->w, t->h, tank_rr(t), 2, C_S300);
    for (int i = 0; i <= 10; i++) {                                /* scale: 0..100 %, labels at 0/50/100 */
        int y = t->y + t->h - 8 - (t->h - 16) * i / 10, major = i % 5 == 0;
        fill(t->x + t->w + 4, y, major ? 12 : 7, 1, major ? C_S400 : C_S300);
        if (major) {
            char s[8];
            snprintf(s, sizeof s, "%d", i * 10);
            text(t->x + t->w + 20, y - 3, s, 1, C_S400);
        }
    }
}

/* The liquid at level 0..1 (valid = 0: the vessel shows empty). */
HK void tank_draw(const HkTank *t, double level, int valid)
{
    int in = 4, ix = t->x + in, iy = t->y + in, iw = t->w - 2 * in, ih = t->h - 2 * in;
    restore_bg(t->x + 2, t->y + 2, t->w - 4, t->h - 4);
    if (valid && level > 0) {
        level = clampd(level, 0, 1);
        int ys = iy + ih - (int)(ih * level + 0.5);
        rrect_fill(ix, iy, iw, ih, tank_rr(t) - in, C_T900, C_T950, ys);
        int rr = tank_rr(t) - in, l = ix, r = ix + iw - 1;              /* the surface line */
        if (ys < iy + rr || ys > iy + ih - 1 - rr) {
            double cy = ys < iy + rr ? iy + rr - 0.5 : iy + ih - rr - 0.5, d = fabs(ys - cy);
            double half = d < rr ? sqrt(rr * rr - d * d) : 0;
            l = (int)ceil(ix + rr - 0.5 - half); r = (int)floor(ix + iw - rr - 0.5 + half);
        }
        if (r > l) fill(l, ys, r - l + 1, 2, C_T400);
    }
    present(t->x, t->y, t->w, t->h);
}

#endif
