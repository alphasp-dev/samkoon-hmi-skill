/*
 * hk_keypad.h - a keypad over the screen for typing a number.
 *
 *   keypad_open("น้ำ (L)", 1200, 1, 0, 5000, 1, entered, arg, redraw);
 *       title, the value now (1200 is 120.0 with 1 decimal), is it known, min, max, decimals;
 *       entered(v, arg) is called only with a value inside the limits; redraw() draws the whole
 *       screen again once the keypad is gone
 *   in touch.down:  if (keypad_down(x, y)) return;        1 = the keypad is up and took the touch
 *   in touch.up:    if (keypad_up(x, y)) return;
 *   in tick():      if (keypad_shown()) return 50;        draw nothing over it
 *
 * Sized for 1024 x 600; its place is centred on other sizes. Needs HK_SARABUN for the Thai words.
 * It is 532 high: with an alarm line at the bottom of the screen, #define KPD_Y before the include so
 * that the line stays in sight, and go on drawing it (examples/batch/batch.c).
 */
#ifndef HK_KEYPAD_H
#define HK_KEYPAD_H
#include "hk_text.h"

typedef void (*HkEntered)(int v, void *arg);
HK struct {
    int open, pressed, cur, known, min, max, dec;
    char title[96], buf[16];
    const char *msg;
    HkEntered fn; void *arg;
    void (*redraw)(void);
    uint32_t *under;               /* the dimmed screen behind it */
} kpd = { .pressed = -1 };

#define KPD_W 500
#define KPD_H 532
#define KPD_X ((W - KPD_W) / 2)
#ifndef KPD_Y
#define KPD_Y ((H - KPD_H) / 2 + 10)
#endif
static const char *const KPD_KEY[16] = { "7", "8", "9", "ลบ", "4", "5", "6", "ล้าง", "1", "2", "3", "ยกเลิก", "+/-", "0", ".", "ตกลง" };

HK int keypad_shown(void) { return kpd.open; }

HK void kpd_rect(int i, int *x, int *y) { *x = KPD_X + 15 + i % 4 * 120; *y = KPD_Y + 222 + i / 4 * 77; }

HK const char *kpd_fmt(char *s, size_t n, int v, int dec)
{
    int p = 1;
    for (int k = 0; k < dec; k++) p *= 10;
    if (dec) snprintf(s, n, "%s%d.%0*d", v < 0 ? "-" : "", abs(v) / p, dec, abs(v) % p); else snprintf(s, n, "%d", v);
    return s;
}

HK void kpd_draw(int all)
{
    char s[96], a[16], b[16];
    int cx = KPD_X + KPD_W / 2;
    restore_from(kpd.under, KPD_X - 12, KPD_Y - 12, KPD_W + 24, KPD_H + 24);
    chamfer_glow(KPD_X, KPD_Y, KPD_W, KPD_H, 20, C_T500, 100, 8);
    chamfer_fill(KPD_X, KPD_Y, KPD_W, KPD_H, 20, C_S100, C_S50);
    chamfer_line(KPD_X, KPD_Y, KPD_W, KPD_H, 20, C_T400, 255);
    text_c(cx, KPD_Y + 16, kpd.title, 3, C_TEXT);
    snprintf(s, sizeof s, "ค่าปัจจุบัน %s", kpd.known ? kpd_fmt(a, sizeof a, kpd.cur, kpd.dec) : "----");
    text_c(cx, KPD_Y + 50, s, 2, C_S400);
    fill(KPD_X + 15, KPD_Y + 74, KPD_W - 30, 72, C_WELL);
    corners(KPD_X + 15, KPD_Y + 74, KPD_W - 30, 72, 14, C_T400);
    seg_text(&SEG_KP, KPD_X + KPD_W - 44, KPD_Y + 85, kpd.buf, 6, C_TEXT, 50);
    snprintf(s, sizeof s, "ต่ำสุด %s   สูงสุด %s", kpd_fmt(a, sizeof a, kpd.min, kpd.dec), kpd_fmt(b, sizeof b, kpd.max, kpd.dec));
    text_c(cx, KPD_Y + 160, s, 2, C_S400);
    text_c(cx, KPD_Y + 188, kpd.msg, 2, C_TEXT);
    for (int i = 0; i < 16; i++) {
        int x, y, enter = i == 15, down = i == kpd.pressed, word = i % 4 == 3;
        kpd_rect(i, &x, &y);
        chamfer_fill(x, y, 110, 70, 8, down ? C_T900 : enter ? C_T400 : C_S200, down ? C_T950 : enter ? C_T500 : C_S100);
        chamfer_line(x, y, 110, 70, 8, down || enter ? C_T300 : C_S300, 255);
        ft_text_c(x + 55, y + 46, KPD_KEY[i], word ? 26 : 32, FT_BOLD, enter && !down ? C_PAGE : word ? C_S500 : C_TEXT);
    }
    if (all) present_all(); else present(KPD_X - 12, KPD_Y - 12, KPD_W + 24, KPD_H + 24);
}

