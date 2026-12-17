/*
 * hk_3d.h - a small software 3D renderer: triangle meshes, a perspective camera, a depth
 * buffer and Gouraud shading with two lights. These HMIs have no 3D GPU (the SoC has a 2D
 * blitter only), so every pixel is computed by the CPU; at a few hundred triangles in a
 * 620 x 420 viewport that still runs at tens of frames a second on the SK-102QS-G.
 *
 *   Mesh m = {0};
 *   mesh_box(&m, (V3){-30,-30,0}, (V3){30,30,8}, RGB(...));    build once
 *   r3d_viewport(x, y, w, h, focal, distance);                  once (allocates the depth buffer)
 *   per frame:  r3d_clear();  r3d_mesh(&m, R, spin);  ...  r3d_present();
 *
 * Space: x right, y DOWN (as on the screen), z away from the viewer. The camera sits at
 * (0, 0, -distance) looking along +z. A mesh is drawn rotated by R (row-major 3x3), after
 * an optional spin about its own z axis (a shaft turning).
 */
#ifndef HK_3D_H
#define HK_3D_H
#include "hk_gfx.h"

typedef struct { float x, y, z; } V3;
typedef struct { V3 p[3], n[3]; uint32_t c; } Tri;
typedef struct { Tri *t; int n, cap; } Mesh;

