/*
 * hk_touch.h - the resistive touch panel: raw events from /dev/input/event0, mapped to pixels
 * with the unit's own tslib calibration (/etc/pointercal), and turned into down / move / up
 * callbacks. Also writes events INTO the device, so a test can tap the screen with no finger,
 * and reads a VNC viewer's clicks from the VNC server's own input device.
 *
 * Read the calibration per unit, never hard-code it: on the SK-102QS-G the axes are swapped,
 * and the factors differ from panel to panel.
 */
#ifndef HK_TOUCH_H
#define HK_TOUCH_H
#include "hk_gfx.h"

#define TOUCH_DEV  "/dev/input/event0"
#define CALIB_FILE "/etc/pointercal"
#define HK_TOUCH_WIN 4     /* raw samples averaged: the panel jitters by a few pixels */

_Static_assert(sizeof(struct input_event) == 16,
               "struct input_event must match the 32-bit ARM kernel ABI (16 bytes)");

HK struct input_absinfo hk_ax, hk_ay, hk_ap;
HK long long hk_cal[7];
HK int hk_have_cal;

/* tslib's linear calibration: x = (c2 + c0*rx + c1*ry) / c6, y = (c5 + c3*rx + c4*ry) / c6. */
HK void load_calibration(void)
{
    FILE *f = fopen(CALIB_FILE, "r");
    long v[7];
    if (f && fscanf(f, "%ld %ld %ld %ld %ld %ld %ld",
                    &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6]) == 7 && v[6] != 0) {
        for (int i = 0; i < 7; i++) hk_cal[i] = v[i];
        hk_have_cal = 1;
    }
    if (f) fclose(f);
}

HK void to_screen(int rx, int ry, int *sx, int *sy)
{
    if (hk_have_cal) {
        *sx = (int)((hk_cal[2] + hk_cal[0] * rx + hk_cal[1] * ry) / hk_cal[6]);
        *sy = (int)((hk_cal[5] + hk_cal[3] * rx + hk_cal[4] * ry) / hk_cal[6]);
    } else {
        int dx = hk_ax.maximum - hk_ax.minimum, dy = hk_ay.maximum - hk_ay.minimum;
        *sx = dx ? (rx - hk_ax.minimum) * (W - 1) / dx : 0;
        *sy = dy ? (ry - hk_ay.minimum) * (H - 1) / dy : 0;
    }
}

static inline int hk_rnd(double d) { return (int)(d < 0 ? d - 0.5 : d + 0.5); }

/* The inverse: the raw reading that lands on pixel (sx, sy). */
HK int to_raw(int sx, int sy, int *rx, int *ry)
{
    if (hk_have_cal) {
        double a = (double)hk_cal[0], b = (double)hk_cal[1], c = (double)hk_cal[3], d = (double)hk_cal[4];
        double u = (double)hk_cal[6] * sx - (double)hk_cal[2], v = (double)hk_cal[6] * sy - (double)hk_cal[5];
        double det = a * d - b * c;
        if (det == 0) return -1;
        *rx = hk_rnd((d * u - b * v) / det);
        *ry = hk_rnd((a * v - c * u) / det);
    } else {
        if (W < 2 || H < 2) return -1;
        *rx = hk_ax.minimum + hk_rnd((double)sx * (hk_ax.maximum - hk_ax.minimum) / (W - 1));
        *ry = hk_ay.minimum + hk_rnd((double)sy * (hk_ay.maximum - hk_ay.minimum) / (H - 1));
    }
    return 0;
}

HK int touch_open(int flags)
{
    int fd = open(TOUCH_DEV, flags);
    if (fd < 0) { perror("open " TOUCH_DEV); return -1; }
    if (ioctl(fd, EVIOCGABS(ABS_X), &hk_ax) < 0 || ioctl(fd, EVIOCGABS(ABS_Y), &hk_ay) < 0) {
        perror("EVIOCGABS"); close(fd); return -1;
    }
    if (ioctl(fd, EVIOCGABS(ABS_PRESSURE), &hk_ap) < 0) memset(&hk_ap, 0, sizeof hk_ap);
    return fd;
}

