/*
 * hk_gfx.h - the framebuffer, a back buffer, and anti-aliased drawing.
 *
 * Every draw call writes into the back buffer `px` (W x H, one uint32 per pixel, 0xAARRGGBB).
 * present(x, y, w, h) copies one rectangle of it to /dev/fb0, so the panel never shows a
 * half-drawn control: draw a region completely, then present that region.
 *
 * Two full-screen images sit behind the drawing:
 *   pageimg  the empty page (flat steel, a vignette, the faint hex grid); built once
 *   bgimg    the page plus the current screen's static parts (labels, panels, pipe casings,
 *            gauge dials). bg_reset() starts it from pageimg, the app draws its static
 *            parts, bg_capture() stores them. restore_bg(rect) then clears a dynamic part
 *            back to its static background before it is redrawn.
 *
 * Coordinates are pixels with (0, 0) top-left; an integer coordinate is a pixel centre.
 * Angles are radians, clockwise from 3 o'clock (y grows downwards).
 */
#ifndef HK_GFX_H
#define HK_GFX_H
#include "hk_base.h"

#define FB_DEV "/dev/fb0"

HK uint32_t *fbmem;     /* the screen: an mmap of /dev/fb0 */
HK uint32_t *px;        /* the back buffer: every draw call lands here */
HK uint32_t *pageimg;   /* the empty page */
HK uint32_t *bgimg;     /* the page + the current screen's static parts */
HK int W, H, STRIDE;    /* visible size; STRIDE = /dev/fb0 pixels per line */

/* Map /dev/fb0. These units report 32 bpp stored as bytes B, G, R, A. */
HK int fb_open(void)
{
    int fd = open(FB_DEV, O_RDWR);
    if (fd < 0) { perror("open " FB_DEV); return -1; }
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    if (ioctl(fd, FBIOGET_FSCREENINFO, &f) < 0 || ioctl(fd, FBIOGET_VSCREENINFO, &v) < 0) {
        perror("ioctl FBIOGET"); close(fd); return -1;
    }
    if (v.bits_per_pixel != 32) {
        fprintf(stderr, "%s: expected 32 bpp, got %u (see docs/graphics.md)\n", hk_name, v.bits_per_pixel);
        close(fd); return -1;
    }
    size_t len = f.smem_len ? f.smem_len : (size_t)f.line_length * v.yres_virtual;
    unsigned char *base = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (base == MAP_FAILED) { perror("mmap"); close(fd); return -1; }
    W = (int)v.xres; H = (int)v.yres; STRIDE = (int)(f.line_length / 4);
    fbmem = (uint32_t *)(base + (size_t)v.yoffset * f.line_length + (size_t)v.xoffset * 4);
    return fd;
}

HK int clip(int *x, int *y, int *w, int *h)
{
    if (*x < 0) { *w += *x; *x = 0; }
    if (*y < 0) { *h += *y; *y = 0; }
    if (*x + *w > W) *w = W - *x;
    if (*y + *h > H) *h = H - *y;
    return *w > 0 && *h > 0;
}

/* While set, present() copies nothing: set it while a whole screen is rebuilt, then clear it
 * and present_all(), so the panel changes in one step instead of widget by widget. */
HK int present_hold;

/* Copy a rectangle of the back buffer to the screen. */
HK void present(int x, int y, int w, int h)
{
    if (present_hold || !clip(&x, &y, &w, &h)) return;
    for (int j = 0; j < h; j++)
        memcpy(fbmem + (size_t)(y + j) * STRIDE + x, px + (size_t)(y + j) * W + x, (size_t)w * 4);
}
HK void present_all(void) { present(0, 0, W, H); }

/* Copy a rectangle of a full-screen image into the back buffer. */
HK void restore_from(const uint32_t *src, int x, int y, int w, int h)
{
    if (!clip(&x, &y, &w, &h)) return;
    for (int j = 0; j < h; j++)
        memcpy(px + (size_t)(y + j) * W + x, src + (size_t)(y + j) * W + x, (size_t)w * 4);
}
HK void restore_bg(int x, int y, int w, int h) { restore_from(bgimg, x, y, w, h); }
HK void bg_reset(void) { memcpy(px, pageimg, (size_t)W * H * 4); }
HK void bg_capture(void) { memcpy(bgimg, px, (size_t)W * H * 4); }

