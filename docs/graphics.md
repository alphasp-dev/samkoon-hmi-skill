# hmikit: writing a screen

`kit/` is header-only C. An app is **one `.c` file** that includes `kit/hk.h`, fills in an
`HkApp` and calls `hk_main()`. Every kit function is `static`, so there is nothing to link
and unused functions cost nothing. `build.ps1` compiles it ([toolchain.md](toolchain.md)).

| Header | What |
|---|---|
| `hk_base.h` | includes, the palette, `now_ms()` |
| `hk_gfx.h` | `/dev/fb0`, the back buffer, anti-aliased shapes, panels, images, the page |
| `hk_text.h` | a 5 × 7 bitmap font, 7-segment numerals |
| `hk_font.h` | Sarabun, a TrueType font with Thai, from UTF-8 (opt-in: `HK_SARABUN`) |
| `hk_touch.h` | touch events and calibration, tap injection ([touch.md](touch.md)) |
| `hk_panel.h` | the screen off when nobody touches it, the buzzer ([panel.md](panel.md)) |
| `hk_plc.h` | the Modbus master and the local copy of PLC addresses ([modbus.md](modbus.md)) |
| `hk_process.h` | gauge, pipes with flow, pump, valve, tank |
| `hk_3d.h` | the software 3D renderer ([3d.md](3d.md)) |
| `hk_app.h` | `hk_main()`: the command line, the screen, the PLC, the touch loop |

## The smallest app

[`examples/minimal/minimal.c`](../examples/minimal/minimal.c): one lamp that shows M100;
a tap on it toggles M100. Its parts:

```c
static const HkBlock WATCH[] = { { 'M', 100, 1 } };
static int shown = -1;                          /* what the lamp shows now */

static int setup(void) { return plc_watch(WATCH, 1); }     /* what the PLC thread polls */

static void draw(void)                          /* the whole screen, once */
{
    bg_reset();                                 /* start from the empty page */
    text_c(W / 2, LY - 70, "M100", 4, C_TEXT);  /* static parts ... */
    bg_capture();                               /* ... become the background */
    shown = -1;
    present_all();
}

static int tick(void)                           /* redraw only what changed */
{
    int v = 0, now = get_bit((Addr){ 'M', 100 }, &v) ? v : 2;     /* 2 = unknown */
    if (now != shown) {
        restore_bg(LX, LY, LS, LS);
        if (now == 2) ring(LX + LS / 2, LY + LS / 2, 80, 3, C_S300);
        else disc_aa(LX + LS / 2, LY + LS / 2, 80, now ? C_T500 : C_S200);
        present(LX, LY, LS, LS);
        shown = now;
    }
    return 100;                                 /* ms until the next tick */
}

static HkApp app = { .name = "minimal", .setup = setup, .draw = draw, .tick = tick,
                     .touch = { on_down, NULL, on_up } };
int main(int argc, char **argv) { return hk_main(argc, argv, &app); }
```

`on_down` remembers whether the finger went down on the lamp, and `on_up` writes M100 only
if it is released there too. Build it with `.\build.ps1 examples\minimal\minimal.c` and run
it with `--local` (no PLC) or `--tcp IP:PORT`.

`hk_main()` handles the command line (the PLC options, `--probe`, `--tap`, `--drag`, then
your `option` callback), opens the screen and the touch device, calls `setup`, starts the
PLC thread, calls `draw`, then loops: it sleeps in `poll()` on the touch device until the
next tick is due, calls the touch callbacks as events arrive, and calls `tick` when due.
Everything runs on one thread except the PLC link, so the UI needs no locking.

`w` / `h` are the screen the layout was drawn for. On a panel of another size the app shows a
message saying so and waits, rather than drawing off the edge (and rather than being
restarted every 2 s by the launcher loop). Use `0` for a layout that adapts.

## Drawing: the back buffer and `present`

Every draw call writes into the back buffer **`px`** (`W × H`, one `uint32_t` per pixel,
`0xAARRGGBB`, made with `RGB(r, g, b)`). **`present(x, y, w, h)`** copies one rectangle to
`/dev/fb0`. Draw a region completely, then present it, and the panel never shows a
half-drawn control. While `present_hold` is set nothing is copied: set it while a whole
screen is rebuilt, then clear it and `present_all()`, so the panel changes in one step.

Two full-screen images sit behind the drawing:

