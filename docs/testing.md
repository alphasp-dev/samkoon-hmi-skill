# Testing on the unit without touching it

Everything a program does can be checked from the PC: tap it with injected touch events,
look at it with a framebuffer screenshot, and confirm what reached the PLC with a read from
the PC that does not go through the HMI. Only the panel itself and the accuracy of its
calibration need a finger ([touch.md](touch.md)).

## The tools

```powershell
Import-Module .\tools\SamkoonHmi.psm1
Import-Module .\tools\ModbusTcp.psm1
$h = Connect-Hmi 192.168.1.100            # or set $env:SAMKOON_HMI_IP
```

| Command | Does |
|---|---|
| `Invoke-Hmi $h 'cmd' [timeoutMs]` | runs a shell command, returns its output |
| `Push-HmiFile $h local remote [-Executable]` | copies a file to the unit, compares md5, `chmod 755` with `-Executable` |
| `Save-HmiFile $h remote local` | copies a file from the unit, compares md5 |
| `Get-HmiScreen $h file.png` | saves what the panel shows (read-only; the program keeps running) |
| `Get-HmiPixel $h x y` | one pixel as `bb gg rr aa` |
| `Get-HmiDisplay $h` | width, height, stride, bits per pixel |
| `Restart-Hmi $h -Wait` | reboots and returns a new session once telnet answers (or `$null`) |
| `Read-SamkoonPlc -Ip … -Port … -Name M100 -Count 3` | reads the PLC from the PC; no write function exists |

Keep every command line under about 1 KB: the unit's shell cuts longer lines. `Invoke-Hmi`
refuses commands over 900 characters. The PowerShell variable holding the session lives
only as long as the PowerShell session.

`Invoke-Hmi` appends ` 2>&1; echo …` to the command, so a `2>/dev/null` on the last simple
command of the line is undone: `ls a b 2>/dev/null` still returns "No such file". Test for
a file with `[ -e "$f" ] && echo "$f"`, which writes nothing to stderr.

## A test, step by step

```powershell
# 1. tap SET on the showcase's CONTROLS tab (the running app receives it)
Invoke-Hmi $h 'cd /samkoon/custom && ./showcase --tap 139 147'

# 2. what the app did: its log has the touch and the Modbus write
Invoke-Hmi $h 'tail -4 /tmp/showcase.log'
#   down 139 146                          (a pixel off is the calibration's rounding)
#   write M100 = 1 (queued)
#   modbus FC05 addr 30100 = 1 -> ok
#   up 139 146

# 3. what the panel shows
Get-HmiScreen $h .\after-set.png

# 4. what the PLC holds, read from the PC
Read-SamkoonPlc -Ip 192.168.1.200 -Port 2000 -Name M100       # 1
Read-SamkoonPlc -Ip 192.168.1.200 -Port 2000 -Name Y0         # 1, if the PLC runs Y0 = M100
```

`--tap X Y`, `--hold X Y MS` (a long press) and `--drag X1 Y1 X2 Y2` take screen pixels, run the unit's calibration backwards and write raw
events into `/dev/input/event0`; any kit app binary can inject them, whichever app is
running. Wait a moment between taps (`sleep 1`): a tap is a press and a release, and the
app needs a tick to draw.

## Screenshots

`Get-HmiScreen` streams `/dev/fb0` over netcat (`dd … | nc -l -p 5006` on the unit) and
converts the BGRA rows into a PNG on the PC. It reads the framebuffer, so it shows exactly
what is on the panel, including anything another program drew. It handles any 32 bpp
geometry by reading it from sysfs first.

While something moves on the screen, the copy can catch a part-drawn frame (a turning pump
came out with a broken blade, 2026-12-17; the panel itself was fine). For a clean picture,
freeze your own program for the copy: `killall -STOP APP`, `Get-HmiScreen`, `killall -CONT APP`.
Frozen for about 1 s, it misses a reply and the log shows `closed (short reply)` and a
reconnect; that is the freeze, not a fault. Keep it under 10 s: the launcher kills a program that
gives no sign of life for longer, unless its `/tmp/APP.alive` is moved aside first
([launcher.md](launcher.md) → When a program hangs).