HK void fill(int x, int y, int w, int h, uint32_t c)
{
    if (!clip(&x, &y, &w, &h)) return;
    for (int j = 0; j < h; j++) {
        uint32_t *p = px + (size_t)(y + j) * W + x;
        for (int i = 0; i < w; i++) p[i] = c;
    }
}

HK void frame(int x, int y, int w, int h, int t, uint32_t c)
{
    fill(x, y, w, t, c); fill(x, y + h - t, w, t, c);
    fill(x, y, t, h, c); fill(x + w - t, y, t, h, c);
}

/* c laid over d with coverage a (0..255). */
HK uint32_t mix(uint32_t d, uint32_t c, int a)
{
    int r = (int)((d >> 16) & 255), g = (int)((d >> 8) & 255), b = (int)(d & 255);
    r += ((int)((c >> 16) & 255) - r) * a / 255;
    g += ((int)((c >> 8) & 255) - g) * a / 255;
    b += ((int)(c & 255) - b) * a / 255;
    return RGB(r, g, b);
}

HK void blend_span(int x, int y, int w, uint32_t c, int a)
{
    if (a <= 0 || y < 0 || y >= H) return;
    if (a > 255) a = 255;
    if (x < 0) { w += x; x = 0; }
    if (x + w > W) w = W - x;
    uint32_t *p = px + (size_t)y * W + x;
    for (int i = 0; i < w; i++) p[i] = a == 255 ? c : mix(p[i], c, a);
}
HK void blend_px(int x, int y, uint32_t c, int a)
{
    if (a <= 0 || x < 0 || y < 0 || x >= W || y >= H) return;
    uint32_t *p = px + (size_t)y * W + x;
    *p = a >= 255 ? c : mix(*p, c, a);
}

/* Coverage (0..1) to alpha (0..255) at opacity a. */
static inline int cov_a(double cov, int a) { return cov >= 1 ? a : (int)(cov * a); }

/* An anti-aliased disc; and a ring of thickness t centred on radius r. */
HK void disc_aa(double cx, double cy, double r, uint32_t c)
{
    int R = (int)r + 2;
    for (int y = (int)cy - R; y <= (int)cy + R; y++)
        for (int x = (int)cx - R; x <= (int)cx + R; x++) {
            double cov = r + 0.5 - hypot(x - cx, y - cy);
            if (cov > 0) blend_px(x, y, c, cov_a(cov, 255));
        }
}

HK void ring(double cx, double cy, double r, double t, uint32_t c)
{
    int R = (int)(r + t) + 2;
    for (int y = (int)cy - R; y <= (int)cy + R; y++)
        for (int x = (int)cx - R; x <= (int)cx + R; x++) {
            double cov = t / 2 + 0.5 - fabs(hypot(x - cx, y - cy) - r);
            if (cov > 0) blend_px(x, y, c, cov_a(cov, 255));
        }
}

/* A lit LED: a disc of radius r shading from `core` at the centre to `rim`, with a halo of
 * `halo` out to radius rg. Draw it only while the bit is ON: the halo is the light. */
HK void led(int cx, int cy, int r, int rg, uint32_t core, uint32_t rim, uint32_t halo, int halo_a)
{
    for (int dy = -rg; dy <= rg; dy++)
        for (int dx = -rg; dx <= rg; dx++) {
            double d = sqrt((double)(dx * dx + dy * dy));
            if (d >= rg) continue;
            if (d > r - 0.5) {
                double f = 1 - (d - r) / (rg - r);
                if (f > 1) f = 1;
                blend_px(cx + dx, cy + dy, halo, (int)(halo_a * f * f));
            }
            double cov = r + 0.5 - d;
            if (cov > 0) blend_px(cx + dx, cy + dy, mix(core, rim, (int)(255 * d / r > 255 ? 255 : 255 * d / r)),
                                  cov_a(cov, 255));
        }
}

/* An anti-aliased line of width t with round ends (a capsule), opacity a. Joined capsules
 * make round elbows, which is how pipes get their bends. */
