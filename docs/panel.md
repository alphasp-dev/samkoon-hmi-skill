# The panel itself: brightness, dimming, the buzzer

`kit/hk_panel.h` sets the backlight's brightness, dims the screen when nobody touches it, and
sounds the buzzer. `examples/panel` is a settings page that uses all three.

**Status, 2026-12-17, SK-102QS-G**: the unit accepts every command below, and the wake touch
passes its test. Nobody has yet stood in front of the panel to say how dark each step looks
and how loud the beep is.

## Use

```c
static HkApp app = {
    ...,
    .light = 100,          /* brightness in use, percent (0 = 100) */
    .dim_after_s = 60,     /* dim after 60 s without a touch; 0 = never */
    .dim_to = 10,          /* brightness while dimmed, percent (0 = 10) */
};

panel_light(70);           /* change the brightness now, 5 to 100 % */
panel_beep(30);            /* beep for 30 ms; returns at once */
panel_wake("an alarm");    /* light a dimmed screen; the text goes into the log */
```

The app may change `app.dim_after_s` and `app.dim_to` while it runs. An app that sets none of
these fields leaves the backlight as the unit booted it, at full.

- **The touch that wakes a dimmed screen is not passed to the app.** The person could not see
  the button under the finger. The next touch works as usual.
- **A VNC viewer's click wakes the screen and is passed on**: the viewer's picture is the
  framebuffer, which is never dimmed, so the viewer saw the button.
- **5 % is the lowest** `panel_light()` goes. A fully dark panel looks like a dead one.
- **Nothing is stored.** Save the settings yourself if they must survive a restart.

## How it works on the SK-102QS-G

| What | Where |
|---|---|
| Brightness | PWM channel 1: `/sys/class/pwm/pwmchip0/pwm1/duty_cycle`, 0 to 200000 (the period, 5 kHz). It runs at full from boot |
| Buzzer | ioctl `0xfd03` on `/dev/samdraw_gpio`: `0x40000000` on, `0` off |

By hand, from a shell on the unit:

```sh
cd /sys/class/pwm/pwmchip0; [ -d pwm1 ] || echo 1 > export
echo 40000 > pwm1/duty_cycle      # 20 %
echo 200000 > pwm1/duty_cycle     # full again
```

- The kernel logs two lines for every change, so set steps. A smooth fade would fill the log.
- **Check another model before using this there**: channel 1 may drive something else. Where
  the channel or the device is missing, the kit says so once in the log and the app runs on.

## When the program stops

A dark screen looks like a dead panel, and nothing we know of stops the buzzer except the
`off` request. So:

- `killall APP` (SIGTERM) sets the brightness to full and the buzzer off before the program ends.
- A crash leaves them as they were until the launcher restarts the program, about 2 s later.
  `hk_main()` sets both again at the start, also in an app that uses neither.

Checked by killing a program with SIGKILL while the screen was dimmed and the buzzer on: the
brightness stayed at 10 % until the next start, then read full.

## Test

`tests/panel-wake.json` dims the screen, taps the M100 button, requires that nothing was
written, taps again and requires M100 = 1 in the PLC ([testing.md](testing.md)). A screenshot
does not show the brightness: read `duty_cycle` for that.
