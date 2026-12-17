# The panel itself: screen off when idle, the buzzer

`kit/hk_panel.h` switches the backlight off when nobody touches the screen, lights it again at
a touch, and sounds the buzzer. `examples/panel` is a settings page that uses all of it.

**Status, 2026-12-17, SK-102QS-G**: works, confirmed by a person at the panel: the beep on each
button, the screen dark at once and after 10 s, and lit again by a touch that presses nothing.

## Use

```c
static HkApp app = {
    ...,
    .screen_off_s = 60,    /* backlight off after 60 s without a touch; 0 = never */
};

panel_beep(50);            /* beep for 50 ms (10 to 2000, in steps of 10); returns at once */
panel_off();               /* backlight off now, e.g. to wipe the glass */
panel_wake("an alarm");    /* light a dark screen; the text goes into the log */
```

The app may change `app.screen_off_s` while it runs.

- **The touch that wakes a dark screen is not passed to the app.** The person could not see the
  button under the finger. The next touch works as usual.
- **A VNC viewer's click wakes the screen and is passed on**: the viewer's picture is the
  framebuffer, which never goes dark, so the viewer saw the button.
- **There is no brightness to set on the SK-102QS-G.** The backlight is on or off.
- **The program keeps running while the screen is dark**: the PLC is still read. Call
  `panel_wake()` when an alarm appears, or nobody will see it.
- **Nothing is stored.** Save the settings with `kit/hk_store.h` if they must survive a restart.

## How it works on the SK-102QS-G

Both are ioctls on `/dev/samdraw_gpio`:

| What | Request | Argument |
|---|---|---|
| Backlight | `0xfd06` | `0x40000000` on, `0` off |
| Buzzer on, off | `0xfd03` | `0x40000000` on, `0` off |
| A beep that ends by itself | `0xfd03` | `0x80000000` + (N × `0x8000`): on for N × 10 ms |

**The buzzer needs its tone set first**, once after each boot, or the request is accepted and
nothing sounds. The tone is PWM channel 0:

```sh
cd /sys/class/pwm/pwmchip0; [ -d pwm0 ] || echo 0 > export
echo 333333 > pwm0/period         # 3 kHz
echo 99999 > pwm0/duty_cycle      # 30 %
```

`panel_beep()` does this at the first beep. `#define HK_TONE_HZ` before including the kit
changes the pitch; only 3000 has been listened to.

**An accepted command proves nothing.** The first version of this page dimmed the screen through
PWM channel 1: every value was accepted and read back, the test passed, and the light did not
change. Only channel 0 is wired to a pin. Before you trust a channel, look at the chip's
wiring list, one entry of four bytes per channel, where `00 00 ff ff` means not connected:

```sh
hexdump -C /sys/firmware/devicetree/base/soc/pwm/pad-ctrl
# 00 00 00 31 00 00 ff ff 00 00 ff ff 00 00 ff ff     -> channel 0 on pin 49, the others nowhere
```

**Check another model before using this there**, with a person at the panel. Where the device is
missing, the kit says so once in the log and the app runs on.

## When the program stops

A dark screen looks like a dead panel, so a program must not leave one behind:

- `killall APP` (SIGTERM) lights the screen at once.
- After a crash it stays dark until the launcher restarts the program: 2.3 s, measured with
  SIGKILL. `hk_main()` lights it at the start, also in an app that never switches it off.
- A beep ends by itself, in the kernel.

## Test

`tests/panel-wake.json` waits for the screen to switch off, taps the M100 button, requires that
nothing was written, taps again and requires M100 = 1 in the PLC ([testing.md](testing.md)). It
cannot see the light, and a screenshot of a dark screen looks normal. The backlight's pin shows
what was asked for: `grep gpio-52 /sys/kernel/debug/gpio` (`hi` = lit, `lo` = dark). For the light
and the sound themselves, somebody has to look and listen.
