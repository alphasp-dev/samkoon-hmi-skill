/*
 * shell.h - the frame around every screen of the showcase: the header (logo, tabs, the PLC
 * link), the footer (link statistics, the last write, the reply-time trace) and the
 * interface a screen implements.
 */

typedef struct {
    const char *tab;
    int  (*setup)(void);           /* once, before the first draw; may be NULL */
    void (*statics)(void);         /* the static parts, drawn into the background */
    void (*dynamic)(int force);    /* redraw what changed (everything if force) and present it */
    int  (*tick)(void);            /* animation and polling; the ms until the next tick */
    void (*down)(int x, int y), (*move)(int x, int y), (*up)(int x, int y);
    void (*leave)(void);           /* another tab was chosen; may be NULL */
    int  (*modal)(void);           /* 1 while the screen covers the shell (a keypad); may be NULL */
    void (*background)(void);      /* called every tick while another tab is shown; may be NULL */
} Screen;

#include "img/factonation-logo.h"   /* IMG_LOGO, 139 x 48: tools/png-to-c.ps1 from img/factonation-logo.png */
#define LOGO_X 24
#define LOGO_Y 4                   /* centred in the header */
#define HDR_H  56                  /* header: 0..55, rule at 56 */
#define FOOT_Y 546                 /* footer: 546..599 */
#define TAB_X  (LOGO_X + IMG_LOGO.w + 40)       /* the first tab label: 203 */
#define TAB_GAP 40                 /* between tab labels */
#define LINK_X 610                 /* the link readout lives right of here */

/* ---- the link, top right: address, light, state */
static char shown_link[128];

static void shell_link(int force)
{
    char addr[80], key[128];
    const char *state;
    int lvl;
    plc_link(addr, sizeof addr, 1, &state, &lvl);
    snprintf(key, sizeof key, "%s|%s", addr, state);
    if (!force && !strcmp(key, shown_link)) return;
    snprintf(shown_link, sizeof shown_link, "%s", key);
    restore_bg(LINK_X, 4, W - LINK_X, 48);
    int sx = 1000 - tw(state, 2), lx = sx - 18;
    text(sx, 22, state, 2, lvl == 2 ? C_T300 : lvl == 1 ? C_S500 : C_TEXT);
    if (lvl == 2) led(lx, 28, 5, 13, C_T300, C_T400, C_T500, 170);   /* on only while polls succeed */
    else if (lvl == 1) disc_aa(lx, 28, 5, C_S500);
    else if (lvl == 0) ring(lx, 28, 5, 1.5, C_S400);
    text_r(lvl >= 0 ? lx - 20 : sx - 20, 22, addr, 2, C_S400);
    present(LINK_X, 4, W - LINK_X, 48);
}

/* ---- footer, left: counts and the last write */
static char shown_foot[160];

static void shell_footer(int force)
{
    char l1[64], l2[96], key[160];
    HkStats s;
    plc_stats(&s);
    if (plc_local) snprintf(l1, sizeof l1, "LOCAL MEMORY");
    else snprintf(l1, sizeof l1, "OK %lu   ERR %lu", s.ok, s.err);
    snprintf(l2, sizeof l2, "%s", s.last[0] ? s.last : "แตะปุ่มเพื่อสั่งงาน");
    snprintf(key, sizeof key, "%s|%s", l1, l2);
    if (!force && !strcmp(key, shown_foot)) return;
    snprintf(shown_foot, sizeof shown_foot, "%s", key);
    restore_bg(0, FOOT_Y, 560, H - FOOT_Y);
    text(24, 556, l1, 2, C_S400);
    text(24, 578, l2, 2, C_S500);
    present(0, FOOT_Y, 560, H - FOOT_Y);
}

/* ---- footer, right: the reply time of every poll cycle, newest on the right, like a scope
 * in roll mode. A failed cycle is a full-height steel bar. Redrawn at most twice a second. */
#define TR_X 704
#define TR_Y 552
#define TR_W 296
#define TR_H 42
static unsigned shown_hist = ~0u;
static long long trend_at;