HK void line_aa(double x0, double y0, double x1, double y1, double t, uint32_t c, int a)
{
    double r = t / 2, dx = x1 - x0, dy = y1 - y0, L2 = dx * dx + dy * dy;
    int xa = (int)floor(fmin(x0, x1) - r - 1), xb = (int)ceil(fmax(x0, x1) + r + 1);
    int ya = (int)floor(fmin(y0, y1) - r - 1), yb = (int)ceil(fmax(y0, y1) + r + 1);
    if (xa < 0) xa = 0;
    if (ya < 0) ya = 0;
    if (xb > W - 1) xb = W - 1;
    if (yb > H - 1) yb = H - 1;
    for (int y = ya; y <= yb; y++)
        for (int x = xa; x <= xb; x++) {
            double qx = x - x0, qy = y - y0;
            double u = L2 > 0 ? (qx * dx + qy * dy) / L2 : 0;
            if (u < 0) u = 0; else if (u > 1) u = 1;
            double cov = r + 0.5 - hypot(qx - u * dx, qy - u * dy);
            if (cov > 0) blend_px(x, y, c, cov_a(cov, a));
        }
}

/* An anti-aliased arc of thickness t centred on radius r, from angle a0 to a1 (a1 > a0,
 * clockwise), with square ends; opacity a. */
HK void arc_aa(double cx, double cy, double r, double t, double a0, double a1, uint32_t c, int a)
{
    if (a1 <= a0) return;
    int R = (int)ceil(r + t / 2 + 1);
    for (int y = (int)cy - R; y <= (int)cy + R; y++)
        for (int x = (int)cx - R; x <= (int)cx + R; x++) {
            double dx = x - cx, dy = y - cy, d = hypot(dx, dy);
            double cr = t / 2 + 0.5 - fabs(d - r);
            if (cr <= 0) continue;
            double ang = atan2(dy, dx);
            while (ang < a0) ang += 2 * M_PI;
            while (ang >= a0 + 2 * M_PI) ang -= 2 * M_PI;
            double ca = ang <= a1 ? 0.5 + fmin(ang - a0, a1 - ang) * d     /* px inside the ends */
                                  : 0.5 - fmin(ang - a1, a0 + 2 * M_PI - ang) * d;
            if (ca <= 0) continue;
            blend_px(x, y, c, cov_a(fmin(cr, 1) * fmin(ca, 1), a));
        }
}

/* A filled convex polygon of n points (x0, y0, x1, y1, ...; either winding; n <= 16),
 * anti-aliased, opacity a. */
HK void convex_aa(const double *p, int n, uint32_t c, int a)
{
    if (n < 3 || n > 16) return;
    double xa = 1e9, xb = -1e9, ya = 1e9, yb = -1e9, area = 0;
    double ex[16], ey[16], el[16];
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        xa = fmin(xa, p[2 * i]); xb = fmax(xb, p[2 * i]);
        ya = fmin(ya, p[2 * i + 1]); yb = fmax(yb, p[2 * i + 1]);
        area += p[2 * i] * p[2 * j + 1] - p[2 * j] * p[2 * i + 1];
        ex[i] = p[2 * j] - p[2 * i]; ey[i] = p[2 * j + 1] - p[2 * i + 1];
        el[i] = hypot(ex[i], ey[i]);
        if (el[i] == 0) el[i] = 1;
    }
    double sg = area > 0 ? 1 : -1;
    for (int y = (int)floor(ya) - 1; y <= (int)ceil(yb) + 1; y++)
        for (int x = (int)floor(xa) - 1; x <= (int)ceil(xb) + 1; x++) {
            double cov = 1;
            for (int i = 0; i < n && cov > 0; i++) {
                double d = sg * (ex[i] * (y - p[2 * i + 1]) - ey[i] * (x - p[2 * i])) / el[i];
                cov = fmin(cov, d + 0.5);
            }
            if (cov > 0) blend_px(x, y, c, cov_a(cov, a));
        }
}

/* A rounded rectangle, anti-aliased, filled with a top-to-bottom gradient; only rows from
 * y_from down are drawn (a tank's liquid is the vessel shape below its surface). */