static inline V3 v3(float x, float y, float z) { V3 r = { x, y, z }; return r; }
static inline V3 v3_sub(V3 a, V3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline V3 v3_cross(V3 a, V3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static inline float v3_dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline V3 v3_norm(V3 a)
{
    float l = sqrtf(v3_dot(a, a));
    return l > 0 ? v3(a.x / l, a.y / l, a.z / l) : a;
}

/* ---- building meshes */
HK void mesh_tri(Mesh *m, V3 a, V3 b, V3 c, V3 na, V3 nb, V3 nc, uint32_t col)
{
    if (m->n == m->cap) {
        int cap = m->cap ? m->cap * 2 : 64;
        Tri *t = realloc(m->t, sizeof *t * (size_t)cap);
        if (!t) return;
        m->t = t; m->cap = cap;
    }
    Tri *t = &m->t[m->n++];
    t->p[0] = a; t->p[1] = b; t->p[2] = c;
    t->n[0] = na; t->n[1] = nb; t->n[2] = nc;
    t->c = col;
}

HK void mesh_quad(Mesh *m, V3 a, V3 b, V3 c, V3 d, V3 n, uint32_t col)   /* flat */
{
    mesh_tri(m, a, b, c, n, n, n, col);
    mesh_tri(m, a, c, d, n, n, n, col);
}

/* An axis-aligned box from lo to hi. */
HK void mesh_box(Mesh *m, V3 lo, V3 hi, uint32_t c)
{
    float x0 = lo.x, y0 = lo.y, z0 = lo.z, x1 = hi.x, y1 = hi.y, z1 = hi.z;
    mesh_quad(m, v3(x0, y0, z0), v3(x1, y0, z0), v3(x1, y1, z0), v3(x0, y1, z0), v3(0, 0, -1), c);
    mesh_quad(m, v3(x0, y0, z1), v3(x1, y0, z1), v3(x1, y1, z1), v3(x0, y1, z1), v3(0, 0, 1), c);
    mesh_quad(m, v3(x0, y0, z0), v3(x1, y0, z0), v3(x1, y0, z1), v3(x0, y0, z1), v3(0, -1, 0), c);
    mesh_quad(m, v3(x0, y1, z0), v3(x1, y1, z0), v3(x1, y1, z1), v3(x0, y1, z1), v3(0, 1, 0), c);
    mesh_quad(m, v3(x0, y0, z0), v3(x0, y1, z0), v3(x0, y1, z1), v3(x0, y0, z1), v3(-1, 0, 0), c);
    mesh_quad(m, v3(x1, y0, z0), v3(x1, y1, z0), v3(x1, y1, z1), v3(x1, y0, z1), v3(1, 0, 0), c);
}

/* A prism along z from z0 to z1 over a convex outline of n points (x, y pairs), with flat
 * sides (smooth = 0) or smooth shading around it (smooth = 1, for a cylinder), and caps. */
HK void mesh_prism(Mesh *m, const float *pt, int n, float z0, float z1, int smooth, uint32_t c)
{
    float cx = 0, cy = 0;
    for (int i = 0; i < n; i++) { cx += pt[2 * i]; cy += pt[2 * i + 1]; }
    cx /= n; cy /= n;
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        V3 a0 = v3(pt[2 * i], pt[2 * i + 1], z0), b0 = v3(pt[2 * j], pt[2 * j + 1], z0);
        V3 a1 = v3(pt[2 * i], pt[2 * i + 1], z1), b1 = v3(pt[2 * j], pt[2 * j + 1], z1);
        if (smooth) {
            V3 na = v3_norm(v3(a0.x - cx, a0.y - cy, 0)), nb = v3_norm(v3(b0.x - cx, b0.y - cy, 0));
            mesh_tri(m, a0, b0, b1, na, nb, nb, c);
            mesh_tri(m, a0, b1, a1, na, nb, na, c);
        } else {
            V3 nf = v3_norm(v3(b0.y - a0.y, -(b0.x - a0.x), 0));
            if (nf.x * (a0.x - cx) + nf.y * (a0.y - cy) < 0) nf = v3(-nf.x, -nf.y, 0);
            mesh_quad(m, a0, b0, b1, a1, nf, c);
        }
        V3 c0 = v3(cx, cy, z0), c1 = v3(cx, cy, z1);
        mesh_tri(m, c0, a0, b0, v3(0, 0, -1), v3(0, 0, -1), v3(0, 0, -1), c);
        mesh_tri(m, c1, b1, a1, v3(0, 0, 1), v3(0, 0, 1), v3(0, 0, 1), c);
    }
}

/* A cylinder of radius r along z, centred on (x, y). */
HK void mesh_cyl(Mesh *m, float x, float y, float r, float z0, float z1, int seg, uint32_t c)
{
    float pt[2 * 64];
    if (seg > 64) seg = 64;
    for (int i = 0; i < seg; i++) {
        float a = 2 * (float)M_PI * i / seg;
        pt[2 * i] = x + r * cosf(a); pt[2 * i + 1] = y + r * sinf(a);
    }
    mesh_prism(m, pt, seg, z0, z1, 1, c);
}

/* A square of side s with its corners cut by k, centred on the z axis: a servo's section. */
HK void mesh_chamfered(Mesh *m, float s, float k, float z0, float z1, uint32_t c)
{
    float h = s / 2;
    float pt[16] = { -h + k, -h,  h - k, -h,  h, -h + k,  h, h - k,
                      h - k,  h, -h + k,  h, -h, h - k, -h, -h + k };
    mesh_prism(m, pt, 8, z0, z1, 0, c);
}

/* ---- rotation helpers (row-major 3x3) */
HK void m3_yaw_pitch(float *R, float yaw, float pitch)    /* R = Rx(pitch) * Ry(yaw) */
{
    float cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch);
    R[0] = cy;       R[1] = 0;   R[2] = sy;
    R[3] = sp * sy;  R[4] = cp;  R[5] = -sp * cy;
    R[6] = -cp * sy; R[7] = sp;  R[8] = cp * cy;
}

static inline V3 m3_mul(const float *R, V3 v)
{
    return v3(R[0] * v.x + R[1] * v.y + R[2] * v.z, R[3] * v.x + R[4] * v.y + R[5] * v.z,
              R[6] * v.x + R[7] * v.y + R[8] * v.z);
}

/* ---- the renderer */
HK int r3_x, r3_y, r3_w, r3_h;
HK float r3_f, r3_d, *r3_z;            /* focal length (px), camera distance, depth buffer (1/z) */
HK long r3_tris;                       /* triangles drawn by the last frame (after culling) */
HK uint32_t *r3_row;                   /* r3_smooth's row copies, sized to the viewport */
HK int r3_bx0, r3_by0, r3_bx1, r3_by1; /* screen box the last frame's triangles touched */

/* Lights: directions TOWARDS the light. A key light from the upper left front, a weaker fill
 * from the right, and some ambient, so no face goes black. */
