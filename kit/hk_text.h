/*
 * hk_text.h - a 5x7 bitmap font (upper case, digits, punctuation) at integer scales, and
 * 7-segment numerals with the unlit segments faintly drawn, as on a real display.
 *
 * Text: text(x, y, s, scale, colour); a character cell is 6 x 8 * scale pixels. With
 * HK_SARABUN defined before hk.h, the same calls draw with Sarabun instead (hk_font.h).
 * 7-segment: seg_text(style, right_x, y, "123.4", cells, colour, glow) right-aligns a value
 * in at least `cells` digit cells; unused cells show only their unlit segments.
 */
#ifndef HK_TEXT_H
#define HK_TEXT_H
#include "hk_gfx.h"
#ifdef HK_SARABUN
#include "hk_font.h"
#endif

/* Classic 5x7 font, ASCII 0x20..0x5A, one byte per column, bit 0 = top row. Lower case is
 * drawn as upper case. */
static const unsigned char HK_FONT[59][5] = {
    {0x00,0x00,0x00,0x00,0x00}, {0x00,0x00,0x5F,0x00,0x00}, {0x00,0x07,0x00,0x07,0x00},
    {0x14,0x7F,0x14,0x7F,0x14}, {0x24,0x2A,0x7F,0x2A,0x12}, {0x23,0x13,0x08,0x64,0x62},
    {0x36,0x49,0x55,0x22,0x50}, {0x00,0x05,0x03,0x00,0x00}, {0x00,0x1C,0x22,0x41,0x00},
    {0x00,0x41,0x22,0x1C,0x00}, {0x14,0x08,0x3E,0x08,0x14}, {0x08,0x08,0x3E,0x08,0x08},
    {0x00,0x50,0x30,0x00,0x00}, {0x08,0x08,0x08,0x08,0x08}, {0x00,0x60,0x60,0x00,0x00},
    {0x20,0x10,0x08,0x04,0x02},
    {0x3E,0x51,0x49,0x45,0x3E}, {0x00,0x42,0x7F,0x40,0x00}, {0x42,0x61,0x51,0x49,0x46},
    {0x21,0x41,0x45,0x4B,0x31}, {0x18,0x14,0x12,0x7F,0x10}, {0x27,0x45,0x45,0x45,0x39},
    {0x3C,0x4A,0x49,0x49,0x30}, {0x01,0x71,0x09,0x05,0x03}, {0x36,0x49,0x49,0x49,0x36},
    {0x06,0x49,0x49,0x29,0x1E},
    {0x00,0x36,0x36,0x00,0x00}, {0x00,0x56,0x36,0x00,0x00}, {0x08,0x14,0x22,0x41,0x00},
    {0x14,0x14,0x14,0x14,0x14}, {0x00,0x41,0x22,0x14,0x08}, {0x02,0x01,0x51,0x09,0x06},
    {0x32,0x49,0x79,0x41,0x3E},
    {0x7E,0x11,0x11,0x11,0x7E}, {0x7F,0x49,0x49,0x49,0x36}, {0x3E,0x41,0x41,0x41,0x22},
    {0x7F,0x41,0x41,0x22,0x1C}, {0x7F,0x49,0x49,0x49,0x41}, {0x7F,0x09,0x09,0x09,0x01},
    {0x3E,0x41,0x49,0x49,0x7A}, {0x7F,0x08,0x08,0x08,0x7F}, {0x00,0x41,0x7F,0x41,0x00},
    {0x20,0x40,0x41,0x3F,0x01}, {0x7F,0x08,0x14,0x22,0x41}, {0x7F,0x40,0x40,0x40,0x40},
    {0x7F,0x02,0x0C,0x02,0x7F}, {0x7F,0x04,0x08,0x10,0x7F}, {0x3E,0x41,0x41,0x41,0x3E},
    {0x7F,0x09,0x09,0x09,0x06}, {0x3E,0x41,0x51,0x21,0x5E}, {0x7F,0x09,0x19,0x29,0x46},
    {0x46,0x49,0x49,0x49,0x31}, {0x01,0x01,0x7F,0x01,0x01}, {0x3F,0x40,0x40,0x40,0x3F},
    {0x1F,0x20,0x40,0x20,0x1F}, {0x3F,0x40,0x38,0x40,0x3F}, {0x63,0x14,0x08,0x14,0x63},
    {0x07,0x08,0x70,0x08,0x07}, {0x61,0x51,0x49,0x45,0x43},
};

HK void draw_char(int x, int y, unsigned char c, int s, uint32_t col)
{
    if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    if (c < 0x20 || c > 0x5A) c = '?';
    const unsigned char *g = HK_FONT[c - 0x20];
    for (int cx = 0; cx < 5; cx++)
        for (int cy = 0; cy < 7; cy++)
            if ((g[cx] >> cy) & 1) fill(x + cx * s, y + cy * s, s, s, col);
}

#ifdef HK_SARABUN
/* text() and tw() draw with Sarabun (hk_font.h) at the bitmap font's geometry: y is the top of
 * the capitals, 7 * s pixels tall, and scale 3 and up is bold. UTF-8, so Thai works too. */
static inline int hk_text_px(int s) { return 10 * s; }
static inline int hk_text_wt(int s) { return s >= 3 ? FT_BOLD : FT_REGULAR; }
HK int tw(const char *t, int s) { return ft_width(t, hk_text_px(s), hk_text_wt(s)); }
HK void text(int x, int y, const char *t, int s, uint32_t c) { ft_text(x, y + 7 * s, t, hk_text_px(s), hk_text_wt(s), c); }
#else
/* Width in pixels of t at scale s (no trailing gap). */
HK int tw(const char *t, int s) { int n = (int)strlen(t); return n ? n * 6 * s - s : 0; }
HK void text(int x, int y, const char *t, int s, uint32_t c)
{
    for (; *t; t++, x += 6 * s) draw_char(x, y, (unsigned char)*t, s, c);
}
#endif
HK void text_c(int cx, int y, const char *t, int s, uint32_t c) { text(cx - tw(t, s) / 2, y, t, s, c); }
HK void text_r(int rx, int y, const char *t, int s, uint32_t c) { text(rx - tw(t, s), y, t, s, c); }

