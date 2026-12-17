# Touch input

The panel is resistive, read by an **ADS7846** controller, single touch, at
`/dev/input/event0`. Everything below is in
`kit/hk_touch.h`.

A VNC viewer is a second pointer, on the VNC server's own input device: see
[vnc.md](vnc.md) → Operating the panel from a viewer.

## The events

An app reads `struct input_event` records (16 bytes each on this 32-bit kernel):

- a touch: `ABS_X`, `ABS_Y`, `ABS_PRESSURE`, `BTN_TOUCH 1`, `SYN_REPORT`
- a move: a new `ABS_X` and/or `ABS_Y`, `SYN_REPORT`
- a release: `ABS_PRESSURE 0`, `BTN_TOUCH 0`, `SYN_REPORT`

`ABS_X` / `ABS_Y` run 0–4095 and pressure 0–1000. An axis that did not change is not sent,
so keep the last value of each.

## Raw readings are not pixels

Map them as the stock HMI does (tslib's `linear` module) with the seven integers in
**`/etc/pointercal`** (a link to `/samkoon/pointercal`):

```
x = (a2 + a0*rx + a1*ry) / a6        y = (a5 + a3*rx + a4*ry) / a6
```

On the SK-102QS-G the axes are **swapped and flipped**: screen X follows raw Y and screen Y
follows raw X. Each unit is calibrated separately, so **read the file at start-up and never
hard-code the numbers**. `load_calibration()` and `to_screen()` in the kit do this.

tslib also filters the noisy panel (`pthres`, `variance`, `dejitter`). The kit averages the
last 4 raw samples instead.

## Accuracy

Measured by finger on the SK-102QS-G, one tap per cross: every tap landed 9–20 px
(1.3–3 mm) from its cross, in no common direction, which is as precise as a fingertip. The
unit's calibration was right.

- Make touch targets **at least 60 px (about 9 mm)**. The examples' buttons are much larger.
- Treat a button as pressed when the finger is **released on the button it went down on**,
  as the kit's examples do. A finger that slides off cancels.
- A light drag presses at about 200–350 (a tap at 430–550 of 1000) and wobbles by a few
  pixels at the end of a stroke; the 4-sample average keeps it smooth.

## The callbacks

```c
static void on_down(int x, int y) { ... }     /* screen pixels */
static void on_move(int x, int y) { ... }     /* may be NULL */
static void on_up(int x, int y)   { ... }     /* the last position while down */

static HkApp app = { ..., .touch = { on_down, on_move, on_up } };
```

`hk_main()` calls them on the UI thread between ticks, so the UI needs no locking. With
`.dim_after_s` set, the touch that wakes a dimmed screen does not reach them
([panel.md](panel.md)).

## Tapping without a finger

evdev accepts events **written into** `/dev/input/event0` and hands them to every reader as
if the panel had sent them. Every kit app takes:

```
./app --tap X Y               a tap at screen pixel X, Y
./app --drag X1 Y1 X2 Y2      a drag
```

They invert the unit's calibration, write the raw events, and exit; the running copy of the
app receives the touch. Check the result with a screenshot or a pixel read
([testing.md](testing.md)). This tests everything except the panel itself and the accuracy
of its calibration, which take a finger.

A person using the panel at the same time also produces touches: read the app's log
(`down X Y`, `up X Y` lines) before concluding that an injected tap went wrong.
