/*
 * hk_panel.h - the panel itself: the screen off when nobody touches it, and the buzzer.
 *
 *   in HkApp:  .screen_off_s = 60   switch the backlight off after 60 s without a touch (0 = never)
 *   anywhere:  panel_beep(50)       beep for 50 ms; returns at once
 *              panel_off()          switch the backlight off now; a touch lights it again
 *              panel_wake("...")    light the screen again, e.g. for a new alarm
 *
 * The touch that wakes a dark screen is NOT passed to the app, because the person could not see
 * what was under the finger. A VNC viewer's click wakes the screen too, but it is passed on: the
 * viewer's own picture never goes dark.
 *
 * Found on the SK-102QS-G (docs/panel.md): the backlight is a pin that is on or off, so there is
 * no brightness to set. The buzzer is PWM channel 0, the only channel wired to a pin, and it
 * stays silent until its tone has been set. Both are switched with an ioctl on
 * /dev/samdraw_gpio. Check both on another model before using this there. Where they are
 * missing, the calls return -1 and the app runs on.
 *
 * A dark screen looks like a dead panel, so it may not be left behind by a program that stops:
 * SIGTERM (killall) lights it, and hk_main() lights it at the start, which covers a crash once
 * the launcher has restarted the program. A beep ends by itself, in the kernel.
 */
#ifndef HK_PANEL_H
#define HK_PANEL_H
#include "hk_base.h"

#define HK_GPIO_DEV   "/dev/samdraw_gpio"
#define HK_IOC_BUZZER 0xfd03
#define HK_IOC_LIGHT  0xfd06
#define HK_PIN_ON     0x40000000UL
#define HK_PIN_OFF    0UL
#define HK_PIN_FOR(ms) (0x80000000UL | (unsigned long)(((ms) + 9) / 10) << 15)   /* on, then off by itself */

#ifndef HK_TONE_CHIP
#define HK_TONE_CHIP  "/sys/class/pwm/pwmchip0"
#define HK_TONE_CH    "0"
#endif
#ifndef HK_TONE_HZ
#define HK_TONE_HZ    3000     /* the stock runtime's tone, 30 % duty */
#endif

HK int pn_gpio = -1;                    /* /dev/samdraw_gpio, -1 = not open */
HK int pn_dark, pn_swallow;
HK long long pn_active;                 /* the last touch */

HK void pn_term(int sig)                /* only async-signal-safe calls in here */
{
    if (pn_gpio >= 0) ioctl(pn_gpio, HK_IOC_LIGHT, HK_PIN_ON);
    _exit(128 + sig);
}

/* Open the device. 0, or -1 (said once in the log) when this unit has none. */
HK int pn_open(void)
{
    static int tried;
    if (pn_gpio >= 0) return 0;
    if (tried) return -1;
    tried = 1;
    pn_gpio = open(HK_GPIO_DEV, O_RDONLY | O_CLOEXEC);
    if (pn_gpio < 0) { printf("%s: panel: no " HK_GPIO_DEV ", so no beep and no screen-off\n", hk_name); return -1; }
    struct sigaction a;
    memset(&a, 0, sizeof a);
    a.sa_handler = pn_term;
    sigaction(SIGTERM, &a, NULL);
    sigaction(SIGINT, &a, NULL);
    return 0;
}

HK int pn_write(const char *path, const char *text)
{
    int fd = open(path, O_WRONLY | O_CLOEXEC), r = -1;
    if (fd < 0) return -1;
    if (write(fd, text, strlen(text)) == (ssize_t)strlen(text)) r = 0;
    close(fd);
    return r;
}

/* Give the buzzer its tone, once. Without it the buzzer's ioctl is accepted and nothing sounds. */
HK int pn_tone(void)
{
    static int state;                   /* 0 = not tried, 1 = set, -1 = not possible */
    char period[16], duty[16];
    if (state) return state > 0 ? 0 : -1;
    if (access(HK_TONE_CHIP "/pwm" HK_TONE_CH, F_OK) < 0) pn_write(HK_TONE_CHIP "/export", HK_TONE_CH);
    snprintf(period, sizeof period, "%d", 1000000000 / HK_TONE_HZ);
    snprintf(duty, sizeof duty, "%d", 1000000000 / HK_TONE_HZ * 3 / 10);
    pn_write(HK_TONE_CHIP "/pwm" HK_TONE_CH "/duty_cycle", "0");    /* a period below the old duty is refused */
    state = pn_write(HK_TONE_CHIP "/pwm" HK_TONE_CH "/period", period) == 0
         && pn_write(HK_TONE_CHIP "/pwm" HK_TONE_CH "/duty_cycle", duty) == 0 ? 1 : -1;
    if (state < 0) printf("%s: panel: no tone channel at " HK_TONE_CHIP ", so no beep\n", hk_name);
    return state > 0 ? 0 : -1;
}

/* Beep for ms (1..2000, in steps of 10). Returns at once; the kernel ends the beep. */
HK int panel_beep(int ms)
{
    if (ms < 1) return 0;
    if (pn_open() < 0 || pn_tone() < 0) return -1;
    if (ioctl(pn_gpio, HK_IOC_BUZZER, HK_PIN_FOR(ms > 2000 ? 2000 : ms)) < 0) { perror("buzzer"); return -1; }
    return 0;
}

HK int pn_light(int on)
{
    if (pn_open() < 0) return -1;
    if (ioctl(pn_gpio, HK_IOC_LIGHT, on ? HK_PIN_ON : HK_PIN_OFF) < 0) { perror("backlight"); return -1; }
    return 0;
}

/* Light the screen again. `why` goes into the log. Also starts the idle time again. */
HK void panel_wake(const char *why)
{
    pn_active = now_ms();
    if (!pn_dark) return;
    pn_dark = 0;
    pn_light(1);
    printf("%s: panel: screen on, woken by %s\n", hk_name, why);
}

/* The same from another thread (the alarms'): the main loop does it at its next turn, within 1 s. */
HK const char *volatile pn_wake_why;
HK void panel_wake_soon(const char *why) { pn_wake_why = why; }

/* Switch the backlight off now, e.g. to wipe the glass. 0, or -1 when this unit cannot. */
HK int panel_off(void)
{
    if (pn_dark) return 0;
    if (pn_light(0) < 0) return -1;
    pn_dark = 1;
    return 0;
}

/* ---- used by hk_main() */

/* At the start: light the screen, which a program that crashed may have left dark. */
HK void pn_start(void)
{
    pn_active = now_ms();
    if (access(HK_GPIO_DEV, F_OK) == 0) pn_light(1);
}

/* Due work; returns the ms until the next (or `wait`, if that is sooner). `held` = a finger is down. */
HK long long pn_poll(long long wait, int off_s, int held)
{
    long long t = now_ms();
    if (pn_wake_why) { panel_wake(pn_wake_why); pn_wake_why = NULL; }
    if (held) pn_active = t;
    if (off_s <= 0 || pn_dark) return wait;
    long long due = pn_active + off_s * 1000LL;
    if (t < due) return due - t < wait ? due - t : wait;
    if (panel_off() < 0) pn_active = t;              /* not possible: try again after the next idle time */
    else printf("%s: panel: screen off after %d s without a touch\n", hk_name, off_s);
    return wait;
}

#endif
