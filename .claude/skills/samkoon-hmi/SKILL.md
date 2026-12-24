---
name: samkoon-hmi
description: Run custom C programs on a Samkoon HMI (SigmaStar SSC020A units such as the SK-102QS-G) with this folder - identify a unit, back it up, build with SKTool's bundled compiler, deploy over telnet, boot the program through the launcher override, test with injected taps, screenshots and read-only PLC reads, add recipes, alarms and trends, make the panel an MQTT gateway for the PLC, write the web dashboard that shows its data, and revert (needed before any SKTool download). Use whenever the task touches a Samkoon HMI's shell, its framebuffer or touch screen, the hmikit headers in kit/, the examples, the launcher, tools/, gateway.json or a dashboard made from it.
---

# Working on a Samkoon HMI

The README and `docs/` explain how the units work; read the page for the part you are changing.
This skill is the order of work and the rules that keep a unit safe.

**The pages**, one subject each. Open the one the task needs, not all of them:

- the screen: [graphics](../../../docs/graphics.md), [3d](../../../docs/3d.md), [touch](../../../docs/touch.md), [panel](../../../docs/panel.md)
- the machine's data: [modbus](../../../docs/modbus.md), [mqtt](../../../docs/mqtt.md), [recipes](../../../docs/recipes.md), [alarms](../../../docs/alarms.md), [trends](../../../docs/trends.md), [usb](../../../docs/usb.md)
- the unit: [quick-start](../../../docs/quick-start.md), [architecture](../../../docs/architecture.md), [toolchain](../../../docs/toolchain.md), [launcher](../../../docs/launcher.md), [vnc](../../../docs/vnc.md), [testing](../../../docs/testing.md)

## The warranty, before anything else

**The HMI's warranty ends the moment this technique is used on it**, even once, and going back to
SKTool does not bring it back. Before the first command you send to a unit, say this to the user in
their own language, ask whether this exact unit may lose its warranty, and wait for a clear yes. Do
not connect, probe or push anything before that. Ask again for every other unit. The user's yes holds
for the rest of the conversation for that unit; you need not repeat the question.

## Rules

- **Only on a unit the user says may be modified.** Never on a unit that is for sale or runs a
  machine. If you are not told, ask.
- **Back up before the first write** to a unit (step 2). Confirm the md5 of every file pulled.
- **Look before you overwrite or delete** anything on the unit: `ls -l`, `md5sum`, and keep a
  copy in `/user_data/bak/` with a dated name before replacing a file you did not create.
- **Never write a PLC output (Y)** from a test, and only write PLC addresses the user has
  said are free. The examples write M100, M101, M102, D100, D102, D500 and D510 to D515 only. Put what a test
  wrote back afterwards, and confirm with a PC read.
- **MQTT is a settings file, never code in the program** ([docs/mqtt.md](../../../docs/mqtt.md)). The
  screen is C; the broker, the topics and the payload go in `gateway.json`, sent with
  `tools/Set-HmiGateway.ps1`. The user decides the payload and what MQTT may write: put only
  addresses they named under `subscribe`, with a range on every D. Ask before sending anything to
  a broker outside their network, and keep their broker's password out of git and out of messages.
  A broker outside their network takes TLS: `"tls": true` under `broker` (plus `"ca"` for their own CA),
  and `#define HK_TLS` before `#include "hk.h"` in the program, or the settings file is refused.
- **Never kill `watchdog`** once it holds `/dev/watchdog`: the unit may reset.
- **Never use `/dev/ttyS0`** for a PLC: it is the console.
- **Keep shell command lines under about 1 KB**: the unit's telnet cuts longer ones, and
  the tail of the command is silently lost. `Invoke-Hmi` refuses over 900 characters.
- **Telnet is root with no password.** Use it only on the user's own unit and network, and never
  make the unit reachable from the internet.
- **The kit needs the Ethernet cable.** On a USB cable the PC sees only Samkoon's download
  device, not a network link ([docs/architecture.md](../../../docs/architecture.md)).
- **SKTool cannot download onto a unit that boots a program of yours**, over USB or the LAN.
  When the user mentions downloading from SKTool or HMIManager, revert first (step 8).
- **Stop only processes you started**, by name or pid.
- **A push-and-hold button uses `hold_bit()`**, never two `put_value()` calls, and its address goes
  in `plc_momentary()` when nothing else writes it ([docs/modbus.md](../../../docs/modbus.md)).
- **A web dashboard, from `gateway.json` or for an HMI that runs a SKTool project, follows the rules in
  [docs/mqtt.md](../../../docs/mqtt.md) → A dashboard for it**, not your memory. The user's `gateway.json` is
  in the root and a file search may not show it: open it by that path, never the pump example in
  `examples/`. Say at the end which of its faults you caused and which are left.