## A PLC that goes silent

To see what a screen does when the PLC stops answering, without touching the PLC, give the
**HMI** a wrong hardware address for it. Requests then go nowhere, as with the PLC switched off:

```sh
arp -n                                          # note the PLC's entry
arp -s 192.168.1.200 02:00:00:00:00:99          # silent
arp -d 192.168.1.200                            # back: the unit asks for the address again
```

Start `(sleep 60; arp -d 192.168.1.200) &` first, so that a lost telnet session cannot leave it
silent. To time the screen, hash a few rows of `/dev/fb0` in a loop (`dd if=/dev/fb0 bs=4096
skip=ROW count=N | md5sum`) with `/proc/uptime`, and print only changes.

**Do not use `ip link set eth0 down` in place of pulling the cable.** Tried on 2026-12-17: the
unit did not answer on the network again after `up`, and only a restart brought it back.

## Without a PLC

- `--local`: writes land in the app's own memory. Every value is "known", so this tests
  the screens, not the link.
- `--sim-plc`: a Modbus RTU slave in a second thread behind a pseudo-terminal, running
  Y0 = M100. Tests frames, CRCs, timeouts and the controls end to end.
- `--tcp` to an address where nothing listens (or a closed port): tests what the screen shows
  when the PLC is gone. Every value must turn to dashes, the link must read NO ANSWER, and
  writes must fail visibly.

## The test harness

`tools/Test-HmiApp.ps1` runs the steps above from one test file, with nobody at the panel,
and answers PASS or FAIL. It is how Claude checks its own work on a program.

```powershell
.\tools\Test-HmiApp.ps1 tests\showcase-set-reset.json -Hmi 192.168.1.100
.\tools\Test-HmiApp.ps1 tests\showcase-set-reset.json -DryRun                # the file and the build only
```

What one run does:

1. Checks the test file (unknown fields, misspelt step kinds, octal X/Y, regular
   expressions) and builds the program and `tools/inject/hk_inject`.
