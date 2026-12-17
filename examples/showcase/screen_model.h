/*
 * screen_model.h - 3D: a servo motor (60 mm frame) drawn by the CPU with hk_3d.h. Drag the
 * model to turn the view. The shaft turns while the PLC's Y0 is ON (Y0 = M100 in the bench
 * PLC); SERVO RUN writes M100. The card on the right shows what the renderer costs.
 */

#define VP_X 32
#define VP_Y 100
#define VP_W 624
#define VP_H 422
#define RUN_X 696
#define RUN_Y 440
#define RUN_W 288
#define RUN_H 72

static Mesh m_body, m_shaft, m_key;
static float md_yaw = 0.9f, md_pitch = 0.4f, md_spin;
static int md_drag, md_lx, md_ly, md_dirty = 1, md_press, md_tris;
static long long md_t, md_log_at;
static double md_ms, md_ms_sum;  /* last frame; sum over the log window */
static double md_part[4];        /* sums over the log window: clear, raster, edges, present */
static int md_frames, md_fps, md_fps_n;
static long long md_fps_at;
static char sh_info[96];
static int sh_run_btn = -1;

static long long now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

static int model_setup(void)
{
    const float c = 43;                                   /* centre of the model along z */
    const uint32_t body = RGB(0x5A, 0x5E, 0x68), flange = RGB(0x6A, 0x6E, 0x78), cap = RGB(0x2C, 0x2E, 0x33);
    const uint32_t metal = RGB(0xC8, 0xCC, 0xD4), plug = RGB(0x30, 0x32, 0x37), key = RGB(0xA0, 0xA4, 0xAC);
    mesh_cyl(&m_body, 0, 0, 25, -3 - c, 0 - c, 40, flange);                 /* pilot */
    mesh_chamfered(&m_body, 64, 8, 0 - c, 10 - c, flange);                  /* flange */
    mesh_chamfered(&m_body, 58, 10, 10 - c, 92 - c, body);                  /* body */
    mesh_cyl(&m_body, 0, 0, 26, 92 - c, 118 - c, 40, cap);                  /* encoder cover */
    mesh_box(&m_body, v3(-9, -40, 72 - c), v3(9, -28, 88 - c), plug);        /* power connector */
    mesh_box(&m_body, v3(-7, -37, 98 - c), v3(7, -24, 110 - c), plug);       /* encoder connector */
    mesh_cyl(&m_shaft, 0, 0, 7, -32 - c, -2 - c, 24, metal);                /* shaft */
    mesh_box(&m_key, v3(-2, -9.5f, -28 - c), v3(2, -6.5f, -8 - c), key);     /* key, on top of the shaft */
    md_tris = m_body.n + m_shaft.n + m_key.n;
    if (!m_body.t || !m_shaft.t || !m_key.t) return -1;
    /* focal 760 at distance 320: the model's bounding sphere (radius about 87) fills the
     * viewport's height in any orientation; a corner may clip at the extremes */
    return r3d_viewport(VP_X, VP_Y, VP_W, VP_H, 760, 320);
}

static int model_running(int *valid)
{
    int v = 0;
    *valid = get_bit(A('Y', 0), &v);
    return *valid && v;
}

static void model_render(int run)
{
    float R[9];
    m3_yaw_pitch(R, md_yaw, md_pitch);
    /* r3d_present() would do the last two steps; they are split here to time each */
    long long t0 = now_us();
    r3d_clear();
    long long t1 = now_us();
    r3d_mesh(&m_body, R, 0, 0);
    r3d_mesh(&m_shaft, R, md_spin, 0);
    r3d_mesh(&m_key, R, md_spin, run ? C_T400 : 0);
    long long t2 = now_us();
    if (r3_aa) r3_smooth();
    long long t3 = now_us();
    present(VP_X, VP_Y, VP_W, VP_H);
    long long t4 = now_us();
    md_part[0] += (t1 - t0) / 1000.0; md_part[1] += (t2 - t1) / 1000.0;
    md_part[2] += (t3 - t2) / 1000.0; md_part[3] += (t4 - t3) / 1000.0;
    md_ms = (t4 - t0) / 1000.0;
    md_ms_sum += md_ms;
    md_frames++;
    md_fps_n++;
}

static void model_info(int force)
{
    int valid, run = model_running(&valid);
    char t[96];
    snprintf(t, sizeof t, "%d|%.0f|%d|%d|%d", md_tris, md_ms, md_fps, valid, run);
    if (!force && !strcmp(t, sh_info)) return;
    snprintf(sh_info, sizeof sh_info, "%s", t);
    restore_bg(696, 164, 288, 120);
    text(696, 168, "TRIANGLES", 2, C_S400);
    snprintf(t, sizeof t, "%d", md_tris);
    text_r(984, 168, t, 2, C_TEXT);
    text(696, 194, "LAST FRAME", 2, C_S400);
    snprintf(t, sizeof t, "%.0f MS", md_ms);
    text_r(984, 194, t, 2, C_TEXT);
    text(696, 220, "FRAME RATE", 2, C_S400);
    if (md_fps) snprintf(t, sizeof t, "%d FPS", md_fps); else snprintf(t, sizeof t, "IDLE");
    text_r(984, 220, t, 2, md_fps ? C_TEXT : C_S500);
    text(696, 246, "SHAFT Y0", 2, C_S400);
    text_r(984, 246, valid ? (run ? "กำลังหมุน" : "หยุด") : "----", 2, run ? C_T300 : C_S500);
    present(696, 164, 288, 120);
}