- **`pageimg`**: the empty page (flat steel, a vignette, a faint hex grid), built once.
- **`bgimg`**: the page plus the current screen's static parts. `bg_reset()` copies the page
  into `px`, you draw labels, panels, dials and pipe casings, and `bg_capture()` stores the
  result. A dynamic part then starts with **`restore_bg(rect)`**, which puts its static
  background back, draws itself and presents its rectangle. Nothing is ever drawn twice over
  itself, so anti-aliased edges stay clean.

Coordinates are pixels, (0, 0) top-left, an integer coordinate is a pixel centre. Angles are
radians, clockwise from 3 o'clock (y grows downwards).

**Redraw only on change.** Keep what is on the screen (a value, a string) and redraw when the
new one differs; return a long tick (50–100 ms) when idle and 16–33 ms only while something
moves. The showcase on its CONTROLS tab, polling the PLC 10 times a second, used 2.3 % of
the CPU in a `top` sample.

## Shapes

| Function | Draws |
|---|---|
| `fill`, `frame` | a rectangle, its outline |
| `blend_span`, `blend_px`, `mix` | blending with a coverage 0–255 |
| `disc_aa`, `ring` | an anti-aliased disc, ring |
| `line_aa`, `arc_aa` | an anti-aliased line or arc of any thickness |
| `convex_aa` | an anti-aliased convex polygon |
| `rrect_fill`, `rrect_line` | a rounded rectangle with a vertical gradient, its outline |
| `chamfer_fill`, `chamfer_line`, `chamfer_glow`, `card` | a panel with a cut corner, its edge, a glow, a finished card |
| `corners` | corner brackets |
| `led` | a lamp with core, rim and halo |
| `restore_disc` | restore a disc of the background (a needle hub, a lamp) |
| `image(x, y, &IMG)` | an image compiled into the program, blended by its alpha (below) |

## Text

- `text(x, y, "LABEL", scale, colour)`, `text_c` (centred on x), `text_r` (right edge at x),
  `tw(s, scale)` = the width. y is the top of the capitals, which are 7 × scale pixels tall.
  By default a 5 × 7 bitmap font, one cell = 6 × 8 × scale pixels, ASCII only, lower case
  drawn as upper case.
- **Sarabun, with Thai**: `#define HK_SARABUN` before `#include "hk.h"` and the same
  `text()` calls draw with Sarabun, anti-aliased, from UTF-8 strings, so Thai works:
  `text(24, 68, "BIT LAMP · ไฟแสดงสถานะบิต", 2, C_S400)`. The geometry stays: capitals are
  still 7 × scale pixels tall (the font is drawn at 10 × scale pixels), and scale 3 and up is
  bold. Widths differ from the bitmap font's, so check a layout that was fitted to it. For a
  size or weight of your own, `ft_text(x, baseline, s, px, FT_REGULAR | FT_BOLD, colour)`,
  `ft_text_c`, `ft_text_r` and `ft_width` take the em size in pixels and a baseline.
  Thai vowels and tone marks above a consonant reach 1.07 × px over the baseline and lower
  vowels 0.23 × px under it: leave that room between lines.
  The font is compiled into the program: about 250 KB for both weights, their Thai tables
  and the rasteriser (the showcase went from 201 KB to 457 KB). Glyphs are drawn by
  stb_truetype the first time they are used and cached. Thai needs its marks placed by a
  shaper, which the unit does not have: `tools/font/make-font.mjs` runs HarfBuzz on the PC
  over every consonant with every vowel and tone combination and stores the result in
  `kit/fonts/*.h`. Regenerate those only to change the font (`pnpm --dir tools/font install`,
  then the command at the top of the script). A Thai string is a UTF-8 literal in the
  source: 3 bytes a character, so size buffers for it.
- `section(x, y, x1, "TITLE")`: a section heading with a rule.
- **7-segment numerals**: `seg_text(&SEG_BIG, right_x, y, "123.4", cells, colour, glow)`
  right-aligns a value in at least `cells` digit cells, with the unlit segments faintly
  drawn as on a real display. Styles: `SEG_BIG`, `SEG_SMALL`, `SEG_TINY`, `SEG_KP`.

## Images

`tools/png-to-c.ps1` (Windows) turns a PNG into a header holding an `HkImage`: one uint32
per pixel with straight alpha, scaled first if asked. Draw it with `image(x, y, &IMG_NAME)`:

```powershell
.\tools\png-to-c.ps1 examples\showcase\img\factonation-logo.png -Name LOGO -Height 48
```

