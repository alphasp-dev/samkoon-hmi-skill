# Alarms

`kit/hk_alarm.h` watches PLC bits and values, keeps what needs a person until somebody has acknowledged
it, and writes a history to the panel's flash that survives a power cut. `examples/batch` uses it: a
line at the bottom of every page, and a page with the list and the history.

```c
#include "../../kit/hk.h"
#include "../../kit/hk_alarm.h"

static const HkAlarm ALARMS[] = {
    /* no  text                    address       kind       limit back  delay decimals */
    { 1, "อุณหภูมิสูงเกิน 80.0 °C", { 'D', 100 }, ALM_ABOVE, 800, 780,  1000, 1 },
    { 2, "มอเตอร์กวนโอเวอร์โหลด",  { 'M', 102 }, ALM_ON },
    { 4, "PLC ไม่ตอบ ตรวจสาย LAN", { 0 },        ALM_NO_PLC },
};

/* setup(), after plc_watch(): */  alarm_start(ALARMS, 3, 1);          /* 1 = beep until acknowledged */
/* tick(): */                      HkAlmLine l[8]; int n = alarm_list(l, 8);   /* newest first */
/* buttons: */                     alarm_ack(l[0].no); alarm_ack_all(); alarm_silence(600);
/* the history: */                 n = alarm_history(l, 8, skip); usb_export("ALARM", alarm_csv, NULL);
```

Every address must also be in the app's `plc_watch()` list. Draw again when `alarm_version()` changes.

**An alarm on the panel informs, it does not protect.** Whatever must stop the machine belongs in the
PLC's program or in a safety relay. The panel may be switched off, its cable may be out, its sound may
be silenced.

## How an alarm behaves

| Its state | In `alarm_list()` | Beeps |
|---|---|---|
| the condition is true, nobody has acknowledged it | yes | yes, every 2 s |
| true, acknowledged | yes | no |
| gone, nobody acknowledged it | yes: it came and went, and somebody should know | no |
| gone and acknowledged | no, only in the history | no |

- **`limit` and `back` should differ.** With 800 and 780 the alarm comes above 80.0 and goes at 78.0 or
  less. Equal numbers let a value that hovers at the limit come and go all day.
- **`delay_ms`** is how long the condition must last. `ALM_NO_PLC` waits 3 s by itself, and after the
  program starts it waits up to 30 s (`ALM_START_GRACE`) for the PLC's first answer: the panel's network
  comes up about 10 s after the program, so without this every power-on brought the alarm and its beeps.
  A PLC that is really missing at power-on still brings it, about 33 s after the start.
- The PLC is read every 100 ms, so a bit that is on for less can be missed. Let the PLC hold it.
- While the PLC does not answer nothing is known: no alarm comes or goes, except `ALM_NO_PLC`.
- A new alarm lights a dark screen.
- **Keep an alarm's number for good.** The history knows the alarm by its number, and keeps the text as
  it was when it happened. Do not give an old number to a new alarm.
- MQTT can carry how many there are: `"@alarms"` (true now) and `"@alarms_waiting"` (not acknowledged)
  under `publish` in `gateway.json` ([mqtt.md](mqtt.md)).

## Sound

An alarm beeps until a person acknowledges it: 150 ms every 2 s, never more often, also when several
come or one flutters. `alarm_silence(600)` is ten minutes without sound, also for an alarm that comes in
that time; the alarms are shown and recorded as before, and the beeps come back by themselves, so nobody
can leave a panel silent by mistake.

**While you test, pass 0 as the third argument of `alarm_start()`.** On a desk the beeps are too much
for the people in the room, so tell them before you switch the sound on.

## The history

The last 2,048 events, in `/user_data/hmikit/<app>.alarms` (256 KB). A start of the program is an event
too, so a gap in the history can be told from a quiet day. Each event has its own checksum: one damaged
by a power cut is left out and the rest stays.

After a restart the alarms go on where they were. One that is still there is not a second event, one
that has gone gets its end, and what nobody had acknowledged still waits. The exception: an alarm that
came more than 2,048 events ago is out of the history, so after a restart it comes as a new one if it is
still there, and is forgotten if it is not.

Events are written within 1 s of happening, at most one write a second however many there are, so a
fluttering alarm cannot hammer the flash.

Times are the unit's clock, which may be an hour off ([../units/](../units/) → Clock).

## What was tested (SK-102QS-G and a FAs PLC, 2026-12-17)

| What | Result |
|---|---|
| Limit 80.0, back 78.0, delay 1 s | 80.0 no alarm; 0.6 s above it no alarm; 81.0 an alarm; 78.1 still there; 78.0 gone |
| Acknowledge, list, history | right, also the two counts over MQTT |
| `kill -9` with one alarm there and one waiting | the same state afterwards, no second event |
| An alarm that went away while the program was not running | got its end at the next start |
| A restart without a sync 3 s after an alarm | the alarm is in the history |
| The power switched off while an alarm came and went several times a second | no event damaged; the program ran again 12 s after the power came back |
| Two events damaged on purpose | left out, every other one kept |
| 1,500 events, more than the history had room for | the newest 2,048 there, none missing; an alarm standing since before them kept its time, and came as a new one after a restart |
| Export of a full history | 1,026 lines, 112 KB, 57 ms (to the panel's memory in place of a stick) |
| The PLC silent | only the "PLC does not answer" alarm came |
| Alarms coming and going several times a second | all recorded, CPU 95 to 98 % idle |

`tests/batch.json` repeats the main ones. Not tested: the sound of `alarm_silence()` by ear (its button and
its timing were), and the flash wear of months of alarms.
