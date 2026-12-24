/*
 * batch.c - a mixing tank with three pages: recipes, a trend, alarms.
 *
 *   D100        temperature, 0.1 °C: read                  D102         its set point, from the recipe
 *   D511..D515  the recipe's other values                  D510         which recipe the PLC has, 0 = none or half of one
 *   Y0          the heater: read                           M101, M102   lid open, stirrer overload: read
 *   D500        the heartbeat (docs/modbus.md)
 *
 * It writes D102, D510..D515 (a recipe) and D500, nothing else.
 *
 *   build:  .\build.ps1 examples\batch\batch.c
 *   run:    ./batch --tcp 192.168.1.200:2000
 */
#define HK_SARABUN
#include "../../kit/hk.h"
#include "../../kit/hk_usb.h"
#define KPD_Y 6                    /* the keypad ends above the alarm line */
#include "../../kit/hk_keypad.h"
#include "../../kit/hk_recipe.h"
#include "../../kit/hk_alarm.h"
#include "../../kit/hk_trend.h"

/* ---- what this machine is: change these tables for another one */
static const HkRcpItem ITEMS[] = {
    { "อุณหภูมิ", "°C", { 'D', 102 }, 1, 0, 1500, 600 },
    { "น้ำ", "L", { 'D', 511 }, 1, 0, 5000, 1000 },
    { "สาร A", "kg", { 'D', 512 }, 2, 0, 2000, 250 },
    { "สาร B", "kg", { 'D', 513 }, 2, 0, 2000, 100 },
    { "ความเร็วกวน", "rpm", { 'D', 514 }, 0, 0, 1450, 300 },
    { "เวลากวน", "วินาที", { 'D', 515 }, 0, 0, 3600, 120 },
};
#define NITEM ((int)(sizeof ITEMS / sizeof ITEMS[0]))
#define NRECIPE 5
#define NUMBER 510                 /* D510: the recipe's number, for the PLC's program */

static const HkAlarm ALARMS[] = {
    { 1, "อุณหภูมิสูงเกิน 80.0 °C", { 'D', 100 }, ALM_ABOVE, 800, 780, 1000, 1 },
    { 2, "มอเตอร์กวนโอเวอร์โหลด", { 'M', 102 }, ALM_ON },
    { 3, "ฝาถังเปิดอยู่", { 'M', 101 }, ALM_ON },
    { 4, "PLC ไม่ตอบ ตรวจสาย LAN", { 0 }, ALM_NO_PLC },
};
#define NALARM ((int)(sizeof ALARMS / sizeof ALARMS[0]))

static const HkLogCol COLS[] = {
    { "อุณหภูมิ °C", { 'D', 100 }, 1, 1 }, { "ค่าตั้ง °C", { 'D', 102 }, 1, 1 }, { "ฮีตเตอร์", { 'Y', 0 } }, { "ฝาถัง", { 'M', 101 } },
};

static const HkBlock WATCH[] = { { 'D', 100, 3 }, { 'D', NUMBER, 6 }, { 'Y', 0, 1 }, { 'M', 101, 2 } };

/* ---- the frame around the pages */
#define TOP 64                     /* the tabs */
#define FOOT 548                   /* the alarm line */
enum { P_RECIPE, P_TREND, P_ALARM, NPAGE };
static const char *const TAB[NPAGE] = { "สูตร", "กราฟ", "การเตือน" };
static int page;
static void draw(void);

typedef struct { int x, y, w, h; } Box;
static int in(const Box *b, int x, int y) { return x >= b->x && x < b->x + b->w && y >= b->y && y < b->y + b->h; }
static const Box *held;            /* the button under the finger */

/* A button. can = 0 draws it dead; strong = the one thing this page is for. */
static void button(const Box *b, const char *s, int can, int strong)
{
    int down = held == b && can;
    restore_bg(b->x, b->y, b->w, b->h);
    chamfer_fill(b->x, b->y, b->w, b->h, 10, down ? C_S300 : strong && can ? C_S200 : C_S100, down ? C_S200 : strong && can ? C_S200 : C_S50);
    chamfer_line(b->x, b->y, b->w, b->h, 10, !can ? C_S200 : strong ? C_S500 : C_S300, 255);
    ft_text_c(b->x + b->w / 2, b->y + b->h / 2 + 9, s, 24, strong ? FT_BOLD : FT_REGULAR, can ? C_TEXT : C_S300);
    present(b->x, b->y, b->w, b->h);
}

#include "page_recipe.h"
#include "page_trend.h"
#include "page_alarm.h"

static void (*const STATIC[NPAGE])(void) = { recipe_static, trend_static, alarm_static };
static void (*const TICK[NPAGE])(int force) = { recipe_tick, trend_tick, alarm_tick };
static void (*const DOWN[NPAGE])(int x, int y) = { recipe_down, trend_page_down, alarm_down };
static void (*const UP[NPAGE])(int x, int y) = { recipe_up, trend_page_up, alarm_up };

static const Box ACK = { 836, FOOT + 4, 172, 44 };
static Box tab_box(int i) { return (Box){ 16 + i * 168, 0, 160, TOP - 1 }; }

static int setup(void)
{
    if (plc_watch(WATCH, sizeof WATCH / sizeof WATCH[0]) < 0 || usb_start() < 0) return -1;
    plc_heartbeat(500);
    log_keep(60);
    return recipe_start(ITEMS, NITEM, NRECIPE, NUMBER) < 0 || alarm_start(ALARMS, NALARM, 1) < 0
        || log_start(COLS, sizeof COLS / sizeof COLS[0], 1000, 24) < 0 ? -1 : 0;
}

