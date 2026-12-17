/*
 * hk_app.h - main() for an hmikit app: the command line, the screen, the PLC link, the touch
 * loop. An app fills in an HkApp and calls hk_main():
 *
 *   static HkApp app = { .name = "myapp", .w = 1024, .h = 600,
 *                        .setup = setup, .draw = draw, .tick = tick,
 *                        .touch = { on_down, on_move, on_up } };
 *   int main(int argc, char **argv) { return hk_main(argc, argv, &app); }
 *
 * Command line (every app gets these):
 *   app [PLC options]            run (no PLC options = local memory)
 *   app --gateway FILE           the MQTT gateway's settings (gateway.json unless given; docs/mqtt.md)
 *   app --check FILE             say what such a file does, or what is wrong in it, and exit
 *   app --probe                  ask every serial port for D0, read-only, and exit
 *   app --tap X Y                write a tap into the touch device (testing) and exit
 *   app --hold X Y MS            the same, held for MS milliseconds
 *   app --drag X1 Y1 X2 Y2       write a drag into the touch device and exit
 *
 * The loop sleeps in poll() on the touch device until the next tick is due: tick() returns
 * how many ms until it wants to run again (16-33 while something moves, 50-100 when idle).
 * Touch callbacks run between ticks, on the same thread, so no locking is needed in the UI.
 * A VNC viewer's clicks (when a VNC server runs, docs/vnc.md) reach the same callbacks; set
 * .vnc_view_only = 1 to let viewers watch without operating.
 * .screen_off_s switches the backlight off after that many seconds without a touch
 * (hk_panel.h); the app may change it while it runs. The touch that wakes a dark screen stays
 * in this loop.
 * Under the boot launcher this loop also gives a sign of life once a second. When none comes
 * for 10 s, because a callback never returned, the launcher kills the program and starts it
 * again (docs/launcher.md). Work that takes longer than that inside one callback must call
 * hk_alive() as it goes.
 */
#ifndef HK_APP_H
#define HK_APP_H
#include "hk_touch.h"
#include "hk_panel.h"
#include "hk_plc.h"
#include "hk_text.h"
#include "hk_gateway.h"

typedef struct {
    const char *name;                                  /* log prefix and usage */
    int w, h;                                          /* the screen the layout was drawn for; 0 = any */
    const char *usage;                                 /* extra usage lines, or NULL */
    int  (*option)(int argc, char **argv, int *i);     /* app options: 1 taken, 0 not mine, -1 bad; may be NULL */
    int  (*setup)(void);                               /* after the screen opens, before the PLC starts: plc_watch() here */
    void (*draw)(void);                                /* draw the whole screen */
    int  (*tick)(void);                                /* returns the ms until the next tick */
    HkTouch touch;
    int vnc_view_only;                                 /* 1 = ignore VNC viewers' clicks (they can still watch) */
    int screen_off_s;                                  /* backlight off after this many seconds without a touch; 0 = never */
} HkApp;

/* The app's callbacks with the screen's idle time in front. A finger on a dark screen only
 * wakes it; a VNC click wakes it and goes on to the app (a viewer still sees the picture). */
HK const HkApp *hk_cur;
HK void hk_finger_down(int x, int y)
{
    if (pn_dark) { pn_swallow = 1; panel_wake("a touch, not passed on"); return; }
    pn_active = now_ms();
    if (hk_cur->touch.down) hk_cur->touch.down(x, y);
}
HK void hk_finger_move(int x, int y) { if (!pn_swallow && hk_cur->touch.move) hk_cur->touch.move(x, y); }
HK void hk_finger_up(int x, int y)
{
    pn_active = now_ms();
    if (pn_swallow) { pn_swallow = 0; return; }
    if (hk_cur->touch.up) hk_cur->touch.up(x, y);
}
HK void hk_viewer_down(int x, int y)
{
    panel_wake("a VNC click");
    if (hk_cur->touch.down) hk_cur->touch.down(x, y);
}

/* The sign of life: "pid count" in the file the launcher names in HK_ALIVE, a new count every
 * second. A count and not a time, so setting the unit's clock cannot look like a hang. Without
 * HK_ALIVE (a program started by hand) nothing is written and nobody watches. */