HK void rrect_fill(int x, int y, int w, int h, int rr, uint32_t top, uint32_t bottom, int y_from)
{
    if (rr * 2 > w) rr = w / 2;
    if (rr * 2 > h) rr = h / 2;
    for (int j = y_from > y ? y_from - y : 0; j < h; j++) {
        uint32_t c = h > 1 ? mix(top, bottom, j * 255 / (h - 1)) : top;
        double cy = j < rr ? rr - 0.5 : j > h - 1 - rr ? h - rr - 0.5 : -1;
        for (int i = 0; i < w; i++) {
            double cov = 1;
            double cx = i < rr ? rr - 0.5 : i > w - 1 - rr ? w - rr - 0.5 : -1;
            if (cx >= 0 && cy >= 0) cov = rr + 0.5 - hypot(i - cx, j - cy);
            if (cov > 0) blend_px(x + i, y + j, c, cov_a(cov, 255));
        }
    }
}

/* The outline of the same rounded rectangle, thickness t. */
HK void rrect_line(int x, int y, int w, int h, int rr, double t, uint32_t c)
{
    if (rr * 2 > w) rr = w / 2;
    if (rr * 2 > h) rr = h / 2;
    /* the same geometry as rrect_fill: pixel edges at x - 0.5 and x + w - 0.5 */
    double r = rr - t / 2, l = x - 0.5, tp = y - 0.5, rt = x + w - 0.5, bt = y + h - 0.5;
    arc_aa(l + rr, tp + rr, r, t, M_PI, 1.5 * M_PI, c, 255);
    arc_aa(rt - rr, tp + rr, r, t, 1.5 * M_PI, 2 * M_PI, c, 255);
    arc_aa(rt - rr, bt - rr, r, t, 0, 0.5 * M_PI, c, 255);
    arc_aa(l + rr, bt - rr, r, t, 0.5 * M_PI, M_PI, c, 255);
    double o = t / 2;
    line_aa(l + rr, tp + o, rt - rr, tp + o, t, c, 255);
    line_aa(l + rr, bt - o, rt - rr, bt - o, t, c, 255);
    line_aa(l + o, tp + rr, l + o, bt - rr, t, c, 255);
    line_aa(rt - o, tp + rr, rt - o, bt - rr, t, c, 255);
}

/* Panels have their top-left and bottom-right corners cut at 45 degrees. Inset of the left
 * and the right edge on row j of a panel h rows high. */
static inline int cut_l(int j, int cut) { return j < cut ? cut - j : 0; }
static inline int cut_r(int j, int h, int cut) { return j > h - 1 - cut ? j - (h - 1 - cut) : 0; }

HK void chamfer_fill(int x, int y, int w, int h, int cut, uint32_t top, uint32_t bottom)
{
    for (int j = 0; j < h; j++) {
        int l = cut_l(j, cut), r = cut_r(j, h, cut);
        blend_span(x + l, y + j, w - l - r, h > 1 ? mix(top, bottom, j * 255 / (h - 1)) : top, 255);
    }
}

HK void chamfer_line(int x, int y, int w, int h, int cut, uint32_t c, int a)
{
    for (int j = 0; j < h; j++) {
        int l = cut_l(j, cut), r = cut_r(j, h, cut);
        if (j == 0 || j == h - 1) { blend_span(x + l, y + j, w - l - r, c, a); continue; }
        blend_px(x + l, y + j, c, a);
        blend_px(x + w - 1 - r, y + j, c, a);
    }
}

/* A soft glow outside a chamfered outline: n rings fading outwards from alpha a. */
HK void chamfer_glow(int x, int y, int w, int h, int cut, uint32_t c, int a, int n)
{
    for (int k = n; k >= 1; k--) {
        int f = n + 1 - k;
        chamfer_line(x - k, y - k, w + 2 * k, h + 2 * k, cut + k / 2, c, a * f * f / ((n + 1) * (n + 1)));
    }
}

/* A card: the standard panel (cut corners, steel gradient, 1 px edge). */
HK void card(int x, int y, int w, int h, int cut)
{
    chamfer_fill(x, y, w, h, cut, C_S50, C_S50);
    chamfer_line(x, y, w, h, cut, C_S200, 255);
}

