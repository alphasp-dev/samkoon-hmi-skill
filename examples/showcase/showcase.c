/*
 * showcase.c - three screens built on hmikit, for a Samkoon HMI (1024 x 600) talking to a
 * PLC over Modbus:
 *
 *   CONTROLS  bit buttons, lamps, numeric inputs with a keypad, scaled displays
 *   PROCESS   pump, valve, pipes with flow, a tank and a flow gauge
 *   3D        a servo motor rendered by the CPU, turned by dragging
 *
 * PLC addresses (Samkoon map): writes M100 M101 M102 D100 D102 only; reads those and Y0-Y7.
 * D500 counts up twice a second: the PLC can watch it to see that this panel is there.
 * The demo expects the PLC to run Y0 = M100 (one rung: LD M100 / OUT Y0); without a PLC,
 * --sim-plc runs that rung in a simulated PLC.
 *
 *   build:  .\build.ps1 examples\showcase\showcase.c
 *   run:    ./showcase --tcp 192.168.3.200:2000       (or --port /dev/ttyS1 --baud 9600, --sim-plc, --local)
 */
#define HK_SARABUN                 /* every text() in Sarabun, Thai included (kit/hk_font.h) */
#include "../../kit/hk.h"
#include "shell.h"
#include "screen_controls.h"
#include "screen_process.h"
#include "screen_model.h"

static const Screen *const SCREENS[] = { &SCREEN_CONTROLS, &SCREEN_PROCESS, &SCREEN_MODEL };
#define NSCREEN ((int)(sizeof SCREENS / sizeof SCREENS[0]))

/* Everything the three screens show, read every cycle. */
static const HkBlock WATCH[] = { { 'M', 100, 3 }, { 'Y', 0, 8 }, { 'D', 100, 3 } };

static int cur, tab_down = -1, owner = -1;    /* owner = the screen that got the touch down */

static int modal(void) { return SCREENS[cur]->modal && SCREENS[cur]->modal(); }

/* Rebuild the whole screen from its background; the panel changes in one copy. */
static void shell_redraw(void)
{
    present_hold = 1;
    memcpy(px, bgimg, (size_t)W * H * 4);
    shell_link(1);
    shell_footer(1);
    shell_trend(1);
    SCREENS[cur]->dynamic(1);
    present_hold = 0;
    present_all();
}

static void show(int i)
{
    if (i != cur && SCREENS[cur]->leave) SCREENS[cur]->leave();
    cur = i;
    printf("tab %s\n", SCREENS[cur]->tab);
    bg_reset();
    shell_header(SCREENS, NSCREEN, cur);
    SCREENS[cur]->statics();
    bg_capture();
    shell_redraw();
}

static int setup(void)
{
    if (plc_watch(WATCH, (int)(sizeof WATCH / sizeof WATCH[0])) < 0) return -1;
    plc_heartbeat(500);        /* the rungs that use it: docs/modbus.md */
    for (int i = 0; i < NSCREEN; i++)
        if (SCREENS[i]->setup && SCREENS[i]->setup() < 0) { fprintf(stderr, "showcase: %s setup failed\n", SCREENS[i]->tab); return -1; }
    return 0;
}

static void draw(void) { show(cur); }

static int tick(void)
{
    for (int i = 0; i < NSCREEN; i++)
        if (i != cur && SCREENS[i]->background) SCREENS[i]->background();
    if (!modal()) { shell_link(0); shell_footer(0); shell_trend(0); }
    int p = SCREENS[cur]->tick();
    return p < 50 ? p : 50;
}

static void on_down(int x, int y)
{
    tab_down = owner = -1;
    if (!modal() && (tab_down = shell_tab_at(SCREENS, NSCREEN, x, y)) >= 0) { printf("down %d %d tab %s\n", x, y, SCREENS[tab_down]->tab); return; }
    printf("down %d %d\n", x, y);
    owner = cur;
    if (SCREENS[cur]->down) SCREENS[cur]->down(x, y);
}

static void on_move(int x, int y)
{
    if (owner == cur && SCREENS[cur]->move) SCREENS[cur]->move(x, y);
}

static void on_up(int x, int y)
{
    printf("up %d %d\n", x, y);
    if (tab_down >= 0) {
        int t = shell_tab_at(SCREENS, NSCREEN, x, y);
        if (t == tab_down && t != cur) show(t);
        tab_down = -1;
        return;
    }
    if (owner == cur && SCREENS[cur]->up) SCREENS[cur]->up(x, y);
    owner = -1;
}

static int option(int argc, char **argv, int *i)
{
    if (!strcmp(argv[*i], "--no-aa")) { r3_aa = 0; return 1; }
    if (strcmp(argv[*i], "--tab")) return 0;
    if (*i + 1 >= argc) return -1;
    int t = atoi(argv[++*i]);
    if (t < 0 || t >= NSCREEN) return -1;
    cur = t;
    return 1;
}

static HkApp app = {
    .name = "showcase", .w = 1024, .h = 600,
    .usage = "  --tab N                start on tab N: 0 CONTROLS, 1 PROCESS, 2 3D\n"
             "  --no-aa                3D: leave the edges unsmoothed (to compare the cost)\n",
    .option = option, .setup = setup, .draw = draw, .tick = tick,
    .touch = { on_down, on_move, on_up },
};

int main(int argc, char **argv) { return hk_main(argc, argv, &app); }
