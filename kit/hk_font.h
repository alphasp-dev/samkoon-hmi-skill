/*
 * hk_font.h - TrueType text: Sarabun, Latin and Thai, anti-aliased, from UTF-8 strings.
 *
 *   ft_text(x, baseline, "ถัง TK-101", px, FT_REGULAR, colour)   draws, returns the width
 *   ft_text_c(cx, ...) / ft_text_r(rx, ...)                      centred on cx / ending at rx
 *   ft_width("ถัง TK-101", px, FT_BOLD)                          the width, nothing drawn
 *
 * px is the em size. Sarabun's capitals are 0.70 px tall and its Thai consonants about
 * 0.50-0.55 px; vowels and tone marks above reach 1.07 px over the baseline, tails and lower
 * vowels 0.23 px under it. Leave that room above and below a Thai line.
 *
 * With HK_SARABUN defined before "hk.h" is included, the bitmap-font calls text(), tw(),
 * text_c() and text_r() draw with this font too, keeping their geometry: y is the top of the
 * capitals, which are 7 * s pixels tall (px = 10 * s), and scale 3 and up is bold.
 *
 * How it works: stb_truetype (third_party/, public domain) draws each glyph the first time it
 * is used, at a quarter-pixel horizontal phase, and keeps it in a cache, so the first frame
 * that shows a string costs more than later ones. Light text on the dark page gets a little
 * extra coverage, or thin strokes look grey.
 * Thai needs shaping (tone marks move up or left over some consonants, ญ and ฐ lose their tail
 * above a lower vowel) and the unit has no shaper: tools/font/make-font.mjs shaped every
 * consonant with every vowel / tone combination using HarfBuzz, on the PC, and the generated
 * header stores where each mark goes. Anything outside that table (a mark after a vowel or a
 * Latin letter, an unusual order) is drawn mark by mark at the font's default position.
 */
#ifndef HK_FONT_H
#define HK_FONT_H
#include "hk_gfx.h"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_assert(x) ((void)0)
#include "third_party/stb_truetype.h"
#pragma GCC diagnostic pop

typedef struct { short upem, cap, xh, asc, desc; } HkFontMetrics;
typedef struct { short gid, x, y; } HkThaiMark;                  /* x: from the base's advance */
typedef struct { short base, adv; unsigned char n; HkThaiMark m[2]; } HkThaiPat;
typedef struct {
    const unsigned char *ttf;
    const HkFontMetrics *fm;
    const HkThaiPat *pat;                  /* the distinct shaping results */
    const uint16_t (*cell)[75];            /* [consonant - U+0E01][mark sequence] = pat index + 1 */
} HkFontData;

#include "fonts/sarabun_regular.h"
#include "fonts/sarabun_bold.h"

enum { FT_REGULAR = 0, FT_BOLD = 1 };

HK const HkFontData *const FT_DATA[2] = { &HK_FONT_SARABUN_REGULAR, &HK_FONT_SARABUN_BOLD };
HK stbtt_fontinfo ft_info[2];
HK int ft_ready[2];

HK stbtt_fontinfo *ft_font(int wt)
{
    if (!ft_ready[wt]) {
        if (!stbtt_InitFont(&ft_info[wt], FT_DATA[wt]->ttf, 0)) return NULL;
        ft_ready[wt] = 1;
    }
    return &ft_info[wt];
}

/* ---- the glyph cache: key = weight, phase, px, glyph */
typedef struct { uint32_t key; short w, h, xo, yo; uint8_t *bm; } HkGlyph;
#define FT_CACHE 2048                      /* a power of two; flushed when 3/4 full */
HK HkGlyph ft_cache[FT_CACHE];
HK int ft_cached;

