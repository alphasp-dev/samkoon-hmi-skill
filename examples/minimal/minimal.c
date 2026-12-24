/*
 * minimal.c - the smallest hmikit app: one lamp that shows M100, and a tap on it toggles M100.
 * Start here for a program of your own; docs/graphics.md walks through it.
 *
 *   build:  .\build.ps1 examples\minimal\minimal.c
 *   run:    ./minimal --local                     (no PLC: the lamp toggles in local memory)
 *           ./minimal --tcp 192.168.1.200:2000    (a Samkoon PLC over Modbus TCP)
 *
 * Writes M100 only.
 */
#include "../../kit/hk.h"

#define LS 200                     /* the lamp's box: LS x LS, centred on the screen */
#define LX (W / 2 - LS / 2)
#define LY (H / 2 - LS / 2)

static const HkBlock WATCH[] = { { 'M', 100, 1 } };
static int shown = -1;  /* what the lamp shows now: 0 off, 1 on, 2 unknown, -1 nothing yet */

static int setup(void) { return plc_watch(WATCH, 1); }

/* The whole screen: the static parts go into the background, then the dynamic part. */
static void draw(void)
{
    bg_reset();
    text_c(W / 2, LY - 70, "M100", 4, C_TEXT);
    text_c(W / 2, LY + LS + 30, "TAP THE LAMP TO TOGGLE", 2, C_S400);
    bg_capture();
    shown = -1;
    present_all();
}

static int tick(void)
{
    int v = 0, now = get_bit((Addr){ 'M', 100 }, &v) ? v : 2;
    if (now != shown) {                                   /* redraw only on a change */
        restore_bg(LX, LY, LS, LS);
        if (now == 2) ring(LX + LS / 2, LY + LS / 2, 80, 3, C_S300);        /* unknown: an empty ring */
        else disc_aa(LX + LS / 2, LY + LS / 2, 80, now ? C_T500 : C_S200);  /* teal = ON */
        present(LX, LY, LS, LS);
        shown = now;
    }
    return 100;
}

static int in_lamp(int x, int y) { return x >= LX && x < LX + LS && y >= LY && y < LY + LS; }
static int down_in;

static void on_down(int x, int y) { down_in = in_lamp(x, y); }

/* A press counts when the finger is released on the control it went down on. */
static void on_up(int x, int y)
{
    int v = 0;
    if (down_in && in_lamp(x, y))
        put_value((Addr){ 'M', 100 }, get_bit((Addr){ 'M', 100 }, &v) ? !v : 1);
    down_in = 0;
}

static HkApp app = {
    .name = "minimal", .w = 0, .h = 0,                    /* centred on any screen size */
    .setup = setup, .draw = draw, .tick = tick,
    .touch = { on_down, NULL, on_up },
};

int main(int argc, char **argv) { return hk_main(argc, argv, &app); }
