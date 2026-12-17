/*
 * hk_panel.h - the panel itself: brightness, dimming when nobody touches it, the buzzer.
 *
 *   in HkApp:  .light = 80          brightness in percent while in use (0 = leave it at 100)
 *              .dim_after_s = 60    dim after 60 s without a touch (0 = never)
 *              .dim_to = 10         brightness while dimmed (0 = 10 %)
 *   anywhere:  panel_light(50)      set the brightness in use, now
 *              panel_beep(30)       beep for 30 ms; returns at once
 *              panel_wake("...")    light the screen again, e.g. for a new alarm
 *
 * The touch that wakes a dimmed screen is NOT passed to the app, because the person could not
 * see what was under the finger. A VNC viewer's click wakes the screen too, but it is passed
 * on: the viewer's own picture is never dimmed.
 *
 * Found on the SK-102QS-G: the backlight is PWM channel 1 (5 kHz, full duty from boot), and the
 * buzzer is an ioctl on /dev/samdraw_gpio. On another model check both before using this
 * (docs/panel.md): channel 1 could drive something else there. Where they are missing, every
 * call here returns -1 and the app runs on.
 *
 * Neither may be left behind by a program that stops: a dark screen looks like a dead panel, and
 * only the off request is known to stop the buzzer. SIGTERM (killall) restores both, and hk_main() sets both
 * again at the start, which covers a crash once the launcher has restarted the program.
 */
#ifndef HK_PANEL_H
#define HK_PANEL_H
#include "hk_base.h"

#ifndef HK_LIGHT_CHIP
#define HK_LIGHT_CHIP "/sys/class/pwm/pwmchip0"
#define HK_LIGHT_CH   "1"
#endif
#define HK_LIGHT_PWM  HK_LIGHT_CHIP "/pwm" HK_LIGHT_CH
#define HK_GPIO_DEV   "/dev/samdraw_gpio"
#define HK_IOC_BUZZER 0xfd03
#define HK_BUZZER_ON  0x40000000UL
#define HK_LIGHT_MIN  5        /* percent: never fully dark, which would look like a dead panel */

HK int pn_duty = -1, pn_gpio = -1;      /* open files, -1 = not available */
HK int pn_period, pn_light = 100, pn_dimmed, pn_swallow;
HK long long pn_active, pn_beep_off;    /* the last touch; when to stop the buzzer (0 = silent) */

HK void pn_term(int sig)                /* only async-signal-safe calls in here */
{
    char s[12];
    int n = 0, v = pn_period;
    if (pn_gpio >= 0) ioctl(pn_gpio, HK_IOC_BUZZER, 0);
    if (pn_duty >= 0 && v > 0) {
        char r[12];
        while (v) { r[n++] = (char)('0' + v % 10); v /= 10; }
        for (int i = 0; i < n; i++) s[i] = r[n - 1 - i];
        if (pwrite(pn_duty, s, (size_t)n, 0) < 0) _exit(127);
    }
    _exit(128 + sig);
}

HK void pn_on_term(void)
{
    struct sigaction a;
    memset(&a, 0, sizeof a);
    a.sa_handler = pn_term;
    sigaction(SIGTERM, &a, NULL);
    sigaction(SIGINT, &a, NULL);
}

HK int pn_read_int(const char *path)
{
    int v = -1;
    FILE *f = fopen(path, "r");
    if (f) { if (fscanf(f, "%d", &v) != 1) v = -1; fclose(f); }
    return v;
}

/* Open the backlight channel. 0, or -1 (said once in the log) when this unit has none. */
HK int pn_open_light(void)
{
    static int tried;
    if (pn_duty >= 0) return 0;
    if (tried) return -1;
    tried = 1;
    if (access(HK_LIGHT_PWM, F_OK) < 0) {
        int fd = open(HK_LIGHT_CHIP "/export", O_WRONLY | O_CLOEXEC);
        if (fd >= 0) { if (write(fd, HK_LIGHT_CH, strlen(HK_LIGHT_CH)) < 0) perror("export " HK_LIGHT_PWM); close(fd); }
    }
    pn_period = pn_read_int(HK_LIGHT_PWM "/period");
    if (pn_period > 0) pn_duty = open(HK_LIGHT_PWM "/duty_cycle", O_WRONLY | O_CLOEXEC);
    if (pn_duty < 0) { printf("%s: panel: no backlight control at " HK_LIGHT_PWM "\n", hk_name); return -1; }
    pn_on_term();
    return 0;
}