HK V3 r3_key = { -0.45f, -0.75f, -0.50f }, r3_fill = { 0.85f, 0.10f, -0.35f };
HK float r3_ambient = 0.20f, r3_kd = 0.78f, r3_kf = 0.28f, r3_ks = 0.35f;

HK int r3d_viewport(int x, int y, int w, int h, float focal, float distance)
{
    r3_x = x; r3_y = y; r3_w = w; r3_h = h; r3_f = focal; r3_d = distance;
    free(r3_z);
    free(r3_row);
    r3_row = NULL;
    r3_z = malloc(sizeof *r3_z * (size_t)w * h);
    r3_key = v3_norm(r3_key); r3_fill = v3_norm(r3_fill);
    return r3_z ? 0 : -1;
}

/* Clear the viewport to the screen's background and the depth buffer to "far". */
HK void r3d_clear(void)
{
    restore_bg(r3_x, r3_y, r3_w, r3_h);
    memset(r3_z, 0, sizeof *r3_z * (size_t)r3_w * r3_h);       /* 1/z = 0: infinitely far */
    r3_tris = 0;
    r3_bx0 = r3_x + r3_w; r3_by0 = r3_y + r3_h; r3_bx1 = r3_x - 1; r3_by1 = r3_y - 1;
}

typedef struct { float x, y, w, d, s; } R3v;    /* screen x, y; 1/z; diffuse; specular */

HK void r3_shade(V3 n, R3v *o)
{
    float d1 = v3_dot(n, r3_key), d2 = v3_dot(n, r3_fill);
    o->d = r3_ambient + r3_kd * (d1 > 0 ? d1 : 0) + r3_kf * (d2 > 0 ? d2 : 0);
    V3 hv = v3_norm(v3(r3_key.x, r3_key.y, r3_key.z - 1));    /* half vector, viewer along -z */
    float sh = v3_dot(n, hv);
    sh = sh > 0 ? sh : 0;
    sh *= sh; sh *= sh; sh *= sh; sh *= sh;                    /* ^16 */
    o->s = r3_ks * sh;
}

HK void r3_raster(R3v a, R3v b, R3v c, uint32_t col)
{
    float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
    if (fabsf(area) < 1e-3f) return;
    if (area < 0) { R3v t = b; b = c; c = t; area = -area; }
    int x0 = (int)floorf(fminf(a.x, fminf(b.x, c.x))), x1 = (int)ceilf(fmaxf(a.x, fmaxf(b.x, c.x)));
    int y0 = (int)floorf(fminf(a.y, fminf(b.y, c.y))), y1 = (int)ceilf(fmaxf(a.y, fmaxf(b.y, c.y)));
    if (x0 < r3_x) x0 = r3_x;
    if (y0 < r3_y) y0 = r3_y;
    if (x1 > r3_x + r3_w - 1) x1 = r3_x + r3_w - 1;
    if (y1 > r3_y + r3_h - 1) y1 = r3_y + r3_h - 1;
    if (x0 > x1 || y0 > y1) return;
    if (x0 < r3_bx0) r3_bx0 = x0;
    if (x1 > r3_bx1) r3_bx1 = x1;
    if (y0 < r3_by0) r3_by0 = y0;
    if (y1 > r3_by1) r3_by1 = y1;
    float inv = 1.0f / area;
    float cr = (float)((col >> 16) & 255), cg = (float)((col >> 8) & 255), cb = (float)(col & 255);
    /* edge functions: e0 opposite a, e1 opposite b, e2 opposite c; >= 0 inside */
    float e0dx = -(c.y - b.y), e1dx = -(a.y - c.y), e2dx = -(b.y - a.y);
    for (int y = y0; y <= y1; y++) {
        float py = (float)y, pxf = (float)x0;
        float e0 = (c.x - b.x) * (py - b.y) - (c.y - b.y) * (pxf - b.x);
        float e1 = (a.x - c.x) * (py - c.y) - (a.y - c.y) * (pxf - c.x);
        float e2 = (b.x - a.x) * (py - a.y) - (b.y - a.y) * (pxf - a.x);
        /* This row's inside span, from where each edge function crosses zero, so a long thin
         * triangle does not walk its whole bounding box. The per-pixel test below stays as the
         * exact rule; the span only skips pixels that are certainly outside. */
        int xl = x0, xr = x1;
        const float ev[3] = { e0, e1, e2 }, ed[3] = { e0dx, e1dx, e2dx };
        for (int k = 0; k < 3; k++) {
            if (ed[k] > 0) { if (ev[k] < 0) { int s = x0 + (int)(-ev[k] / ed[k]) - 1; if (s > xl) xl = s; } }
            else if (ed[k] < 0) { int s = x0 + (int)(ev[k] / -ed[k]) + 1; if (ev[k] < 0) s = x0 - 1; if (s < xr) xr = s; }
            else if (ev[k] < 0) xl = x1 + 1;
        }
        if (xl > xr) continue;
        float sk = (float)(xl - x0);
        e0 += e0dx * sk; e1 += e1dx * sk; e2 += e2dx * sk;
        float *zr = r3_z + (size_t)(y - r3_y) * r3_w - r3_x;
        uint32_t *pr = px + (size_t)y * W;
        for (int x = xl; x <= xr; x++, e0 += e0dx, e1 += e1dx, e2 += e2dx) {
            if (e0 < 0 || e1 < 0 || e2 < 0) continue;
            float l0 = e0 * inv, l1 = e1 * inv, l2 = e2 * inv;
            float w = l0 * a.w + l1 * b.w + l2 * c.w;
            if (w <= zr[x]) continue;
            zr[x] = w;
            float d = l0 * a.d + l1 * b.d + l2 * c.d, s = (l0 * a.s + l1 * b.s + l2 * c.s) * 255;
            int r = (int)(cr * d + s), g = (int)(cg * d + s), bl = (int)(cb * d + s);
            pr[x] = RGB(r > 255 ? 255 : r, g > 255 ? 255 : g, bl > 255 ? 255 : bl);
        }
    }
}

