# Trends

`kit/hk_trend.h` draws curves from the data log ([usb.md](usb.md)): live, and back through everything
the log still holds. `examples/batch` has a page with a value, its set point and two bits, from one
minute to 24 hours.

```c
#include "../../kit/hk.h"
#include "../../kit/hk_trend.h"                       /* brings hk_datalog.h with it */

static const HkLogCol COLS[] = { { "Temp C", { 'D', 100 }, 1, 1 }, { "Set C", { 'D', 102 }, 1, 1 }, { "Heater", { 'Y', 0 } } };
static HkTrend tr = { .x = 24, .y = 76, .w = 976, .h = 396, .lo = 0, .hi = 100, .divs = 5,
                      .pen = { { 0, C_TEXT }, { 1, C_S400, 1 } }, .npen = 2,   /* column, colour, dashed */
                      .bit = { 2 }, .nbit = 1, .span_s = 60 };

/* setup(), after plc_watch(): */  log_keep(60); log_start(COLS, 3, 1000, 24);
/* draw(), after bg_capture(): */  trend_draw(&tr, 1);
/* tick(): */                      trend_draw(&tr, 0);
/* touch: */                       trend_down(&tr, x, y);  trend_move(&tr, x, y);  trend_up(&tr, x, y);
/* buttons: */                     trend_span(&tr, 3600);  trend_live(&tr);
```

## What the operator can do

- Drag to go back in time. The line on top then shows which stretch of time is in view.
- Touch for a cursor with the values and the time there; touch it again to remove it.
- `trend_live()` comes back to now. `trend_is_live()` tells whether that button is needed.

## Rules the widget keeps

- **One scale for all pens**, so put values of one unit in a trend and draw a second trend under it for
  another unit. Two scales on one picture make crossings that mean nothing. `hi <= lo` lets the scale
  follow what is in view.
- A bit is a lane under the curves: filled while it is on, dark while off, empty where nothing is known.
- **A gap stays a gap.** Where the PLC did not answer, or the panel was off, no line is drawn across.
- **A short peak shows in a 24-hour view.** Each pixel then stands for about a minute and a half, and the
  line covers every sample in it, from the lowest to the highest.
- A dashed pen is a step line for a set point: it holds its value until the next change.

`log_keep(60)` writes the new rows to the flash every 60 s, so the curves are still there after a power
cut, less at most the last minute ([usb.md](usb.md)).

## What was tested (SK-102QS-G, 2026-12-17)

The picture was compared with the log by a script that finds the curve's pixels in a screenshot and
works out where each should be from the rows.

| What | Result |
|---|---|
| Live, 1 minute, with steps and a one-second peak | 0.0 px off in all 802 columns |
| 10 minutes | at most 1.4 px off |
| Gaps, one-second peaks, the dashed set point, bit lanes, cursor, dragging back | as in the log, at every span |
| A full day of rows (86,400) | drawn in 110 ms at 24 hours, 44 ms at 8 hours, 15 ms at 1 hour, 10 ms at 1 minute |
| A one-second peak and a one-second bit in the 24-hour view | both visible |
| A restart without a sync, with a full day kept | all restored, about 30 s of unsaved rows lost |