HK const HkGlyph *ft_glyph(int wt, int px, int gid, int phase)
{
    uint32_t key = 0x80000000u | (uint32_t)wt << 30 | (uint32_t)(phase & 3) << 28
                 | (uint32_t)(px & 255) << 20 | (uint32_t)(gid & 0xFFFFF);
    uint32_t h = (key * 2654435761u) >> 21;
    for (;; h = (h + 1) & (FT_CACHE - 1)) {
        if (ft_cache[h].key == key) return &ft_cache[h];
        if (!ft_cache[h].key) break;
    }
    if (ft_cached >= FT_CACHE * 3 / 4) {
        for (int i = 0; i < FT_CACHE; i++) free(ft_cache[i].bm);
        memset(ft_cache, 0, sizeof ft_cache);
        ft_cached = 0;
        h = (key * 2654435761u) >> 21;
    }
    HkGlyph *g = &ft_cache[h];
    stbtt_fontinfo *f = ft_font(wt);
    float sc = stbtt_ScaleForMappingEmToPixels(f, (float)px), sx = (float)(phase & 3) * 0.25f;
    int x0, y0, x1, y1;
    stbtt_GetGlyphBitmapBoxSubpixel(f, gid, sc, sc, sx, 0, &x0, &y0, &x1, &y1);
    g->key = key; g->xo = (short)x0; g->yo = (short)y0; g->w = (short)(x1 - x0); g->h = (short)(y1 - y0); g->bm = NULL;
    if (g->w > 0 && g->h > 0 && (g->bm = malloc((size_t)g->w * g->h)) != NULL)
        stbtt_MakeGlyphBitmapSubpixel(f, g->bm, g->w, g->h, g->w, sc, sc, sx, 0, gid);
    else
        g->w = g->h = 0;
    ft_cached++;
    return g;
}

/* Coverage to alpha: as is for dark text, lifted for light text on the dark page. */
HK uint8_t ft_lut_dark[256], ft_lut_light[256];
HK const uint8_t *ft_lut(uint32_t c)
{
    if (!ft_lut_light[255])
        for (int i = 0; i < 256; i++) {
            ft_lut_dark[i] = (uint8_t)i;
            ft_lut_light[i] = (uint8_t)(255.0 * pow(i / 255.0, 1 / 1.4) + 0.5);
        }
    int lum = (int)(((c >> 16) & 255) * 299 + ((c >> 8) & 255) * 587 + (c & 255) * 114) / 1000;
    return lum > 100 ? ft_lut_light : ft_lut_dark;
}

/* Glyph gid with its origin at (x, baseline y); x may be fractional. */
HK void ft_glyph_at(int wt, int px, int gid, double x, int y, uint32_t c, const uint8_t *lut)
{
    int ix = (int)floor(x), phase = (int)((x - ix) * 4) & 3;
    const HkGlyph *g = ft_glyph(wt, px, gid, phase);
    for (int j = 0; j < g->h; j++) {
        int yy = y + g->yo + j;
        if (yy < 0 || yy >= H) continue;
        const uint8_t *row = g->bm + (size_t)j * g->w;
        for (int i = 0; i < g->w; i++)
            if (row[i]) blend_px(ix + g->xo + i, yy, c, lut[row[i]]);
    }
}

/* ---- UTF-8 and Thai clusters */
HK uint32_t ft_utf8(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    uint32_t c = *p++;
    int n = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
    if (n < 0) { *s = (const char *)p; return 0xFFFD; }
    c &= n ? 0x3F >> n : 0x7F;
    for (int i = 0; i < n; i++, p++) {
        if ((*p & 0xC0) != 0x80) { *s = (const char *)p; return 0xFFFD; }
        c = c << 6 | (*p & 0x3F);
    }
    *s = (const char *)p;
    return c;
}

/* Thai characters that sit on the consonant before them (SARA AM included). */
static inline int ft_thai_mark(uint32_t c) { return c == 0x0E31 || (c >= 0x0E33 && c <= 0x0E3A) || (c >= 0x0E47 && c <= 0x0E4E); }

/* Column of a mark sequence in the generated table (the order make-font.mjs uses), or -1:
 * an upper or lower vowel then a tone / thanthakhat / nikhahit (mid * 7 + top), or a tone
 * then SARA AM (70 + tone). */