/* Draw a mesh: spin about its z axis by `spin` radians, then rotate by R. col_override != 0
 * replaces the mesh's colours (a part that lights up with its state). */
HK void r3d_mesh(const Mesh *m, const float *R, float spin, uint32_t col_override)
{
    float cs = cosf(spin), sn = sinf(spin), M[9];
    const float S[9] = { cs, -sn, 0, sn, cs, 0, 0, 0, 1 };      /* M = R * Rz(spin) */
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            M[3 * i + j] = R[3 * i] * S[j] + R[3 * i + 1] * S[3 + j] + R[3 * i + 2] * S[6 + j];
    float cx = r3_x + r3_w / 2.0f, cy = r3_y + r3_h / 2.0f;
    for (int k = 0; k < m->n; k++) {
        const Tri *t = &m->t[k];
        V3 p[3], n[3];
        for (int i = 0; i < 3; i++) { p[i] = m3_mul(M, t->p[i]); n[i] = m3_mul(M, t->n[i]); }
        /* cull: the true face normal, turned to agree with the given normals, against the
         * direction to the camera */
        V3 fn = v3_cross(v3_sub(p[1], p[0]), v3_sub(p[2], p[0]));
        V3 na = v3(n[0].x + n[1].x + n[2].x, n[0].y + n[1].y + n[2].y, n[0].z + n[1].z + n[2].z);
        if (v3_dot(fn, na) < 0) fn = v3(-fn.x, -fn.y, -fn.z);
        V3 to_cam = v3(-p[0].x, -p[0].y, -r3_d - p[0].z);
        if (v3_dot(fn, to_cam) <= 0) continue;
        R3v v[3];
        int skip = 0;
        for (int i = 0; i < 3; i++) {
            float z = p[i].z + r3_d;
            if (z < 1) { skip = 1; break; }
            v[i].w = 1.0f / z;
            v[i].x = cx + r3_f * p[i].x * v[i].w;
            v[i].y = cy + r3_f * p[i].y * v[i].w;
            r3_shade(n[i], &v[i]);
        }
        if (skip) continue;
        r3_raster(v[0], v[1], v[2], col_override ? col_override : t->c);
        r3_tris++;
    }
}