/* The link at the top right, on every page. */
static void link_tick(int force)
{
    static int sh_link;
    char addr[80];
    const char *state;
    int lvl;
    plc_link(addr, sizeof addr, 1, &state, &lvl);
    if (!force && lvl == sh_link) return;
    sh_link = lvl;
    restore_bg(660, 4, 364, TOP - 8);
    ft_text_r(1000, 42, state, 22, FT_BOLD, lvl == 2 ? C_T300 : C_TEXT);
    ft_text_r(1000 - ft_width(state, 22, FT_BOLD) - 16, 42, addr, 20, FT_REGULAR, C_S400);
    present(660, 4, 364, TOP - 8);
}

/* The alarm to show and to acknowledge: the newest that is still there, else the newest that is gone. */
static int foremost(const HkAlmLine *l, int n)
{
    for (int k = 0; k < n; k++) if (!l[k].acked && l[k].active) return k;
    for (int k = 0; k < n; k++) if (!l[k].acked) return k;
    return -1;
}

/* The alarm line at the bottom: on every page, and under the keypad too. */
static void foot_tick(int force)
{
    static unsigned sh_ver;
    static const Box *sh_held;
    char s[160];
    unsigned ver = alarm_version();
    if (!force && ver == sh_ver && held == sh_held) return;
    sh_ver = ver; sh_held = held;
    HkAlmLine l[NALARM];
    int active, waiting, n = alarm_list(l, NALARM), k = foremost(l, n), there = k >= 0 && l[k].active;
    alarm_count(&active, &waiting);
    fill(0, FOOT, W, H - FOOT, there ? C_A900 : C_S50);           /* a red line = it is there now */
    fill(0, FOOT, W, 1, k >= 0 ? C_A700 : C_S200);
    if (k >= 0) {
        struct tm tm;
        gmtime_r(&l[k].on, &tm);
        snprintf(s, sizeof s, "%02d:%02d:%02d", tm.tm_hour, tm.tm_min, tm.tm_sec);
        ft_text(24, FOOT + 35, s, 24, FT_REGULAR, there ? C_TEXT : C_S500);
        int x = 140 + ft_text(140, FOOT + 35, l[k].text, 28, FT_BOLD, C_TEXT);
        if (!there) x += 20 + ft_text(x + 20, FOOT + 35, "หายแล้ว", 24, FT_BOLD, C_A400);
        if (waiting > 1) { snprintf(s, sizeof s, "และอีก %d รายการ", waiting - 1); ft_text(x + 20, FOOT + 35, s, 22, FT_REGULAR, there ? C_TEXT : C_S500); }
        int down = held == &ACK;
        chamfer_fill(ACK.x, ACK.y, ACK.w, ACK.h, 10, down ? C_A900 : there ? C_A700 : C_S200, down ? C_A900 : there ? C_A700 : C_S100);
        chamfer_line(ACK.x, ACK.y, ACK.w, ACK.h, 10, C_A400, 255);
        ft_text_c(ACK.x + ACK.w / 2, ACK.y + 31, "รับทราบ", 26, FT_BOLD, C_TEXT);
    } else {
        snprintf(s, sizeof s, active ? "รับทราบแล้ว ยังมีอยู่ %d รายการ" : "ไม่มีการเตือน", active);
        ft_text(24, FOOT + 34, s, 24, FT_REGULAR, active ? C_TEXT : C_S400);
    }
    present(0, FOOT, W, H - FOOT);
}

static void draw(void)
{
    present_hold = 1;
    bg_reset();
    fill(0, TOP - 1, W, 1, C_S200);
    for (int i = 0; i < NPAGE; i++) {
        Box b = tab_box(i);
        ft_text_c(b.x + b.w / 2, 42, TAB[i], 28, i == page ? FT_BOLD : FT_REGULAR, i == page ? C_TEXT : C_S500);
        if (i == page) fill(b.x, TOP - 4, b.w, 4, C_TEXT);
    }
    STATIC[page]();
    bg_capture();
    link_tick(1);
    foot_tick(1);
    TICK[page](1);
    present_hold = 0;
    present_all();
}

static int tick(void)
{
    static int under;                                            /* the keypad has dimmed the alarm line: draw it again */
    foot_tick(keypad_shown() && !under);
    if ((under = keypad_shown())) return 50;
    link_tick(0);
    TICK[page](0);
    return 50;
}

static void on_down(int x, int y)
{
    int active, waiting;
    alarm_count(&active, &waiting);
    if (y >= FOOT) { if (waiting && in(&ACK, x, y)) held = &ACK; return; }
    if (keypad_down(x, y)) return;
    if (y >= TOP) DOWN[page](x, y);
}
static void on_move(int x, int y) { if (!keypad_shown() && page == P_TREND) trend_move(&tr, x, y); }
static void on_up(int x, int y)
{
    const Box *b = held;
    if (b == &ACK) {
        HkAlmLine l[NALARM];
        int k = foremost(l, alarm_list(l, NALARM));
        held = NULL;
        if (in(&ACK, x, y) && k >= 0) alarm_ack(l[k].no);
        return;
    }
    if (keypad_up(x, y)) return;
    for (int i = 0; i < NPAGE; i++) {
        Box t = tab_box(i);
        if (!b && in(&t, x, y) && !tr.down && i != page) { page = i; printf("batch: page %d\n", i + 1); draw(); return; }
    }
    UP[page](x, y);
    held = NULL;
}

static HkApp app = {
    .name = "batch", .w = 1024, .h = 600, .setup = setup, .draw = draw, .tick = tick,
    .touch = { on_down, on_move, on_up },
};
int main(int argc, char **argv) { return hk_main(argc, argv, &app); }