- **Recipes, alarms and trends come from the kit** ([recipes.md](../../../docs/recipes.md),
  [alarms.md](../../../docs/alarms.md), [trends.md](../../../docs/trends.md)): copy `examples/batch` and change
  its tables, do not write them again. Three things to settle with the user: the PLC's program starts a
  batch only while the recipe's number register is not 0; every limit alarm gets a `back` value apart
  from its `limit`; an alarm's number is never given to another alarm. An alarm on the panel informs: what
  must stop the machine belongs in the PLC.
- **Never fall back to old or first values in silence.** When something kept on the flash cannot be read
  or saved, the operator must see it on the screen (`recipe_health()` for recipes; `store_load()` returns
  -2 and sets `store_older`): a first value looks like any other number and goes to the machine.
- **Test alarms without sound**: `alarm_start(..., 0)` until the screen works. An alarm beeps until a
  person acknowledges it, and the people near the panel did not ask for that. Tell them before you turn
  it on.
- **Not for a customer's machine.** A button held while the link drops stays on in the PLC until
  the link is back (`units/sk-102qs-g.md` → Known limits). Never let a button on the screen stand
  in for an emergency stop.
- **Backups hold Samkoon's software and the user's project**: keep them on the user's PC, never
  upload or share them.

## The order of work

**Addresses.** The examples use the factory ones: HMI `192.168.1.100`, Samkoon PLC `192.168.1.200` port 2000.
Both can be changed, so ask the user for theirs, and put them in every command, in the launcher's `ARGS` and
in the test file. If nothing answers, check that the PC is on the same network before anything else. The user
changes the HMI's address, not you ([docs/quick-start.md](../../../docs/quick-start.md) → The addresses).

Every PowerShell call starts a new session, so import the modules and connect each time:

```powershell
Import-Module <folder>\tools\SamkoonHmi.psm1; Import-Module <folder>\tools\ModbusTcp.psm1
$h = Connect-Hmi <ip>; if (-not $h) { 'no answer' }
```

1. **Identify**, after the yes above. Push `tools/probe.sh` to `/tmp`, run it into `/tmp/probe.txt`,
   pull it with `Save-HmiFile`. Compare with `units/*.md`. If the verdict is not "build.ps1 as it is",
   stop and tell the user: the kit is verified on the SSC020A only.
2. **Back up** ([docs/quick-start.md](../../../docs/quick-start.md)): check free space (`df -k /user_data`,
   `du -sk /samkoon /user_data`), tar `/user_data` to `/tmp` and `/samkoon` to
   `/user_data/bak/`, pull both with `Save-HmiFile`, require `Match: True`, delete the `/tmp`
   copy. Tell the user where the files are on the PC.
3. **Build** with `.\build.ps1 <path>.c` from this folder. Note the md5 it prints. Fix
   every `-Wall` warning. The sources are UTF-8 without a BOM: Windows PowerShell 5.1's
   `Get-Content` reads such a file as the ANSI code page, so a copy made with
   `Get-Content | Set-Content` shows every Thai string as garbage on the panel. Make variants
   with the Edit tool, or read with `-Encoding UTF8`, and `diff` the copy against the original.
   A new program goes in `examples/<name>/<name>.c` and starts from
   `examples/minimal`, `examples/pump`, or `examples/batch` when it has recipes, alarms or a trend.
4. **Run by hand first**, from `/tmp` (RAM, gone at reboot): `Push-HmiFile … -Executable`,
   start it in the background with its log in `/tmp`. If the launcher already runs another
   kit program, that program and yours fight over the screen: pause it with `kill -STOP PID`,
   inject no taps while it is paused (it would act on them when resumed), then `kill -CONT PID`
   and make it redraw (switch tabs and back). The launcher kills its program after 10 s paused:
   for longer, also `mv /tmp/APP.alive /tmp/APP.alive.off`, and move it back before
   `kill -CONT`. Never delete that file ([docs/launcher.md](../../../docs/launcher.md) → When a
   program hangs).
5. **Test** ([docs/testing.md](../../../docs/testing.md)): `--tap X Y` / `--drag` with any
   kit binary, the app's log, `Get-HmiScreen`, and `Read-SamkoonPlc` from the PC for every
   write. Look at each screenshot. Test the failure case too: a PLC address where nothing
   answers must show dashes and NO ANSWER. Once the program boots through the launcher,
   write the checks as a test file (`tests/pump.json` is a short one to copy) and run
   `tools/Test-HmiApp.ps1`: it swaps the build in, taps, reads the PLC, and always puts the
   original back. List every address the test's taps write under `watch`. Exit code 3 means
   the original was not put back: deal with that before anything else.
