/*
 * light.c - one page for the three-colour signal program of the PLC / HMI course, on a Samkoon
 * FAs PLC (green -> yellow -> red, then wait for a button), with the AUTO / Manual mode buttons.
 *
 *   Y0 Y1 Y2  green, yellow, red lamp (read)
 *   D200      step (read): 0 standby, 1 green, 2 yellow, 3 red, waiting for the button
 *   D7503     cycles counted by the PLC (read)
 *   M100      mode: AUTO writes 1, Manual writes 0 (the only address this program writes)
 *
 * The lamps follow Y0..Y2 as the PLC reports them; the page never times them itself.
 * A value the PLC did not answer is shown as ----, and the lamps as empty rings, never as off.
 */
#define HK_SARABUN
#include "../../kit/hk.h"

static const Addr MODE = { 'M', 100 };
static const HkBlock WATCH[] = { { 'Y', 0, 3 }, { 'M', 100, 1 }, { 'D', 200, 1 }, { 'D', 7503, 1 } };
#define STEP 200
#define COUNT 7503

typedef struct { int cy, y; uint32_t core, rim, dim; } Lamp;   /* y = the Y output it shows */
static const Lamp LAMP[3] = {
    { 176, 2, RGB(0xFE, 0xCA, 0xCA), RGB(0xEF, 0x44, 0x44), RGB(0x3A, 0x18, 0x18) },  /* red, top */
    { 320, 1, RGB(0xFE, 0xF0, 0x8A), RGB(0xEA, 0xB3, 0x08), RGB(0x36, 0x2C, 0x0E) },  /* yellow */
    { 464, 0, RGB(0xBB, 0xF7, 0xD0), RGB(0x22, 0xC5, 0x5E), RGB(0x13, 0x30, 0x1E) },  /* green, bottom */
};
#define LX 210
#define LR 54

typedef struct { int x, y, w, h; const char *label; int value; } Btn;
static const Btn BTN[2] = { { 420, 470, 280, 96, "AUTO", 1 }, { 720, 470, 280, 96, "Manual", 0 } };

static int press = -1, sh_lamp[3], sh_step, sh_count, sh_link, sh_btn[2];

static int setup(void) { return plc_watch(WATCH, 4); }

static void draw(void)
{
    bg_reset();
    ft_text(24, 50, "ไฟสัญญาณ 3 สี", 34, FT_BOLD, C_TEXT);
    fill(0, 72, W, 1, C_S200);
    chamfer_fill(LX - 90, 100, 180, 440, 18, C_WELL, C_WELL);
    chamfer_line(LX - 90, 100, 180, 440, 18, C_S300, 255);
    ft_text(420, 130, "ขั้นตอน (D200)", 24, FT_REGULAR, C_S500);
    ft_text(420, 270, "จำนวนรอบ (D7503)", 24, FT_REGULAR, C_S500);
    ft_text(420, 452, "โหมด (M100)", 24, FT_REGULAR, C_S500);
    bg_capture();
    sh_lamp[0] = sh_lamp[1] = sh_lamp[2] = sh_step = sh_count = sh_link = sh_btn[0] = sh_btn[1] = -9;
    present_all();
}

static void draw_lamp(const Lamp *l, int s)                 /* s: 1 on, 0 off, 2 not known */
{
    restore_bg(LX - 80, l->cy - 70, 160, 140);
    if (s == 1) led(LX, l->cy, LR, LR + 14, l->core, l->rim, l->rim, 120);
    else if (s == 0) disc_aa(LX, l->cy, LR, l->dim);
    else { disc_aa(LX, l->cy, LR, C_WELL); ring(LX, l->cy, LR, 2, C_S300); }
    present(LX - 80, l->cy - 70, 160, 140);
}

static void draw_button(int i, int lit, int down)
{
    const Btn *b = &BTN[i];
    restore_bg(b->x, b->y, b->w, b->h);
    chamfer_fill(b->x, b->y, b->w, b->h, 12, down ? C_S200 : C_S100, down ? C_S200 : C_S50);
    chamfer_line(b->x, b->y, b->w, b->h, 12, down || lit ? C_T400 : C_S300, 255);
    ft_text_c(b->x + b->w / 2, b->y + b->h / 2 + 12, b->label, 34, FT_BOLD, lit ? C_T300 : C_TEXT);
    present(b->x, b->y, b->w, b->h);
}

static int tick(void)
{
    for (int i = 0; i < 3; i++) {
        int v = 0, ok = get_bit((Addr){ 'Y', LAMP[i].y }, &v);
        int s = ok ? v : 2;
        if (s != sh_lamp[i]) { draw_lamp(&LAMP[i], s); sh_lamp[i] = s; }
    }

    int step = 0, step_ok = get_word(STEP, &step, 0), st = step_ok ? step : -1;
    if (st != sh_step) {
        static const char *NAME[4] = { "Standby", "ไฟเขียว", "ไฟเหลือง", "ไฟแดง รอกดปุ่ม" };
        char s[32];
        if (!step_ok) snprintf(s, sizeof s, "----");
        else if (step >= 0 && step < 4) snprintf(s, sizeof s, "%s", NAME[step]);
        else snprintf(s, sizeof s, "ขั้น %d", step);
        restore_bg(410, 150, 600, 80);
        ft_text(420, 206, s, 44, FT_BOLD, step_ok && step > 0 ? C_T300 : C_TEXT);
        present(410, 150, 600, 80);
        sh_step = st;
    }

    int n = 0, n_ok = get_word(COUNT, &n, 0), nc = n_ok ? n : -1;
    if (nc != sh_count) {
        char s[16];
        snprintf(s, sizeof s, n_ok ? "%d" : "----", n);
        restore_bg(410, 290, 400, 130);
        seg_text(&SEG_BIG, 760, 300, s, 5, C_TEXT, 50);
        present(410, 290, 400, 130);
        sh_count = nc;
    }

    char addr[80];
    const char *state;
    int lvl;
    plc_link(addr, sizeof addr, 1, &state, &lvl);
    if (lvl != sh_link) {                                  /* the link, top right */
        restore_bg(560, 10, 464, 56);
        ft_text_r(1000, 46, state, 22, FT_BOLD, lvl == 2 ? C_T300 : C_TEXT);
        ft_text_r(1000 - ft_width(state, 22, FT_BOLD) - 18, 46, addr, 22, FT_REGULAR, C_S400);
        present(560, 10, 464, 56);
        sh_link = lvl;
    }

    int mode = 0, mode_ok = get_bit(MODE, &mode);
    for (int i = 0; i < 2; i++) {
        int k = (mode_ok && mode == BTN[i].value) | (press == i) << 1;
        if (k != sh_btn[i]) { draw_button(i, k & 1, press == i); sh_btn[i] = k; }
    }
    return 100;
}

static int btn_at(int x, int y)
{
    for (int i = 0; i < 2; i++)
        if (x >= BTN[i].x && x < BTN[i].x + BTN[i].w && y >= BTN[i].y && y < BTN[i].y + BTN[i].h) return i;
    return -1;
}
static void on_down(int x, int y) { press = btn_at(x, y); }
static void on_up(int x, int y)
{
    if (press >= 0 && btn_at(x, y) == press) put_value(MODE, BTN[press].value);
    press = -1;
}

static HkApp app = {
    .name = "light", .w = 1024, .h = 600, .setup = setup, .draw = draw, .tick = tick,
    .touch = { on_down, NULL, on_up },
};
int main(int argc, char **argv) { return hk_main(argc, argv, &app); }
