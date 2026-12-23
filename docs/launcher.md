# Booting your program: the launcher override

> **The warranty on the HMI ends the moment you use this technique on it**, and reverting does not
> bring it back.

`/etc/init.d/rcS` runs **`/samkoon/samkoonhmi_launch.sh`** when that file exists, and the
stock `/etc/init.d/samkoonhmi_launch.sh` otherwise ([architecture.md](architecture.md) →
Boot). `/samkoon` is writable, so placing a launcher there decides what owns the screen at
boot. The stock runtime and project are not touched.

**Revert at any time:** `rm /samkoon/samkoonhmi_launch.sh; reboot` (keep a copy in
`/user_data/bak/` first if you want to boot your program again later). **Revert before every
SKTool Download**: with a launcher override in place it does not go through, over USB or the LAN.

## The template

[`launcher/samkoonhmi_launch.sh`](../launcher/samkoonhmi_launch.sh). Edit the lines at
the top:

```sh
APP=showcase                          # a static binary in APP_DIR
ARGS="--tcp 192.168.3.200:2000"       # its options
APP_DIR=/samkoon/custom
LOG=/tmp/$APP.log                     # in RAM; emptied at a restart once it passes 1 MB
ALIVE=/tmp/$APP.alive                 # the program's sign of life, in RAM
VNC_PORT=5900                         # VNC runs only while the file below holds a password
VNC_PASSWORD_FILE=$APP_DIR/vnc-password
```

What it does, in order, and why:

1. Appends a line to `/user_data/custom_launch.log`, so you can see that it ran.
2. **`watchdog -t 5 /dev/watchdog`**: the stock runtime holds the watchdog open, and whether
   the hardware resets the unit when nobody does is not known. BusyBox's applet daemonizes and
   feeds it every 5 s. Once it holds the device, **do not kill it by hand**: the watchdog may
   then reset the unit.
3. The stock `patch.tar` block, so that recovery route keeps working.
4. The stock environment, then **`netRemote &`**, so HMIManager can still reach the unit.
5. **`ulimit -c 0`**: the kernel's `core_pattern` is `core` and `rcS` leaves the core size
   unlimited, so a crashing program would write a core file as big as its memory into
   `APP_DIR`, on flash, every 2 s. To debug a crash, run the program by hand from `/tmp`
   with `ulimit -c unlimited`: the core then lands in RAM.
6. **The VNC server**, in a loop that starts it again 5 s after it exits, but only while
   `VNC_PASSWORD_FILE` exists and holds a password. With no file it starts nothing, so a
   unit gets remote access only once someone puts a password on it
   ([vnc.md](vnc.md) → Start at boot).
7. **A watch for a program that hangs.** The kit's main loop writes `pid count` to `ALIVE`, a new
   count every second. The launcher looks every 5 s, and when the count has not changed for 10 s
   it kills that pid, notes `launcher: showcase (pid 950) gave no sign of life for 10 s, state R
   (running): killed` in the log, and the loop in step 8 starts the program again.
8. Your program in a loop that starts it again 2 s after it exits (a crash costs 2 s),
   backgrounded, because `rcS` waits for the launcher before it starts `syslogd` and
   `netguard`. Checked with a program that exits at once and one that crashes:
   restarts every 2 s at about 1 % CPU, with telnet and the revert still working.

`Simulator` is not started, so your program has the framebuffer, the touch device and the
COM ports to itself.

### When a program hangs

Measured on the SK-102QS-G with a program that never returns from a touch callback: killed 10 to
11 s after the hang and running again 2 s later (up to 17 s in all, because the launcher looks
every 5 s). A hang in `setup()` is caught as well, again and again every 15 s, with telnet still
answering. A showcase frozen for 8 s, and one with both processor cores fully loaded, were left
alone.

- **The screen shows the old picture until then.** A hung program also goes on talking to the PLC,
  because that is another thread, so its bits stay as they are. `plc_momentary()` turns off
  a push-and-hold bit at the restart ([modbus.md](modbus.md)).
- **Work that keeps a callback busy for more than 10 s** must call `hk_alive()` as it goes, or the
  launcher takes it for a hang.
