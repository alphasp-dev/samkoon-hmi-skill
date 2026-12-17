/*
 * pump.c - one page for a fill pump: START / STOP, the running lamp, the tank level.
 *
 *   M100  pump command. START writes 1, STOP writes 0 (the only address this program writes)
 *   Y0    pump running (read)
 *   D100  tank level (read): 0 to 1000 = 0.0 to 100.0 %
 *
 * A value the PLC did not answer is shown as ----, never as 0 or OFF.
 */
#define HK_SARABUN
#include "../../kit/hk.h"

static const Addr CMD = { 'M', 100 }, RUN = { 'Y', 0 };
#define LEVEL 100                  /* D100 */
#define HIGH_AT 900                /* 90.0 %: the level turns teal and the words appear */

static const HkBlock WATCH[] = { { 'M', 100, 1 }, { 'Y', 0, 1 }, { 'D', 100, 1 } };

static const HkPump P101 = { 180, 360, 46 };
static const HkTank TK101 = { 430, 150, 150, 340 };
static const HkPipe PIPE = { 5, { 226, 330, 330, 505, 505 }, { 360, 360, 112, 112, 150 } };
static const HkPipe PIPE_SUCK = { 2, { 24, 134 }, { 360, 360 } };

typedef struct { int x, y, w, h; const char *label; int value; } Btn;
static const Btn BTN[2] = { { 690, 340, 310, 96, "เดินปั๊ม", 1 }, { 690, 456, 310, 96, "หยุดปั๊ม", 0 } };

static int press = -1, sh_run, sh_flow, sh_level, sh_link, sh_btn[2];
static double angle, phase;
static long long last;

static int setup(void) { return plc_watch(WATCH, 3); }

static void draw(void)
{
    bg_reset();
    ft_text(24, 50, "ปั๊มเติมน้ำเข้าถัง", 34, FT_BOLD, C_TEXT);
    fill(0, 72, W, 1, C_S200);
    ft_text_c(P101.cx, 290, "P-101", 22, FT_REGULAR, C_S500);
    ft_text(690, 124, "ระดับน้ำ TK-101", 24, FT_REGULAR, C_S500);
    ft_text(962, 196, "%", 28, FT_BOLD, C_S400);
    pipe_static(&PIPE, 1);
    pipe_static(&PIPE_SUCK, 1);
    pump_static(&P101);
    tank_static(&TK101);
    bg_capture();
    sh_run = sh_flow = sh_level = sh_link = sh_btn[0] = sh_btn[1] = -9;
    present_all();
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
    int cmd = 0, run = 0, lv = 0;
    int cmd_ok = get_bit(CMD, &cmd), run_ok = get_bit(RUN, &run), lv_ok = get_word(LEVEL, &lv, 0);
    int on = run_ok && run;
    long long t = now_ms();
    double dt = last ? clampd((t - last) / 1000.0, 0, 0.2) : 0;
    last = t;
    if (on) { angle += dt * 9.4; phase += dt * 70; }       /* moves only while Y0 says the pump runs */

    int r = run_ok ? run : 2;
    if (r != sh_run || on) pump_draw(&P101, angle, on);
    if (r != sh_run) {                                     /* the running lamp and its words */
        restore_bg(60, 440, 260, 60);
        if (r == 2) ring(104, 470, 12, 2, C_S300);
        else if (r) led(104, 470, 12, 24, C_T300, C_T500, C_T500, 150);
        else { disc_aa(104, 470, 12, C_S100); ring(104, 470, 12, 2, C_S300); }
        ft_text(130, 479, r == 2 ? "----" : r ? "ปั๊มทำงาน" : "ปั๊มหยุด", 26, FT_BOLD, r == 1 ? C_T300 : C_S500);
        present(60, 440, 260, 60);
    }
    if (on != sh_flow || on) { pipe_flow(&PIPE_SUCK, phase, on); pipe_flow(&PIPE, phase, on); sh_flow = on; }
    sh_run = r;

    int l = lv_ok ? lv : -1;
    if (l != sh_level) {                                   /* the level: number, words and liquid */
        char s[16];
        int high = lv_ok && lv > HIGH_AT;
        snprintf(s, sizeof s, lv_ok ? "%d.%d" : "----", lv / 10, lv % 10);
        restore_bg(680, 140, 276, 130);
        seg_text(&SEG_BIG, 950, 150, s, 4, high ? C_T300 : C_TEXT, high ? 140 : 50);
        if (high) ft_text(690, 246, "ระดับสูงเกิน 90.0 %", 26, FT_BOLD, C_T300);
        present(680, 140, 276, 130);
        tank_draw(&TK101, lv / 1000.0, lv_ok);
        sh_level = l;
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

    for (int i = 0; i < 2; i++) {
        int k = (cmd_ok && cmd == BTN[i].value) | (press == i) << 1;
        if (k != sh_btn[i]) { draw_button(i, k & 1, press == i); sh_btn[i] = k; }
    }
    return on ? 33 : 100;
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
    if (press >= 0 && btn_at(x, y) == press) put_value(CMD, BTN[press].value);
    press = -1;
}

static HkApp app = {
    .name = "pump", .w = 1024, .h = 600, .setup = setup, .draw = draw, .tick = tick,
    .touch = { on_down, NULL, on_up },
};
int main(int argc, char **argv) { return hk_main(argc, argv, &app); }