6. **Boot it** ([docs/launcher.md](../../../docs/launcher.md)): program into
   `/samkoon/custom/`, back up any existing `/samkoon/samkoonhmi_launch.sh`, push the
   template (LF endings, `-Executable`), `sh -n` it, `Restart-Hmi -Wait`. Allow 70 s before
   calling a unit unreachable. Check `ps` for `watchdog`, `netRemote` and the program, and the
   program's log.
7. **Update a running program**: push `APP.new`, then `mv APP.new APP && killall APP`; the
   launcher loop restarts it within about 2 s. Compare the md5 on the unit with the build's.
8. **Revert, and always before an SKTool Download.** While a launcher override is in place, an
   SKTool / HMIManager Download does not go through, over USB (2026-12-21) or over the LAN
   (2026-12-23): nothing on the unit changes. So when the user asks to go back, or wants to
   download a project from SKTool: `mkdir -p /user_data/bak; cp /samkoon/samkoonhmi_launch.sh
   /user_data/bak/samkoonhmi_launch.sh; rm /samkoon/samkoonhmi_launch.sh`, then
   `Restart-Hmi -Wait`. Check that `pidof Simulator` answers and take a screenshot: the SKTool
   project is back, and the user can download now. To boot the program again afterwards:
   `cp /user_data/bak/samkoonhmi_launch.sh /samkoon/samkoonhmi_launch.sh`, `Restart-Hmi -Wait`,
   and check `ps` as in step 6 (if the program is gone from `/samkoon/custom/`, push it again).
   The backup in `/user_data` was still there after a Download on 2026-12-21. Say that the warranty stays ended.
9. **Record what you learned** about a model in `units/<model>.md`: what was measured, how, and what
   is still unknown.

## Traps

- Files pushed with `nc` arrive as mode 644: `Permission denied` means `chmod 755` was
  skipped (`Push-HmiFile -Executable` does it).
- `running scripts is disabled`, or `… is not digitally signed`, on the PC: Windows blocks scripts that came
  in a downloaded zip (README step 2). In this folder run `Get-ChildItem -Recurse | Unblock-File`, and once
  `Set-ExecutionPolicy -Scope CurrentUser RemoteSigned`. The second message means only the first command is missing.
- A running binary cannot be overwritten (`Text file busy`): push under a new name and `mv`.
- A Samkoon PLC's Modbus TCP slave answered on **port 2000**, not 502 (the kit's default).
  Pass `--tcp IP:2000`.
- Samkoon addresses count from 0 (D0 = 40000, not 40001), and **X/Y are octal** (Y10 is
  the 9th output; there is no Y8).
- In PowerShell, cast a byte to `[int]` before `-shl 8`, or the high byte is lost.
  PowerShell variable names are case-insensitive (`$T` and `$t` are one variable), and
  `$pid` is read-only (it is PowerShell's own process id).
- Someone may be using the panel while you test: read the app's log for touches you did not
  inject before you decide a tap misbehaved.
- **A person may be on the panel over VNC while you work.** Installing a build or restarting the panel
  cuts their picture, so say so first; their clicks are touches in the log like any other.
- **Before a test that writes to a USB stick, ask that nobody pulls it**, and leave the files you did not
  make alone. Without a stick, `mkdir -p /tmp/udisk; mount -t tmpfs tmpfs /tmp/udisk` stands in for one;
  `umount` and `rmdir` it before the real stick goes in, or the stick is mounted over it.
- A value from the keypad, MQTT or a CSV file goes through the item's limits (`recipe_set()` does it).
  Put a limit on every number an operator can type.
- After a reboot the first Modbus TCP connect may fail with "Network unreachable" while the
  link comes up; the next attempt, 1 s later, should connect.
- A dark screen may only be switched off: `grep gpio-52 /sys/kernel/debug/gpio` (`hi` = lit, on the
  SK-102QS-G). A touch or `killall APP` lights it. A screenshot looks normal either way (docs/panel.md).
- **"The command was accepted" is not "it works"** for light and sound: ask the person at the panel
  what they saw and heard.
- The load average reads about 5 on an idle SSC020A unit. Use `top -b -n 1` to judge CPU use.
- Thai shows as `?` with the default 5 × 7 font (ASCII only). Put `#define HK_SARABUN` before
  `#include "../../kit/hk.h"`: `text()` then draws Sarabun with Thai, and `ft_text()` takes any size.
- On a LAN with no internet the unit sets its own network up again about every 30 minutes and every
  TCP connection drops; the kit reconnects by itself. Do not take a short NO ANSWER on that schedule
  for a bug in the program.
- A broker on the internet needs a way out, and the unit's LAN usually has none (no gateway or DNS:
  the gateway logs "the broker's name was not found (DNS)"). Ask the user how the unit reaches the
  internet, and do not change its network settings yourself; telnet and VNC answer on every network the
  unit joins (docs/architecture.md → WiFi).