/* ---- events to callbacks */
typedef struct {
    void (*down)(int x, int y);
    void (*move)(int x, int y);   /* may be NULL */
    void (*up)(int x, int y);     /* x, y = the last position while down */
} HkTouch;

HK int t_raw_x, t_raw_y, t_btn, t_moved, t_dropped, t_down, t_x, t_y;
HK int v_down;     /* a VNC viewer is pressing (see "VNC viewers" below) */
HK int t_wx[HK_TOUCH_WIN], t_wy[HK_TOUCH_WIN], t_wn, t_wi;

HK void t_win_add(void)
{
    t_wx[t_wi] = t_raw_x; t_wy[t_wi] = t_raw_y;
    t_wi = (t_wi + 1) % HK_TOUCH_WIN;
    if (t_wn < HK_TOUCH_WIN) t_wn++;
    long sx = 0, sy = 0;
    for (int i = 0; i < t_wn; i++) { sx += t_wx[i]; sy += t_wy[i]; }
    to_screen((int)(sx / t_wn), (int)(sy / t_wn), &t_x, &t_y);
}

/* After SYN_DROPPED: read the current state back from the driver. */
HK void touch_resync(int fd)
{
    struct input_absinfo a;
    if (ioctl(fd, EVIOCGABS(ABS_X), &a) == 0) t_raw_x = a.value;
    if (ioctl(fd, EVIOCGABS(ABS_Y), &a) == 0) t_raw_y = a.value;
    unsigned char keys[KEY_MAX / 8 + 1];
    memset(keys, 0, sizeof keys);
    if (ioctl(fd, EVIOCGKEY(sizeof keys), keys) >= 0) t_btn = (keys[BTN_TOUCH / 8] >> (BTN_TOUCH % 8)) & 1;
}

/* Read the events waiting on fd and call the callbacks. 0, or -1 on a read error. */
HK int touch_read(int fd, const HkTouch *cb)
{
    struct input_event ev[64];
    ssize_t n = read(fd, ev, sizeof ev);
    if (n < 0) return errno == EINTR || errno == EAGAIN ? 0 : -1;
    for (int i = 0; i < (int)(n / (ssize_t)sizeof ev[0]); i++) {
        const struct input_event *e = &ev[i];
        if (e->type == EV_SYN) {
            if (e->code == SYN_DROPPED) { t_dropped = 1; continue; }
            if (e->code != SYN_REPORT) continue;
            if (t_dropped) { touch_resync(fd); t_dropped = 0; t_moved = 1; }
            if (t_btn && !t_down) {
                if (v_down) { t_moved = 0; continue; }   /* a VNC viewer holds the pointer */
                t_down = 1; t_wn = t_wi = 0; t_win_add();
                if (cb->down) cb->down(t_x, t_y);
            } else if (t_btn && t_down && t_moved) {
                t_win_add();
                if (cb->move) cb->move(t_x, t_y);
            } else if (!t_btn && t_down) {
                t_down = 0;
                if (cb->up) cb->up(t_x, t_y);
            }
            t_moved = 0;
        } else if (t_dropped) {
            continue;
        } else if (e->type == EV_ABS) {
            if (e->code == ABS_X) { t_raw_x = e->value; t_moved = 1; }
            else if (e->code == ABS_Y) { t_raw_y = e->value; t_moved = 1; }
        } else if (e->type == EV_KEY && e->code == BTN_TOUCH) {
            t_btn = e->value != 0;
        }
    }
    return 0;
}