2. **Stops, with nothing changed, unless all of these hold**: telnet answers; the unit runs
   the launcher override and its `APP=` is the test's `app`; the program talks to the PLC
   the test reads (`--tcp` in the launcher's `ARGS`); no `APP.harness-orig` or `APP.new` is
   left from an earlier run; there is room in `APP_DIR`; the PLC answers and holds the start
   values the test requires.
3. Copies `hk_inject` to `/tmp`, pushes the build as `APP.new` (md5 checked), renames the
   running program to `APP.harness-orig`, moves the build into its place and kills the old
   process. The launcher's loop starts the build 2 s later.
4. Waits for the ready line (`<app>: ready`, which `hk_main()` prints) in the launcher's log.
5. Runs the steps in order. After the first failure the rest are skipped.
6. Checks that the program ran the whole test under one pid, so a crash and restart fails
   the run.
7. Runs the cleanup steps, then reads every watched address and compares it with its value
   at the start.
8. **Always puts the original back**: renames `APP.harness-orig` over the build, restarts it,
   compares its md5 with the one read at the start, and deletes `/tmp/hk_inject`.
9. Writes `report.json`, the program's log since the start (`app.log`) and the screenshots
   to `tests/out/<test>-<time>/`.

Exit codes: **0** passed, **1** failed, **2** not run and nothing on the unit changed, **3**
the original program could not be put back. With 3, read the report first: the original is
at `APP.harness-orig`; `mv` it back and `killall` the program.

The harness never writes the PLC. The only writes are the ones the program makes when it is
tapped, so a test may tap only controls whose addresses the PLC's owner has said are free,
and must list those addresses under `watch`. Taps go through `hk_inject`, a small kit
program of its own, so a test can tap a program that is broken or is not a kit app.

### The test file

```json
{
  "name": "showcase: SET and RESET drive M100, its lamp and Y0",
  "source": "examples/showcase/showcase.c",
  "app": "showcase",
  "plc": { "ip": "192.168.1.200", "port": 2000, "unit": 1 },
  "watch": { "M100": 0, "D100": null },
  "steps": [
    { "do": "tap", "x": 139, "y": 148, "note": "SET" },
    { "do": "expectPlc", "name": "M100", "value": 1 }
  ],
  "cleanup": [ { "do": "tap", "x": 385, "y": 148, "note": "RESET" } ]
}
```

| Field | |
|---|---|
| `name`, `note` | shown in the report; `note` is free text, also allowed on every step |
| `source` | the `.c` file, from the repository root; `-Source` replaces it for one run |
| `app` | the program's file name: must equal `APP=` in the unit's launcher |
| `ready`, `readyTimeoutSec` | the log line that means started (default `<app>: ready`) and how long to wait (default 20 s) |
| `plc` | `ip`, `port` (default 502), `unit` (default 1): read from the PC, never written |
| `watch` | address → the value it must hold before the run (a number), or `null` for any value. Either way it must hold its start value again after the cleanup |
| `steps`, `cleanup` | the steps below; cleanup runs after the steps, failed or not, if the program started |

| Step `do` | Fields | Passes when |
|---|---|---|
| `tap` | `x`, `y` | `hk_inject` wrote the tap (then 300 ms for the program to draw) |
| `drag` | `x1`, `y1`, `x2`, `y2` | the same, for a drag |
| `hold` | `x`, `y`, `ms` | `hk_inject` started a press of that length; the next step runs while it is held |
| `cutPlc` | `ms` | the HMI's link to the PLC was cut (the wrong-address method above); it comes back by itself after that time, and the next step runs meanwhile. Needs both on one LAN segment |
| `wait` | `ms` | always |
| `expectPlc` | `name` (`M100`, `D100`, `Y0`, `X10`: X/Y in octal), `value`, `withinMs` (2000) | the PLC holds the value within the time; read every 200 ms |
| `keepsPlc` | `name`, `value`, `forMs` | the PLC holds the value at every read for that long |
| `expectLog` | `match` (a .NET regular expression), `withinMs` (2000) | a line written since the last tap or drag matches |
| `noLog` | `match` | no line since the program started matches |
| `screenshot` | `file` (`name.png`) | the screen was saved to the run's folder |
| `expectPixel` | `x`, `y`, `bgra` (`"d4 ea 5e ff"`), `tolerance` (0), `withinMs` (1000) | every byte is within the tolerance |

`tests/pump.json` is the short one to copy: one page, two buttons. `tests/hold-release.json` is the
one for a program with push-and-hold buttons: it cuts the link while one is held.

Coordinates are screen pixels, as the program draws them. Take them from the program's
layout constants, not from a screenshot by eye; a pixel colour is exact where the program
fills a shape with one colour (the centre of a lamp), and needs a tolerance on an edge.

Both test files pass on an SK-102QS-G with a Samkoon FAs PLC on Modbus TCP. Two things to know:

- **Exit 2 with "the PLC does not hold the start values"** is the check doing its job: someone left
  a bit on. Switch it off from the panel and run again.
- To put the PLC back with `--tap`, open the control's screen first: a tap lands on whatever is
  shown. The showcase's tabs: CONTROLS is at about (250, 29), PROCESS (380, 29), 3D (472, 29).

## Before you call a test passed

- Compare the md5 that `build.ps1` printed with `md5sum` on the unit: is the unit running
  what you built?
- Read the app's log for touches you did not inject: someone may be using the panel.
- Put every PLC address the test wrote back to what it was, from the HMI, and read it from
  the PC to confirm.
- Leave the unit as you found it: running program, launcher, files in `/tmp`.