/* Corner brackets: the mark of a field that can be edited. */
HK void corners(int x, int y, int w, int h, int len, uint32_t c)
{
    fill(x, y, len, 2, c);                   fill(x, y, 2, len, c);
    fill(x + w - len, y, len, 2, c);         fill(x + w - 2, y, 2, len, c);
    fill(x, y + h - 2, len, 2, c);           fill(x, y + h - len, 2, len, c);
    fill(x + w - len, y + h - 2, len, 2, c); fill(x + w - 2, y + h - len, 2, len, c);
}

/* ---- images compiled into the program: tools/png-to-c.ps1 turns a PNG into a header holding
 * one of these. Pixels are 0xAARRGGBB with straight alpha. */
typedef struct { int w, h; const uint32_t *px; } HkImage;

/* The image with its top-left corner at (x, y), blended by its alpha. */
HK void image(int x, int y, const HkImage *im)
{
    for (int j = 0; j < im->h; j++)
        for (int i = 0; i < im->w; i++) {
            uint32_t p = im->px[(size_t)j * im->w + i];
            if (p >> 24) blend_px(x + i, y + j, p | 0xFF000000u, (int)(p >> 24));
        }
}

/* ---- the page: flat steel, a little darker at the corners, under a faint teal hex grid
 * (the website's hero bands). */
HK void hk_splat(uint8_t *m, int x, int y, double v)
{
    if (x < 0 || y < 0 || x >= W || y >= H) return;
    int a = (int)(v * 255);
    if (a > m[(size_t)y * W + x]) m[(size_t)y * W + x] = (uint8_t)a;
}

HK void hk_soft_line(uint8_t *m, double x0, double y0, double x1, double y1)
{
    double dx = x1 - x0, dy = y1 - y0;
    int n = (int)(fmax(fabs(dx), fabs(dy)) * 2) + 1;
    for (int i = 0; i <= n; i++) {
        double x = x0 + dx * i / n, y = y0 + dy * i / n;
        int xi = (int)floor(x), yi = (int)floor(y);
        double fx = x - xi, fy = y - yi;
        hk_splat(m, xi, yi, (1 - fx) * (1 - fy));
        hk_splat(m, xi + 1, yi, fx * (1 - fy));
        hk_splat(m, xi, yi + 1, (1 - fx) * fy);
        hk_splat(m, xi + 1, yi + 1, fx * fy);
    }
}

HK void hk_page_build(void)
{
    uint8_t *m = calloc((size_t)W * H, 1);
    const double R = 30.0, s3 = sqrt(3.0);
    if (m)
        for (int i = -1; i * 1.5 * R < W + 2 * R; i++)
            for (int j = -1; j * s3 * R < H + 2 * R; j++) {
                double cx = i * 1.5 * R, cy = j * s3 * R + ((i & 1) ? s3 * R / 2 : 0);
                for (int k = 0; k < 6; k++) {
                    double a0 = k * M_PI / 3, a1 = (k + 1) * M_PI / 3;
                    hk_soft_line(m, cx + R * cos(a0), cy + R * sin(a0), cx + R * cos(a1), cy + R * sin(a1));
                }
            }
    uint32_t pc = C_PAGE;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            double nx = (x - W / 2.0) / (W / 2.0), ny = (y - H / 2.0) / (H / 2.0);
            double v = 1.0 - 0.14 * (nx * nx + ny * ny);
            uint32_t base = RGB((int)(((pc >> 16) & 255) * v), (int)(((pc >> 8) & 255) * v), (int)((pc & 255) * v));
            int a = m ? m[(size_t)y * W + x] * 20 / 255 : 0;
            pageimg[(size_t)y * W + x] = a ? mix(base, C_T500, a) : base;
        }
    free(m);
}

/* After fb_open(): allocate the back buffer and the two images, build the page. */
HK int gfx_init(void)
{
    size_t n = (size_t)W * H * 4;
    px = malloc(n); pageimg = malloc(n); bgimg = malloc(n);
    if (!px || !pageimg || !bgimg) { fprintf(stderr, "%s: out of memory\n", hk_name); return -1; }
    hk_page_build();
    memcpy(px, pageimg, n);
    memcpy(bgimg, pageimg, n);
    return 0;
}

#endif