/* ---- VNC viewers: Samkoon's vncserver (docs/vnc.md) turns a viewer's mouse into input events
 * on a virtual device it creates when it starts, named "Generic VNC Input" (event1 on the
 * SK-102QS-G, but the number is whatever was free). A click arrives as ABS_X / ABS_Y in screen
 * pixels, BTN_TOUCH 1, SYN, then BTN_TOUCH 0, SYN: no calibration and no averaging.
 * The device comes and goes with the server, so hk_main() looks for it every 2 s while it is
 * missing and drops it on a read error. Its presses go to the same callbacks as the panel's;
 * while one source is pressed, a press from the other is ignored.
 * The kernel passes an ABS_X / ABS_Y on only when the value changed, so two clicks in the same
 * row bring no ABS_Y for the second: the position is read back from the device when it is
 * opened (a program started after the last click would otherwise take y = 0). */
#define HK_VNC_NAME "VNC Input"
#define HK_VNC_RESCAN_MS 2000

HK struct input_absinfo hk_vx, hk_vy;
HK int v_x, v_y, v_btn, v_moved, v_dropped;

/* A VNC coordinate is already a pixel. The device says its range is 0..4095 on the SK-102QS-G,
 * but the server writes screen pixels into it (a click at the bottom-right corner reads
 * 1023, 599), so the range is logged and not used. */
static inline int vnc_px(int v, int size) { return v < 0 ? 0 : v >= size ? size - 1 : v; }

/* The device's current position and button, read from the driver. */
HK void vnc_input_resync(int fd)
{
    if (ioctl(fd, EVIOCGABS(ABS_X), &hk_vx) < 0) memset(&hk_vx, 0, sizeof hk_vx);
    if (ioctl(fd, EVIOCGABS(ABS_Y), &hk_vy) < 0) memset(&hk_vy, 0, sizeof hk_vy);
    v_x = vnc_px(hk_vx.value, W);
    v_y = vnc_px(hk_vy.value, H);
    unsigned char keys[KEY_MAX / 8 + 1];
    memset(keys, 0, sizeof keys);
    if (ioctl(fd, EVIOCGKEY(sizeof keys), keys) >= 0)
        v_btn = ((keys[BTN_TOUCH / 8] >> (BTN_TOUCH % 8)) | (keys[BTN_LEFT / 8] >> (BTN_LEFT % 8))) & 1;
}

/* The VNC input device, opened non-blocking, or -1 when no VNC server is running. */
HK int vnc_input_open(void)
{
    for (int i = 0; i < 16; i++) {
        char path[32], name[80];
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        memset(name, 0, sizeof name);
        if (ioctl(fd, EVIOCGNAME(sizeof name - 1), name) >= 0 && strstr(name, HK_VNC_NAME)) {
            v_down = v_moved = v_dropped = 0;
            vnc_input_resync(fd);
            v_btn = 0;                 /* a press already under way is not ours: wait for the next */
            printf("%s: VNC input on %s (range x %d..%d, y %d..%d, at %d %d)\n", hk_name, path,
                   hk_vx.minimum, hk_vx.maximum, hk_vy.minimum, hk_vy.maximum, v_x, v_y);
            return fd;
        }
        close(fd);
    }
    return -1;
}

/* Read the VNC device's events and call the callbacks. 0, or -1 when the device is gone. */
HK int vnc_input_read(int fd, const HkTouch *cb)
{
    struct input_event ev[64];
    ssize_t n = read(fd, ev, sizeof ev);
    if (n < 0) return errno == EINTR || errno == EAGAIN ? 0 : -1;
    if (n == 0) return -1;
    for (int i = 0; i < (int)(n / (ssize_t)sizeof ev[0]); i++) {
        const struct input_event *e = &ev[i];
        if (e->type == EV_SYN && e->code == SYN_DROPPED) { v_dropped = 1; continue; }
        if (e->type == EV_SYN && e->code == SYN_REPORT) {
            if (v_dropped) { vnc_input_resync(fd); v_dropped = 0; v_moved = 1; }
            if (v_btn && !v_down) {
                if (!t_down) { v_down = 1; if (cb->down) cb->down(v_x, v_y); }   /* else the panel holds it */
            } else if (v_btn && v_down && v_moved) {
                if (cb->move) cb->move(v_x, v_y);
            } else if (!v_btn && v_down) {
                v_down = 0;
                if (cb->up) cb->up(v_x, v_y);
            }
            v_moved = 0;
        } else if (v_dropped) {
            continue;
        } else if (e->type == EV_ABS) {
            if (e->code == ABS_X) { v_x = vnc_px(e->value, W); v_moved = 1; }
            else if (e->code == ABS_Y) { v_y = vnc_px(e->value, H); v_moved = 1; }
        } else if (e->type == EV_KEY && (e->code == BTN_TOUCH || e->code == BTN_LEFT)) {
            v_btn = e->value != 0;
        }
    }
    return 0;
}