/* Each write makes the kernel log two lines, so change the brightness in steps, never as a fade. */
HK int pn_set(int pct)
{
    char s[16];
    if (pn_open_light() < 0) return -1;
    int n = snprintf(s, sizeof s, "%lld", (long long)pn_period * pct / 100);
    if (pwrite(pn_duty, s, (size_t)n, 0) != n) { perror("write " HK_LIGHT_PWM "/duty_cycle"); return -1; }
    return 0;
}

/* Light the screen again. `why` goes into the log. Also starts the idle time again. */
HK void panel_wake(const char *why)
{
    pn_active = now_ms();
    if (!pn_dimmed) return;
    pn_dimmed = 0;
    pn_set(pn_light);
    printf("%s: panel: woken by %s, %d %%\n", hk_name, why, pn_light);
}

/* The brightness in use, HK_LIGHT_MIN..100 %. 0, or -1 when it cannot be set. */
HK int panel_light(int pct)
{
    pn_light = pct < HK_LIGHT_MIN ? HK_LIGHT_MIN : pct > 100 ? 100 : pct;
    if (pn_dimmed) return 0;                         /* used at the next wake */
    if (pn_set(pn_light) < 0) return -1;
    printf("%s: panel: light %d %%\n", hk_name, pn_light);
    return 0;
}

/* Beep for ms (1..2000). Returns at once; hk_main()'s loop turns the buzzer off. */
HK int panel_beep(int ms)
{
    static int tried;
    if (ms < 1) return 0;
    if (pn_gpio < 0) {
        if (tried) return -1;
        tried = 1;
        pn_gpio = open(HK_GPIO_DEV, O_RDONLY | O_CLOEXEC);
        if (pn_gpio < 0) { printf("%s: panel: no buzzer at " HK_GPIO_DEV "\n", hk_name); return -1; }
        pn_on_term();
    }
    if (ioctl(pn_gpio, HK_IOC_BUZZER, HK_BUZZER_ON) < 0) { perror("buzzer"); return -1; }
    pn_beep_off = now_ms() + (ms > 2000 ? 2000 : ms);
    return 0;
}

/* ---- used by hk_main() */

/* At the start: undo what a program that crashed may have left, then the app's own brightness. */
HK void pn_start(int light, int dim_after_s)
{
    int fd = open(HK_GPIO_DEV, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) { ioctl(fd, HK_IOC_BUZZER, 0); close(fd); }
    pn_active = now_ms();
    if (light > 0 || dim_after_s > 0 || access(HK_LIGHT_PWM, F_OK) == 0) panel_light(light > 0 ? light : 100);
}

/* Due work; returns the ms until the next (or `wait`, if that is sooner). `held` = a finger is down. */
HK long long pn_poll(long long wait, int dim_after_s, int dim_to, int held)
{
    long long t = now_ms();
    if (pn_beep_off) {
        if (t >= pn_beep_off) { ioctl(pn_gpio, HK_IOC_BUZZER, 0); pn_beep_off = 0; }
        else if (pn_beep_off - t < wait) wait = pn_beep_off - t;
    }
    if (held) pn_active = t;
    if (dim_after_s > 0 && !pn_dimmed) {
        long long due = pn_active + dim_after_s * 1000LL;
        if (t >= due) {
            int to = dim_to > 0 ? dim_to : 10;
            if (to > pn_light) to = pn_light;
            pn_dimmed = 1;                           /* also when it cannot be set: no retry every loop */
            if (pn_set(to) == 0) printf("%s: panel: dimmed to %d %% after %d s without a touch\n", hk_name, to, dim_after_s);
            else pn_dimmed = 0, pn_active = t;
        } else if (due - t < wait) wait = due - t;
    }
    return wait;
}

#endif