static void model_statics(void)
{
    card(24, 92, 640, 438, 14);
    card(680, 92, 320, 438, 14);
    text(696, 106, "SERVO MOTOR 60 MM", 2, C_TEXT);
    text(696, 128, "วาด 3 มิติด้วย CPU ไม่ใช้ GPU", 2, C_S400);
    text(696, 310, "ลากที่ตัวมอเตอร์", 2, C_S400);
    text(696, 332, "เพื่อหมุนมุมมอง", 2, C_S400);
    text(696, 376, "เพลาหมุนขณะที่", 2, C_S400);
    text(696, 398, "Y0 เป็น ON", 2, C_S400);
}

static void model_dynamic(int force)
{
    int valid, run = model_running(&valid), mv = 0, mok = get_bit(A('M', 100), &mv);
    if (force || md_dirty) { model_render(run); md_dirty = 0; }
    model_info(force);
    int b = (mok << 2) | ((mok && mv) << 1) | md_press;
    if (force || b != sh_run_btn) { bit_button(RUN_X, RUN_Y, RUN_W, RUN_H, "SERVO RUN", "M100", mok && mv, md_press, mok); sh_run_btn = b; }
}

static void md_window(long long t)     /* start a new log window at t */
{
    md_frames = 0; md_ms_sum = 0; md_log_at = t;
    memset(md_part, 0, sizeof md_part);
}

static int model_tick(void)
{
    long long t = now_ms();
    double dt = md_t ? (t - md_t) / 1000.0 : 0;
    if (dt > 0.2) dt = 0.2;
    md_t = t;
    static int was_run;
    int valid, run = model_running(&valid);
    if (run) { md_spin += (float)(dt * 2 * M_PI); md_dirty = 1; }      /* one turn a second */
    if (run != was_run) { md_dirty = 1; was_run = run; }
    int busy = md_dirty;
    if (!md_log_at) { md_window(t); md_fps_at = t; }       /* first tick on the tab */
    if (t - md_fps_at >= 1000) {                          /* frames drawn in the last second */
        md_fps = md_fps_n;
        md_fps_n = 0;
        md_fps_at = t;
    }
    model_dynamic(0);
    if (!busy) md_window(t);
    else if (t - md_log_at >= 5000) {                     /* the log: average while drawing continuously */
        if (md_frames) {
            double n = md_frames;
            printf("%s: 3d %d frames in %.1f s, %.1f ms a frame (clear %.1f, raster %.1f, edges %.1f, present %.1f), "
                   "%d triangles\n", hk_name, md_frames, (t - md_log_at) / 1000.0, md_ms_sum / n, md_part[0] / n,
                   md_part[1] / n, md_part[2] / n, md_part[3] / n, md_tris);
        }
        md_window(t);
    }
    return busy ? 16 : 50;
}

static void model_down(int x, int y)
{
    if (hit(x, y, RUN_X, RUN_Y, RUN_W, RUN_H)) {
        int v = 0, ok = get_bit(A('M', 100), &v);
        md_press = 1;
        put_value(A('M', 100), ok ? !v : 1);
        model_dynamic(0);
        return;
    }
    if (hit(x, y, VP_X, VP_Y, VP_W, VP_H)) { md_drag = 1; md_lx = x; md_ly = y; }
}

static void model_move(int x, int y)
{
    if (!md_drag) return;
    md_yaw -= (x - md_lx) * 0.008f;
    md_pitch -= (y - md_ly) * 0.008f;
    if (md_pitch > 1.3f) md_pitch = 1.3f;
    if (md_pitch < -1.3f) md_pitch = -1.3f;
    md_lx = x; md_ly = y;
    md_dirty = 1;
}

static void model_up(int x, int y)
{
    (void)x; (void)y;
    md_drag = 0;
    if (md_press) { md_press = 0; model_dynamic(0); }
}

static void model_leave(void) { md_drag = 0; md_press = 0; md_t = 0; md_fps = md_fps_n = 0; md_log_at = 0; }

static const Screen SCREEN_MODEL = {
    .tab = "3D", .setup = model_setup, .statics = model_statics, .dynamic = model_dynamic, .tick = model_tick,
    .down = model_down, .move = model_move, .up = model_up, .leave = model_leave,
};
