/*
 * panel.c - a settings page for the panel: brightness, dimming when idle, the key beep, and a
 * button on M100 that shows the touch which wakes the screen does not press anything.
 *
 *   M100  test lamp: the bottom button switches it (the only address this program writes)
 *
 * The settings are not stored: after a restart the page starts from 100 %, 1 minute, beep on.
 */
#define HK_SARABUN
#include "../../kit/hk.h"

static const Addr LAMP = { 'M', 100 };
static const HkBlock WATCH[] = { { 'M', 100, 1 } };

#define ROW(i) (100 + (i) * 122)        /* top of row i */
#define COL(i) (330 + (i) * 172)        /* left of column i */
#define BW 160
#define BH 96
#define BEEP_MS 30

enum { DARKER, BRIGHTER, DIM_10S, DIM_1MIN, DIM_5MIN, DIM_NEVER, BEEP_ON, BEEP_OFF, TOGGLE, NBTN };
typedef struct { int x, y, w; const char *label; } Btn;
static const Btn BTN[NBTN] = {
    [DARKER]    = { COL(0), ROW(0), BW, "ลด" },
    [BRIGHTER]  = { COL(3), ROW(0), BW, "เพิ่ม" },
    [DIM_10S]   = { COL(0), ROW(1), BW, "10 วินาที" },
    [DIM_1MIN]  = { COL(1), ROW(1), BW, "1 นาที" },
    [DIM_5MIN]  = { COL(2), ROW(1), BW, "5 นาที" },
    [DIM_NEVER] = { COL(3), ROW(1), BW, "ไม่หรี่" },
    [BEEP_ON]   = { COL(0), ROW(2), BW, "เปิด" },
    [BEEP_OFF]  = { COL(1), ROW(2), BW, "ปิด" },
    [TOGGLE]    = { COL(0), ROW(3), COL(1) + BW - COL(0), "สลับไฟ M100" },
};
static const int DIM_S[4] = { 10, 60, 300, 0 };

static int light = 100, beep = 1, press = -1, sh_light, sh_lamp, sh_link, sh_btn[NBTN];

static int on_down_at(int x, int y)
{
    for (int i = 0; i < NBTN; i++)
        if (x >= BTN[i].x && x < BTN[i].x + BTN[i].w && y >= BTN[i].y && y < BTN[i].y + BH) return i;
    return -1;
}

static int setup(void) { return plc_watch(WATCH, 1); }

static void draw(void)
{
    static const char *NAME[4] = { "ความสว่าง", "หรี่จอเมื่อไม่แตะ", "เสียงตอนกด", "ทดสอบปุ่ม" };
    bg_reset();
    ft_text(24, 50, "ตั้งค่าจอ", 34, FT_BOLD, C_TEXT);
    fill(0, 72, W, 1, C_S200);
    for (int i = 0; i < 4; i++) ft_text(24, ROW(i) + 58, NAME[i], 28, FT_REGULAR, C_S500);
    bg_capture();
    sh_light = sh_lamp = sh_link = -9;
    for (int i = 0; i < NBTN; i++) sh_btn[i] = -9;
    present_all();
}

static void draw_button(int i, int lit, int down)
{
    const Btn *b = &BTN[i];
    restore_bg(b->x, b->y, b->w, BH);
    chamfer_fill(b->x, b->y, b->w, BH, 12, down ? C_S200 : C_S100, down ? C_S200 : C_S50);
    chamfer_line(b->x, b->y, b->w, BH, 12, down || lit ? C_T400 : C_S300, 255);
    ft_text_c(b->x + b->w / 2, b->y + 58, b->label, 28, FT_BOLD, lit ? C_T300 : C_TEXT);
    present(b->x, b->y, b->w, BH);
}

static HkApp app;

static int lit(int i)                    /* teal = the setting in force */
{
    if (i >= DIM_10S && i <= DIM_NEVER) return app.dim_after_s == DIM_S[i - DIM_10S];
    if (i == BEEP_ON || i == BEEP_OFF) return beep == (i == BEEP_ON);
    return 0;
}

static int tick(void)
{
    if (light != sh_light) {
        char s[16];
        snprintf(s, sizeof s, "%d %%", light);
        restore_bg(COL(1), ROW(0), COL(2) + BW - COL(1), BH);
        ft_text_c((COL(1) + COL(2) + BW) / 2, ROW(0) + 64, s, 44, FT_BOLD, C_TEXT);
        present(COL(1), ROW(0), COL(2) + BW - COL(1), BH);
        sh_light = light;
    }

    int v = 0, lamp = get_bit(LAMP, &v) ? v : 2;
    if (lamp != sh_lamp) {
        int x = COL(2), cy = ROW(3) + BH / 2;
        restore_bg(x, ROW(3), 300, BH);
        if (lamp == 2) ring(x + 40, cy, 16, 2, C_S300);
        else if (lamp) led(x + 40, cy, 16, 30, C_T300, C_T500, C_T500, 150);
        else { disc_aa(x + 40, cy, 16, C_S100); ring(x + 40, cy, 16, 2, C_S300); }
        ft_text(x + 76, cy + 10, lamp == 2 ? "----" : lamp ? "M100 ติด" : "M100 ดับ", 28, FT_BOLD, lamp == 1 ? C_T300 : C_S500);
        present(x, ROW(3), 300, BH);
        sh_lamp = lamp;
    }

    char addr[80];
    const char *state;
    int lvl;
    plc_link(addr, sizeof addr, 1, &state, &lvl);
    if (lvl != sh_link) {
        restore_bg(560, 10, 464, 56);
        ft_text_r(1000, 46, state, 22, FT_BOLD, lvl == 2 ? C_T300 : C_TEXT);
        ft_text_r(1000 - ft_width(state, 22, FT_BOLD) - 18, 46, addr, 22, FT_REGULAR, C_S400);
        present(560, 10, 464, 56);
        sh_link = lvl;
    }

    for (int i = 0; i < NBTN; i++) {
        int k = lit(i) | (press == i) << 1;
        if (k != sh_btn[i]) { draw_button(i, k & 1, press == i); sh_btn[i] = k; }
    }
    return 50;
}

static void on_down(int x, int y)
{
    press = on_down_at(x, y);
    if (press >= 0 && beep) panel_beep(BEEP_MS);
}

static void on_up(int x, int y)
{
    int i = press, v = 0;
    press = -1;
    if (i < 0 || on_down_at(x, y) != i) return;
    if (i == DARKER || i == BRIGHTER) {
        light = (int)clampd(light + (i == DARKER ? -10 : 10), 10, 100);
        panel_light(light);
    } else if (i >= DIM_10S && i <= DIM_NEVER) app.dim_after_s = DIM_S[i - DIM_10S];
    else if (i == BEEP_ON || i == BEEP_OFF) beep = i == BEEP_ON;
    else put_value(LAMP, get_bit(LAMP, &v) ? !v : 1);
}

static HkApp app = {
    .name = "panel", .w = 1024, .h = 600, .setup = setup, .draw = draw, .tick = tick,
    .touch = { on_down, NULL, on_up },
    .light = 100, .dim_after_s = 60, .dim_to = 10,
};
int main(int argc, char **argv) { return hk_main(argc, argv, &app); }