static void shell_trend(int force)
{
    if (plc_local) return;
    short h[PLC_HIST];
    unsigned seq;
    int n = plc_hist(h, &seq);
    long long now = now_ms();
    if (!force && (seq == shown_hist || now - trend_at < 500)) return;
    shown_hist = seq; trend_at = now;

    int mx = 0;
    for (int i = 0; i < n; i++) if (h[i] > mx) mx = h[i];
    int scale = 10;
    while (scale < mx) scale = scale == 10 ? 20 : scale == 20 ? 50 : scale * 2;

    char s[24];
    restore_bg(560, FOOT_Y, W - 560, H - FOOT_Y);
    text_r(TR_X - 12, 556, "REPLY", 2, C_S400);
    if (n && h[n - 1] >= 0) snprintf(s, sizeof s, "%d MS", h[n - 1]);
    else snprintf(s, sizeof s, n ? "NONE" : "----");
    text_r(TR_X - 12, 578, s, 2, n && h[n - 1] >= 0 ? C_TEXT : C_S500);
    fill(TR_X, TR_Y, TR_W, TR_H, C_WELL);
    frame(TR_X, TR_Y, TR_W, TR_H, 1, C_S200);
    fill(TR_X + 1, TR_Y + TR_H / 2, TR_W - 2, 1, RGB(0x1A, 0x1B, 0x1E));
    int top = TR_Y + 1, bot = TR_Y + TR_H - 2, span = bot - top, prev = -1;
    for (int i = 0; i < n && i < TR_W - 2; i++) {
        int x = TR_X + 1 + (TR_W - 2 - n) + i;
        if (n > TR_W - 2) x = TR_X + 1 + i - (n - (TR_W - 2));
        if (x < TR_X + 1) continue;
        if (h[i] < 0) { fill(x, top, 1, span + 1, C_S300); prev = -1; continue; }
        int y = bot - h[i] * span / scale;
        if (y < top) y = top;
        for (int yy = y + 1; yy <= bot; yy++) blend_px(x, yy, C_T500, 40);
        if (prev < 0) prev = y;
        int y0 = prev < y ? prev : y, y1 = prev < y ? y : prev;
        fill(x, y0, 1, y1 - y0 + 1, C_T400);
        prev = y;
    }
    snprintf(s, sizeof s, "%d", scale);                 /* the scale, on a backing so a failure bar never hides it */
    int sw = tw(s, 1);
    fill(TR_X + TR_W - sw - 6, TR_Y + 2, sw + 4, 10, C_WELL);
    text_r(TR_X + TR_W - 4, TR_Y + 4, s, 1, C_S400);
    present(560, FOOT_Y, W - 560, H - FOOT_Y);
}

/* ---- the header's static part: logo, tabs (the current one underlined in teal: it is the
 * state of the tab control), the rule */
static int tab_left(const Screen *const *screens, int i)
{
    int x = TAB_X;
    for (int k = 0; k < i; k++) x += tw(screens[k]->tab, 2) + TAB_GAP;
    return x;
}

static void shell_header(const Screen *const *screens, int n, int cur)
{
    image(LOGO_X, LOGO_Y, &IMG_LOGO);
    for (int i = 0; i < n; i++) {
        int x = tab_left(screens, i), w = tw(screens[i]->tab, 2);
        text(x, 22, screens[i]->tab, 2, i == cur ? C_TEXT : C_S400);
        if (i == cur) fill(x, 47, w, 3, C_T400);
    }
    fill(0, HDR_H, W, 1, C_S200);
}

/* A tab is touched anywhere in the header within half a gap of its label. */
static int shell_tab_at(const Screen *const *screens, int n, int x, int y)
{
    if (y >= HDR_H) return -1;
    for (int i = 0; i < n; i++) {
        int l = tab_left(screens, i);
        if (x >= l - TAB_GAP / 2 && x < l + tw(screens[i]->tab, 2) + TAB_GAP / 2) return i;
    }
    return -1;
}

/* ---- a bit button: the command it writes, lit (teal) while the monitored bit is ON */
#define BTN_GLOW 8
static void bit_button(int x, int y, int w, int h, const char *title, const char *addr,
                       int lit, int pressed, int valid)
{
    restore_bg(x - BTN_GLOW, y - BTN_GLOW, w + 2 * BTN_GLOW, h + 2 * BTN_GLOW);
    if (pressed) {
        chamfer_fill(x, y, w, h, 10, C_S200, C_S200);
        chamfer_line(x, y, w, h, 10, C_T300, 255);
    } else if (lit) {
        chamfer_glow(x, y, w, h, 10, C_T500, 110, 6);
        chamfer_fill(x, y, w, h, 10, RGB(0x0B, 0x45, 0x40), C_T950);
        chamfer_line(x, y, w, h, 10, C_T400, 255);
    } else {
        chamfer_fill(x, y, w, h, 10, C_S100, C_S50);
        chamfer_line(x, y, w, h, 10, C_S300, 255);
    }
    text(x + 14, y + 14, title, 2, lit || pressed ? C_TEXT : C_S500);
    if (addr) text_r(x + w - 14, y + 14, addr, 2, lit ? C_T300 : C_S400);
    text(x + 14, y + h - 34, valid ? (lit ? "ON" : "OFF") : "----", 3, lit ? C_T300 : C_S400);
    present(x - BTN_GLOW, y - BTN_GLOW, w + 2 * BTN_GLOW, h + 2 * BTN_GLOW);
}

/* An action key (no state of its own): steel, teal edge while pressed. */
static void key_button(int x, int y, int w, int h, const char *label, int pressed, int enabled)
{
    restore_bg(x, y, w, h);
    chamfer_fill(x, y, w, h, 8, pressed ? C_S200 : C_S100, pressed ? C_S200 : C_S50);
    chamfer_line(x, y, w, h, 8, pressed ? C_T300 : C_S300, 255);
    text_c(x + w / 2, y + (h - 21) / 2, label, 3, enabled ? C_TEXT : C_S400);
    present(x, y, w, h);
}

static int hit(int x, int y, int bx, int by, int bw, int bh) { return x >= bx && x < bx + bw && y >= by && y < by + bh; }
