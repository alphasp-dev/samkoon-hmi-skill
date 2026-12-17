# USB stick and data log

Two headers that an app includes itself, after `hk.h`: `kit/hk_usb.h` writes a file to a USB stick, or
reads one, without freezing the screen; `kit/hk_datalog.h` logs PLC values and writes them as CSV.
`examples/datalog` uses both. [trends.md](trends.md) draws curves from the log.

```c
#include "../../kit/hk.h"
#include "../../kit/hk_usb.h"
#include "../../kit/hk_datalog.h"

static const HkLogCol COLS[] = { { "FLOW", { 'D', 100 }, 1, 0 }, { "PUMP", { 'Y', 0 } } };   /* 1 = one decimal */

/* setup(), after plc_watch(): */   usb_start();
                                    log_keep(60);                     /* on the flash too, every 60 s */
                                    log_start(COLS, 2, 1000, 24);     /* every 1000 ms, 24 hours */
/* a button: */                     usb_export("FLOW", log_csv, NULL);            /* FLOW_20261217_134500.csv */
/* tick(): */                       HkUsb u; usb_state(&u);                       /* NONE READY BUSY DONE FAILED */
```

## The stick

- **FAT32 only.** The unit mounts a FAT32 stick by itself when it goes in, at `/tmp/udisk`; exFAT
  and NTFS sticks do not show up. Windows makes exFAT of sticks over 32 GB unless told otherwise.
- **The kit keeps it read-only except while it writes**, so it can be pulled at any other moment.
  Tell the operator when the writing is over (`USB_DONE`).
- A file gets its real name only when it is complete and on the stick. A name ending in `.part` is
  an export that was cut short. An existing file is never replaced.
- A failure has a reason in `u.error`: `ENODEV` pulled, `ENOSPC` full, `EROFS` locked.
- `usb_import("RECIPE.csv", my_reader, arg)` reads a file of that name from the top folder of the stick
  (`ENOENT` = there is none, `EINVAL` = the reader refused it). `u.import` tells the two directions apart.

## The log

- Every address must also be in the app's `plc_watch()` list. A value the PLC did not answer is an
  empty cell, never the old value or 0.
- The rows are in RAM, the oldest go when it is full. They survive a crash, a hang and a new build
  of the program.
- **`log_keep(60)` before `log_start()` makes them survive a power-off**: the new rows go to the flash
  every 60 s, so at most the last minute is lost. Without it a power-off or a restart empties the log.
  It needs as much room on `/user_data` as in RAM (3.3 MB for a day), and writes 3.5 MB a day at 1 s.
- The CSV opens in Excel with Thai headings (UTF-8 with a byte-order mark). Times are the unit's
  clock, which may be an hour off (units/ → Clock).
- 24 hours at 1 s with 8 values: 3.3 MB of RAM, a 6 MB file, written in under 3 s.

## What was tested (SK-102QS-G, 2026-12-17)

A 28.7 GB FAT32 stick: values equal to the PLC's, one row a second, also during an export; empty
cells for a PLC silent for 8 s; rows kept after `kill -9`; a full day (86,400 made-up rows) with
every row in the file; no stick; a full stick, which leaves no partial file behind.
`tests/datalog.json` passed, 16 of 16.

With `log_keep(60)`: a full day of rows came back after a restart without a sync, less about 30 s.

Not tested: pulling the stick by hand in the middle of a write, and 24 hours of real logging.