The image is compiled into the program at 4 bytes a pixel (the showcase's 139 × 48 logo is
27 KB), so keep images to logos and icons. There is no PNG or JPEG decoder on the unit.

## Process widgets (`hk_process.h`)

Each widget has a static part, drawn between `bg_reset()` and `bg_capture()`, and a dynamic
part, redrawn when its value changes:

```c
static HkGauge g = { .cx = 820, .cy = 250, .r = 120, .min = 0, .max = 150,
                     .majors = 5, .minors = 5, .hi = 120, .unit = "L/MIN", .dec = 1 };
static HkPipe p = { .n = 3, .x = { 100, 300, 300 }, .y = { 200, 200, 400 } };
static HkPump pump = { 100, 200, 40 };
static HkValve valve = { 300, 300, 18 };
static HkTank tank = { 500, 150, 140, 300 };

/* statics: */  gauge_static(&g); pipe_static(&p, 1); pump_static(&pump); valve_static(&valve); tank_static(&tank);
/* each tick: */
gauge_draw(&g, flow, valid, setpoint, 0);   /* presents only if the readout or needle changed */
pump_draw(&pump, angle, running);           /* turn `angle` only while running */
valve_draw(&valve, open);
pipe_flow(&p, phase, flow > 0);             /* advance `phase` only while flowing */
tank_draw(&tank, level_0_to_1, valid);
```

- The gauge is a 270° dial with a value arc, a HIGH band from `hi` to `max`, a set-point
  mark and a 7-segment readout. An invalid value shows dashes.
- A pipe is a polyline of horizontal and vertical runs (up to 8 points). Flow is a dash
  pattern moving from the first point to the last.
- When one frame redraws several widgets, **redraw the devices (pump, valve) before the
  pipes**: a device's box can touch a pipe's end, and the pipe redraw puts the flow back.

## Colour

`hk_base.h` defines a palette of dark steel steps and **one accent, teal, used for state
only**: a bit that is ON, the live link, a value past its HIGH mark, flow in a pipe, a
running pump. Everything else is steel. Motion only shows state: dashes move only while
there is flow, an impeller turns only while the PLC says the pump runs; nothing animates
for decoration.

These are Factonation's colours. To restyle, define `C_PAGE` and the rest of the palette
(`C_WELL`, `C_GHOST`, `C_S50` … `C_S500`, `C_TEXT`, `C_T300` … `C_T950`) before including
`hk.h`. The showcase's header shows the Factonation logo (`examples/showcase/img/`):
replace the PNG and regenerate its header to rebrand it; the tabs start 40 pixels right of
the logo.

## The showcase as a template

`examples/showcase` splits an app into **screens** behind tabs. `shell.h` draws the frame
(the header with the tabs and the PLC link, the footer with OK / ERR counts, the last write
and a reply-time trace) and defines the interface a screen implements:

```c
typedef struct {
    const char *tab;
    int  (*setup)(void);           /* once, before the first draw */
    void (*statics)(void);         /* the static parts, drawn into the background */
    void (*dynamic)(int force);    /* redraw what changed (everything if force) and present it */
    int  (*tick)(void);            /* the ms until the next tick */
    void (*down)(int, int), (*move)(int, int), (*up)(int, int);
    void (*leave)(void);           /* another tab was chosen */
    int  (*modal)(void);           /* 1 while the screen covers the shell (a keypad) */
    void (*background)(void);      /* every tick while another tab is shown */
} Screen;
```

A new screen is one header file with one `Screen` value, added to `SCREENS[]` in
`showcase.c`. `screen_controls.h` (the SKTool controls: bit buttons in four modes, lamps,
numeric input with a keypad, scaled displays), `screen_process.h` (a fill line with a
simulated tank) and `screen_model.h` (3D) are the three examples.

## Limits

- 32 bpp framebuffers only (the SSC020A units). `fb_open()` refuses anything else.
- Two fonts: the 5 × 7 bitmap font and Sarabun (Latin and Thai). Other scripts would need
  another font and, if they need shaping, their own table from `tools/font`.
- Images are compiled in (`tools/png-to-c.ps1`); none are read from files on the unit.
- No user management (passwords on screens): SKTool's runtime has it, the kit does not. Recipes, alarms
  and trends have headers of their own: [recipes.md](recipes.md), [alarms.md](alarms.md),
  [trends.md](trends.md). `kit/hk_keypad.h` is the keypad for typing a number.