/* The VNC server went away mid-press: finish the press where it was. */
HK void vnc_input_lost(const HkTouch *cb)
{
    if (v_down) { v_down = 0; if (cb->up) cb->up(v_x, v_y); }
    v_btn = 0;
}

/* ---- injection: write a tap or a drag into the touch device (testing without a finger) */
#define HK_INJECT_USAGE "--tap X Y | --hold X Y MS | --drag X1 Y1 X2 Y2"
HK int hk_is_inject(const char *opt) { return !strcmp(opt, "--tap") || !strcmp(opt, "--hold") || !strcmp(opt, "--drag"); }

HK int hk_emit(int fd, int type, int code, int value)
{
    struct input_event e;
    memset(&e, 0, sizeof e);
    e.type = (unsigned short)type; e.code = (unsigned short)code; e.value = value;
    return write(fd, &e, sizeof e) == (ssize_t)sizeof e ? 0 : -1;
}

/* --tap X Y, --hold X Y MS, or --drag X1 Y1 X2 Y2 (20 steps, 20 ms apart). */
HK int touch_inject(int argc, char **argv)
{
    int drag = strcmp(argv[1], "--drag") == 0, hold = strcmp(argv[1], "--hold") == 0;
    if (argc != (drag ? 6 : hold ? 5 : 4)) { fprintf(stderr, "usage: %s " HK_INJECT_USAGE "\n", hk_name); return 2; }
    int p[4];
    for (int i = 0; i < argc - 2; i++) p[i] = atoi(argv[i + 2]);
    if (!hk_have_cal && fb_open() < 0) return 1;
    int fd = touch_open(O_RDWR);
    if (fd < 0) return 1;
    int pressure = hk_ap.maximum > 0 ? hk_ap.maximum / 2 : 100, steps = drag ? 20 : 0, err = 0;
    for (int s = 0; s <= steps; s++) {
        int sx = drag ? p[0] + (p[2] - p[0]) * s / steps : p[0];
        int sy = drag ? p[1] + (p[3] - p[1]) * s / steps : p[1];
        int rx, ry;
        if (to_raw(sx, sy, &rx, &ry) < 0) { fprintf(stderr, "cannot invert the calibration\n"); close(fd); return 1; }
        err |= hk_emit(fd, EV_ABS, ABS_X, rx);
        err |= hk_emit(fd, EV_ABS, ABS_Y, ry);
        if (s == 0) { err |= hk_emit(fd, EV_ABS, ABS_PRESSURE, pressure); err |= hk_emit(fd, EV_KEY, BTN_TOUCH, 1); }
        err |= hk_emit(fd, EV_SYN, SYN_REPORT, 0);
        usleep(20000);
    }
    usleep(hold && p[2] > 0 ? (useconds_t)p[2] * 1000 : 60000);
    err |= hk_emit(fd, EV_ABS, ABS_PRESSURE, 0);
    err |= hk_emit(fd, EV_KEY, BTN_TOUCH, 0);
    err |= hk_emit(fd, EV_SYN, SYN_REPORT, 0);
    close(fd);
    if (err) { perror("write " TOUCH_DEV); return 1; }
    return 0;
}

#endif