#define HK_ALIVE_MS 1000
HK int hk_alive_fd = -1;
HK void hk_alive(void)
{
    static long long last;
    static unsigned count;
    char s[32];
    long long t = now_ms();
    plc_ui_at = t;             /* the PLC's heartbeat stops with this loop (plc_heartbeat) */
    if (hk_alive_fd < 0 || (count && t - last < HK_ALIVE_MS)) return;
    last = t;
    int n = snprintf(s, sizeof s, "%d %u\n", (int)getpid(), ++count);
    if (pwrite(hk_alive_fd, s, (size_t)n, 0) < 0) { perror("sign of life"); close(hk_alive_fd); hk_alive_fd = -1; }
}
HK void hk_alive_open(void)
{
    const char *f = getenv("HK_ALIVE");
    if (!f || !*f) return;
    hk_alive_fd = open(f, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (hk_alive_fd < 0) perror(f);
    hk_alive();
}

/* The log is a file in RAM that the launcher empties only when the program starts. Here it is
 * emptied once it passes 1 MB, so a program that runs for months cannot fill the memory. */
HK void hk_log_trim(void)
{
    static long long next;
    struct stat st;
    if (now_ms() < next) return;
    next = now_ms() + 10000;
    if (fstat(1, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 1000000 && (fcntl(1, F_GETFL) & O_APPEND) && ftruncate(1, 0) == 0)
        printf("%s: the log passed 1 MB and was emptied\n", hk_name);
}

HK int hk_usage(const HkApp *a)
{
    fprintf(stderr, "usage: %s [options]\n%s%s"
            "  --gateway FILE         settings of the MQTT gateway (gateway.json unless given)\n"
            "  --check FILE           say what such a file does, or what is wrong in it, and exit\n"
            "  --probe                ask every serial port for D0 (read-only) and exit\n"
            "  --tap X Y              inject a tap, --hold X Y MS a long press, --drag X1 Y1 X2 Y2\n"
            "                         a drag (testing) and exit\n",
            a->name, PLC_USAGE, a->usage ? a->usage : "");
    return 2;
}

/* Shown instead of the app when the panel is not the size the layout was drawn for. */
HK void hk_wrong_screen(const HkApp *a)
{
    char s[96];
    memcpy(px, pageimg, (size_t)W * H * 4);
    snprintf(s, sizeof s, "%s IS LAID OUT FOR %d X %d", a->name, a->w, a->h);
    text(24, 24, s, 2, C_TEXT);
    snprintf(s, sizeof s, "THIS PANEL IS %d X %d", W, H);
    text(24, 52, s, 2, C_S400);
    present_all();
    fprintf(stderr, "%s: the screen is %dx%d, the layout needs %dx%d\n", a->name, W, H, a->w, a->h);
    for (;;) { hk_alive(); usleep(500000); }   /* keep the message up; a launcher loop must not restart us */
}

HK int hk_main(int argc, char **argv, HkApp *a)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    signal(SIGHUP, SIG_IGN);
    signal(SIGPIPE, SIG_IGN);  /* a write to a socket the PLC closed must fail, not kill us */
    hk_name = a->name;
    load_calibration();
    if (argc > 1 && hk_is_inject(argv[1])) return touch_inject(argc, argv);

    const char *gateway = "gateway.json";
    int probe = 0;
    for (int i = 1; i < argc; i++) {
        int r;
        if (!strcmp(argv[i], "--probe")) { probe = 1; continue; }
        if (!strcmp(argv[i], "--check") && i + 1 < argc) return gateway_check(argv[i + 1]);
        if (!strcmp(argv[i], "--gateway") && i + 1 < argc) { gateway = argv[++i]; continue; }
        if ((r = plc_option(argc, argv, &i)) != 0) { if (r < 0) return hk_usage(a); continue; }
        if (a->option && (r = a->option(argc, argv, &i)) != 0) { if (r < 0) return hk_usage(a); continue; }
        return hk_usage(a);
    }
    if (probe) return plc_probe();

    hk_alive_open();           /* before the app's own setup, so a hang in there is seen too */
    if (fb_open() < 0 || gfx_init() < 0) return 1;
    if (a->w && (W != a->w || H != a->h)) hk_wrong_screen(a);
    int fd = touch_open(O_RDONLY);
    if (fd < 0) return 1;
    if (a->setup && a->setup() < 0) return 1;
    if (plc_start() < 0) return 1;
    gateway_start(gateway);
    touch_resync(fd);
    hk_cur = a;
    const HkTouch finger = { hk_finger_down, hk_finger_move, hk_finger_up };
    const HkTouch viewer = { hk_viewer_down, a->touch.move, a->touch.up };
    pn_start();
    a->draw();
    printf("%s: ready\n", a->name);

    long long next = now_ms(), vnc_scan = 0;
    int vfd = -1;
    for (;;) {
        long long t = now_ms();
        hk_alive();
        hk_log_trim();
        if (vfd < 0 && !a->vnc_view_only && t >= vnc_scan) {
            vfd = vnc_input_open();
            vnc_scan = t + HK_VNC_RESCAN_MS;
        }
        long long wait = next - t;
        if (vfd < 0 && !a->vnc_view_only && vnc_scan - t < wait) wait = vnc_scan - t;
        wait = pn_poll(wait, a->screen_off_s, t_down || v_down);
        if (wait > HK_ALIVE_MS) wait = HK_ALIVE_MS;
        struct pollfd p[2] = { { fd, POLLIN, 0 }, { vfd, POLLIN, 0 } };
        int r = poll(p, vfd >= 0 ? 2 : 1, wait > 0 ? (int)wait : 0);
        if (r > 0 && (p[0].revents & POLLIN) && touch_read(fd, &finger) < 0) { perror("read " TOUCH_DEV); return 1; }
        if (r > 0 && vfd >= 0 && p[1].revents
            && ((p[1].revents & (POLLERR | POLLHUP | POLLNVAL)) || vnc_input_read(vfd, &viewer) < 0)) {
            printf("%s: VNC input closed\n", a->name);
            close(vfd); vfd = -1;
            vnc_input_lost(&viewer);
            vnc_scan = now_ms() + HK_VNC_RESCAN_MS;
        }
        t = now_ms();
        if (t >= next) {
            int period = a->tick();
            next = t + (period > 0 ? period : 1);
        }
    }
}

#endif