/* Soften the edges: wherever the depth buffer jumps between two neighbours (the model against
 * the background, or one part in front of another), the pixel becomes a mix of itself and its
 * four neighbours. A cheap stand-in for anti-aliasing: it reads only the box the triangles
 * touched and changes only edge pixels. Set r3_aa = 0 to see the raw raster.
 *
 * The depth test runs on the float bits as integers: 1/z is positive (or 0 for background),
 * and positive floats sort the same as their bit patterns, so a difference of R3_JUMP in the
 * bits is a relative difference of 1 to 2 percent, without a float compare per neighbour. */
HK int r3_aa = 1;
#define R3_JUMP 167772                 /* 0.02 * 2^23 in the bits = 1 to 2 % of the value */
typedef int32_t __attribute__((may_alias)) r3_bits;

static inline int r3_jump(int32_t a, int32_t b)
{
    if ((a == 0) != (b == 0)) return 1;                        /* model against background */
    int32_t d = a - b;
    return d > R3_JUMP || d < -R3_JUMP;                        /* one part in front of another */
}

HK void r3_smooth(void)
{
    int w = r3_w, h = r3_h;
    if (!r3_row) r3_row = malloc(sizeof *r3_row * (size_t)w * 3);   /* rows y-1, y, y+1 as drawn */
    if (!r3_row || h < 3 || r3_bx1 < r3_bx0) return;
    /* the touched box plus a one-pixel ring, kept to the viewport's inner pixels */
    int xa = r3_bx0 - r3_x - 1, xb = r3_bx1 - r3_x + 1, ya = r3_by0 - r3_y - 1, yb = r3_by1 - r3_y + 1;
    if (xa < 1) xa = 1;
    if (ya < 1) ya = 1;
    if (xb > w - 2) xb = w - 2;
    if (yb > h - 2) yb = h - 2;
    if (xa > xb || ya > yb) return;
    size_t cw = sizeof *px * (size_t)(xb - xa + 3);            /* columns xa-1 .. xb+1 */
    uint32_t *rows[3] = { r3_row, r3_row + w, r3_row + 2 * w };
    memcpy(rows[0] + xa - 1, px + (size_t)(r3_y + ya - 1) * W + r3_x + xa - 1, cw);
    memcpy(rows[1] + xa - 1, px + (size_t)(r3_y + ya) * W + r3_x + xa - 1, cw);
    const r3_bits *zb = (const r3_bits *)r3_z;
    for (int y = ya; y <= yb; y++) {
        memcpy(rows[2] + xa - 1, px + (size_t)(r3_y + y + 1) * W + r3_x + xa - 1, cw);
        const r3_bits *zu = zb + (size_t)(y - 1) * w, *zc = zu + w, *zd = zc + w;
        uint32_t *out = px + (size_t)(r3_y + y) * W + r3_x;
        const uint32_t *u = rows[0], *c = rows[1], *d = rows[2];
        for (int x = xa; x <= xb; x++) {
            int32_t z = zc[x];
            if ((z | zc[x + 1] | zc[x - 1] | zu[x] | zd[x]) == 0) continue;    /* all background */
            if (!r3_jump(z, zc[x + 1]) && !r3_jump(z, zc[x - 1]) && !r3_jump(z, zu[x]) && !r3_jump(z, zd[x])) continue;
            uint32_t p = c[x], l = c[x - 1], r = c[x + 1], t = u[x], b = d[x];
            unsigned rr = ((p >> 16 & 255) * 4 + (l >> 16 & 255) + (r >> 16 & 255) + (t >> 16 & 255) + (b >> 16 & 255)) >> 3;
            unsigned gg = ((p >> 8 & 255) * 4 + (l >> 8 & 255) + (r >> 8 & 255) + (t >> 8 & 255) + (b >> 8 & 255)) >> 3;
            unsigned bb = ((p & 255) * 4 + (l & 255) + (r & 255) + (t & 255) + (b & 255)) >> 3;
            out[x] = RGB(rr, gg, bb);
        }
        uint32_t *t = rows[0]; rows[0] = rows[1]; rows[1] = rows[2]; rows[2] = t;
    }
}

HK void r3d_present(void)
{
    if (r3_aa) r3_smooth();
    present(r3_x, r3_y, r3_w, r3_h);
}

#endif