HK int ft_thai_seq(const uint32_t *m, int n)
{
    static const uint16_t MID[10] = { 0, 0x0E31, 0x0E34, 0x0E35, 0x0E36, 0x0E37, 0x0E47, 0x0E38, 0x0E39, 0x0E3A };
    static const uint16_t TOP[7]  = { 0, 0x0E48, 0x0E49, 0x0E4A, 0x0E4B, 0x0E4C, 0x0E4D };
    int mid = 0, top = 0, am = 0;
    for (int i = 0; i < n; i++) {
        int k, hit = 0;
        if (am) return -1;
        if (m[i] == 0x0E33) { if (mid || top > 4) return -1; am = 1; continue; }
        for (k = 1; k < 10 && !hit; k++) if (m[i] == MID[k]) { if (mid || top) return -1; mid = k; hit = 1; }
        for (k = 1; k < 7 && !hit; k++) if (m[i] == TOP[k]) { if (top) return -1; top = k; hit = 1; }
        if (!hit) return -1;
    }
    return am ? 70 + top : mid * 7 + top;
}

/* Lays s out from x on baseline y, drawing it when draw is set; returns the width in pixels. */
HK int ft_run(int x, int y, const char *s, int px, int wt, uint32_t c, int draw)
{
    wt = wt ? FT_BOLD : FT_REGULAR;
    stbtt_fontinfo *f = s && px > 0 ? ft_font(wt) : NULL;
    if (!f) return 0;
    const HkFontData *d = FT_DATA[wt];
    const uint8_t *lut = ft_lut(c);
    double sc = stbtt_ScaleForMappingEmToPixels(f, (float)px), pen = 0;   /* pen in font units */
    int prev = 0;
    while (*s) {
        uint32_t cp = ft_utf8(&s), mk[4];
        if (cp == '\n' || cp == '\r') continue;
        const char *t = s;
        int n = 0;
        while (*t && n < 4) {
            const char *u = t;
            uint32_t m = ft_utf8(&u);
            if (!ft_thai_mark(m)) break;
            mk[n++] = m; t = u;
        }
        int gid = stbtt_FindGlyphIndex(f, (int)cp), adv, lsb;
        if (prev && gid) pen += stbtt_GetGlyphKernAdvance(f, prev, gid);
        stbtt_GetGlyphHMetrics(f, gid, &adv, &lsb);
        const HkThaiPat *p = NULL;
        if (cp >= 0x0E01 && cp <= 0x0E2E && n) {
            int q = ft_thai_seq(mk, n), k = q > 0 ? d->cell[cp - 0x0E01][q] : 0;
            if (k) p = &d->pat[k - 1];
        }
        if (draw) ft_glyph_at(wt, px, p && p->base >= 0 ? p->base : gid, x + pen * sc, y, c, lut);
        if (p) {
            for (int i = 0; draw && i < p->n; i++)
                ft_glyph_at(wt, px, p->m[i].gid, x + (pen + adv + p->m[i].x) * sc,
                            y - (int)lround(p->m[i].y * sc), c, lut);
            pen += adv + p->adv;
            s = t;                     /* the marks are drawn; otherwise each comes round as its own glyph */
        } else {
            pen += adv;
        }
        prev = gid;
    }
    return (int)ceil(pen * sc);
}

HK int ft_text(int x, int y, const char *s, int px, int wt, uint32_t c) { return ft_run(x, y, s, px, wt, c, 1); }
HK int ft_width(const char *s, int px, int wt) { return ft_run(0, 0, s, px, wt, 0, 0); }
HK void ft_text_c(int cx, int y, const char *s, int px, int wt, uint32_t c) { ft_text(cx - ft_width(s, px, wt) / 2, y, s, px, wt, c); }
HK void ft_text_r(int rx, int y, const char *s, int px, int wt, uint32_t c) { ft_text(rx - ft_width(s, px, wt), y, s, px, wt, c); }

#endif