/* A section label with a rule to the right edge (x1). */
HK void section(int x, int y, int x1, const char *label)
{
    text(x, y, label, 2, C_S400);
    int rx = x + tw(label, 2) + 14;
    fill(rx, y + 6, x1 - rx, 1, C_S200);
}

/* ---- 7-segment numerals, slanted. Segment bits: a = 0 (top), b, c, d (bottom), e, f,
 * g = 6 (middle). */
static const uint8_t HK_SEG[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };
#define SEG_MINUS 0x40

typedef struct { int h, w, t, gap; double skew; } Seg7;   /* cell height, width, stroke, gap, slant */
HK const Seg7 SEG_BIG   = { 46, 26, 6, 10, 0.10 };
HK const Seg7 SEG_SMALL = { 34, 19, 5, 7, 0.10 };
HK const Seg7 SEG_TINY  = { 22, 12, 3, 5, 0.10 };
HK const Seg7 SEG_KP    = { 50, 28, 6, 10, 0.10 };

static inline int hk_skew_at(const Seg7 *g, int y0, int row) { return (int)((g->h - (row - y0)) * g->skew + 0.5); }

HK void seg_h(const Seg7 *g, int y0, int xa, int xb, int yc, int ht, uint32_t c, int a)
{
    for (int dy = -ht; dy <= ht; dy++) {
        int row = yc + dy, ad = dy < 0 ? -dy : dy, l = xa + ad, r = xb - ad;
        if (r >= l) blend_span(l + hk_skew_at(g, y0, row), row, r - l + 1, c, a);
    }
}

HK void seg_v(const Seg7 *g, int y0, int xc, int ya, int yb, int ht, uint32_t c, int a)
{
    for (int row = ya; row <= yb; row++) {
        int d = row - ya < yb - row ? row - ya : yb - row, hw = d < ht ? d : ht;
        blend_span(xc - hw + hk_skew_at(g, y0, row), row, 2 * hw + 1, c, a);
    }
}

/* One digit cell at (x, y). grow > 0 widens the segments, for the glow passes. */
HK void seg_cell(const Seg7 *g, int x, int y, int mask, int dp, int grow, uint32_t c, int a)
{
    int t2 = g->t / 2, ht = t2 + grow;
    int xl = x + t2, xr = x + g->w - 1 - t2, yt = y + t2, ym = y + g->h / 2, yb = y + g->h - 1 - t2;
    if (mask & 0x01) seg_h(g, y, xl + 1, xr - 1, yt, ht, c, a);
    if (mask & 0x40) seg_h(g, y, xl + 1, xr - 1, ym, ht, c, a);
    if (mask & 0x08) seg_h(g, y, xl + 1, xr - 1, yb, ht, c, a);
    if (mask & 0x20) seg_v(g, y, xl, yt + 1, ym - 1, ht, c, a);
    if (mask & 0x02) seg_v(g, y, xr, yt + 1, ym - 1, ht, c, a);
    if (mask & 0x10) seg_v(g, y, xl, ym + 1, yb - 1, ht, c, a);
    if (mask & 0x04) seg_v(g, y, xr, ym + 1, yb - 1, ht, c, a);
    if (dp) {
        int s = g->t + 2 * grow, dx = x + g->w + (g->gap - g->t) / 2 - grow, dy = y + g->h - g->t - grow;
        for (int j = 0; j < s; j++) blend_span(dx, dy + j, s, c, a);
    }
}

/* Split a formatted value (digits, '.', '-') into cells. */
HK int seg_parse(const char *s, int *mask, int *dp, int max)
{
    int n = 0;
    for (; *s && n < max; s++) {
        if (*s >= '0' && *s <= '9') { mask[n] = HK_SEG[*s - '0']; dp[n++] = 0; }
        else if (*s == '-') { mask[n] = SEG_MINUS; dp[n++] = 0; }
        else if (*s == '.') { if (n) dp[n - 1] = 1; else { mask[n] = 0; dp[n++] = 1; } }
    }
    return n;
}

HK int seg_width(const Seg7 *g, const char *s, int cells)
{
    int mask[24], dp[24], n = seg_parse(s, mask, dp, 24);
    if (n < cells) n = cells;
    return n * (g->w + g->gap) - g->gap + (int)(g->h * g->skew) + g->gap / 2;
}

/* Draw s right-aligned so its last cell ends at xr, in at least `cells` cells. glow = alpha
 * of the glow passes, 0 for none. */
HK void seg_text(const Seg7 *g, int xr, int y, const char *s, int cells, uint32_t on, int glow)
{
    int mask[24], dp[24], n = seg_parse(s, mask, dp, 24);
    int total = n > cells ? n : cells, pitch = g->w + g->gap, x0 = xr - total * pitch + g->gap;
    for (int i = 0; i < total; i++) seg_cell(g, x0 + i * pitch, y, 0x7F, 1, 0, C_GHOST, 255);
    for (int i = 0; i < n; i++) {
        int x = x0 + (total - n + i) * pitch;
        if (glow) {
            seg_cell(g, x, y, mask[i], dp[i], 3, on, glow / 4);
            seg_cell(g, x, y, mask[i], dp[i], 1, on, glow / 2);
        }
        seg_cell(g, x, y, mask[i], dp[i], 0, on, 255);
    }
}

#endif