HK void keypad_open(const char *title, int cur, int known, int min, int max, int dec, HkEntered fn, void *arg, void (*redraw)(void))
{
    if (!kpd.under && !(kpd.under = malloc((size_t)W * H * 4))) return;
    for (size_t i = 0; i < (size_t)W * H; i++) {
        uint32_t p = px[i];
        kpd.under[i] = RGB(((p >> 16) & 255) * 3 / 10, ((p >> 8) & 255) * 3 / 10, (p & 255) * 3 / 10);
    }
    memcpy(px, kpd.under, (size_t)W * H * 4);
    snprintf(kpd.title, sizeof kpd.title, "%s", title);
    kpd.cur = cur; kpd.known = known; kpd.min = min; kpd.max = max; kpd.dec = dec;
    kpd.fn = fn; kpd.arg = arg; kpd.redraw = redraw;
    kpd.buf[0] = 0; kpd.msg = ""; kpd.pressed = -1; kpd.open = 1;
    kpd_draw(1);
}

HK void keypad_close(void) { kpd.open = 0; if (kpd.redraw) kpd.redraw(); }

/* What is typed, in the last decimal: 0, -1 = no number, -2 = too many decimals. */
HK int kpd_value(int *out)
{
    long long v = 0;
    int dot = -1, any = 0;
    for (const char *s = kpd.buf; *s; s++) {
        if (*s == '-') continue;
        if (*s == '.') { dot = 0; continue; }
        if (dot >= 0 && ++dot > kpd.dec) return -2;
        v = v * 10 + (*s - '0');
        any = 1;
    }
    for (int k = dot < 0 ? 0 : dot; k < kpd.dec; k++) v *= 10;
    if (v > 2000000000LL) v = 2000000000LL;
    *out = (int)(kpd.buf[0] == '-' ? -v : v);
    return any ? 0 : -1;
}

HK void kpd_press(int k)
{
    size_t n = strlen(kpd.buf);
    kpd.msg = "";
    if (k == 3) { if (n) kpd.buf[n - 1] = 0; }
    else if (k == 7) kpd.buf[0] = 0;
    else if (k == 11) { keypad_close(); return; }
    else if (k == 12) {
        if (kpd.min >= 0) kpd.msg = "ค่าติดลบไม่ได้";
        else if (kpd.buf[0] == '-') memmove(kpd.buf, kpd.buf + 1, n);
        else if (n < sizeof kpd.buf - 1) { memmove(kpd.buf + 1, kpd.buf, n + 1); kpd.buf[0] = '-'; }
    } else if (k == 15) {
        int v = 0, r = kpd_value(&v);
        if (r == -2) kpd.msg = "ทศนิยมเกินกำหนด";
        else if (r < 0) kpd.msg = "ใส่ตัวเลขก่อน";
        else if (v < kpd.min || v > kpd.max) kpd.msg = "เกินช่วงที่กำหนด";
        else {
            printf("keypad: %s = %s\n", kpd.title, kpd.buf);
            kpd.open = 0;
            if (kpd.fn) kpd.fn(v, kpd.arg);
            keypad_close();
            return;
        }
        printf("keypad: %s = %s refused\n", kpd.title, kpd.buf);
    } else if (KPD_KEY[k][0] == '.') {
        if (!kpd.dec) kpd.msg = "ค่านี้ไม่มีทศนิยม";
        else if (!strchr(kpd.buf, '.') && n < 9) strcat(kpd.buf, ".");
    } else if (n < 9) { kpd.buf[n] = KPD_KEY[k][0]; kpd.buf[n + 1] = 0; }
    kpd_draw(0);
}

HK int kpd_at(int x, int y)
{
    for (int i = 0; i < 16; i++) { int a, b; kpd_rect(i, &a, &b); if (x >= a && x < a + 110 && y >= b && y < b + 70) return i; }
    return -1;
}
HK int keypad_down(int x, int y)
{
    if (!kpd.open) return 0;
    kpd.pressed = kpd_at(x, y);
    if (kpd.pressed >= 0) kpd_draw(0);
    return 1;
}
HK int keypad_up(int x, int y)
{
    if (!kpd.open) return 0;
    int k = kpd.pressed;
    kpd.pressed = -1;
    if (k >= 0 && k == kpd_at(x, y)) kpd_press(k); else if (k >= 0) kpd_draw(0);
    return 1;
}

#endif