- **A program that never writes the file is not watched**: one that does not use `hk_main()`, or
  was built with a kit from before 2026-12-17.
- A program you start by hand is not watched either, so a debugger can stop it for as long as
  you like.
- **To pause the launched program for longer than 10 s**, for instance to run another program
  by hand on its screen: `kill -STOP PID; mv /tmp/APP.alive /tmp/APP.alive.off`, and to resume
  `mv /tmp/APP.alive.off /tmp/APP.alive; kill -CONT PID`. With no file the launcher does not
  look, and the program keeps the file open, so it writes to the moved file again and the watch
  picks it up. **Do not delete the file**: the program then writes to a deleted file, and stays
  unwatched until it restarts. Seen 2026-12-23: a showcase paused with `kill -STOP` for about
  15 s was killed and started again; with its file deleted it was left alone, but unwatched
  from then on; on a program started by hand, the count went on at the usual path once the
  file was moved back.

## Installing it

The file needs **LF line endings** and **mode 755**. The repository's `.gitattributes`
checks `*.sh` out with LF; if you edited the file with a tool that wrote CRLF,
`(Get-Content -Raw .\launcher\samkoonhmi_launch.sh) -match "`r"` returns True: fix that
before you push it.

```powershell
Import-Module .\tools\SamkoonHmi.psm1
$h = Connect-Hmi 192.168.3.100

# the program first
Invoke-Hmi $h 'mkdir -p /samkoon/custom'
Push-HmiFile $h .\examples\showcase\showcase /samkoon/custom/showcase -Executable

# then the launcher: look at what is there, keep a copy, check the syntax
Invoke-Hmi $h 'ls -l /samkoon/samkoonhmi_launch.sh'      # "No such file" on a stock unit
Invoke-Hmi $h 'mkdir -p /user_data/bak; [ -f /samkoon/samkoonhmi_launch.sh ] && cp -p /samkoon/samkoonhmi_launch.sh /user_data/bak/samkoonhmi_launch.sh.prev'
Push-HmiFile $h .\launcher\samkoonhmi_launch.sh /samkoon/samkoonhmi_launch.sh -Executable
Invoke-Hmi $h 'sh -n /samkoon/samkoonhmi_launch.sh && echo SYNTAX OK'

# reboot and wait for telnet
$h = Restart-Hmi $h -Wait
Invoke-Hmi $h 'tail -2 /user_data/custom_launch.log; ps | grep -v grep | grep -e watchdog -e netRemote -e showcase'
```

Try the program by hand first (from `/tmp`, see [quick-start.md](quick-start.md)) so a launcher never boots a
program that has not run.

## Deploying a new build

A running binary cannot be overwritten in place. Push it under a new name and swap it; the
launcher's loop starts the new one within about 2 s, with no reboot:

```powershell
Push-HmiFile $h .\examples\showcase\showcase /samkoon/custom/showcase.new -Executable
Invoke-Hmi $h 'cd /samkoon/custom && mv showcase.new showcase && killall showcase'
Invoke-Hmi $h 'sleep 3; tail -5 /tmp/showcase.log'
```

## How long a reboot takes

Telnet starts before the launcher, so a launcher that hangs still leaves the shell
reachable. Measured on the SK-102QS-G, from `reboot` to telnet answering:

| Booting into | Telnet back after |
|---|---|
| the stock runtime | about 21 s |
| `showcase` with this template (twice) | about 15 s |
| `showcase` and the VNC server with this template | about 12 s |
| a program with an earlier version of this launcher (twice) | about 70 s |

The 70 s cases are not explained. **Allow 70 s before deciding a unit is unreachable.**

## Open questions

- Does the watchdog reset the unit when nothing holds it? Untested; the template feeds it.
  Test only with telnet open and the revert command ready.
- Why does an SKTool or HMIManager **Download** not go through on a unit with this launcher? It did
  not, over a USB cable (2026-12-21) or over the LAN (2026-12-23): nothing on the unit changed, and the
  launcher and program stayed. Most likely the download needs Samkoon's runtime, which the launcher
  does not start; not confirmed. Revert first, then download.
