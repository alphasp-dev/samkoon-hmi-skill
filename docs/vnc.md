# Remote view over VNC

The unit carries a VNC server: Samkoon's own `vncserver`, built on libvncserver, at
`/usr/sbin/vncserver` (the same file is at `/samkoon/samhmi3.4/bin/net/vncserver`). The
stock runtime starts it itself (`vncserver -P <port> -w /usr/vncwww`) and restarts it when
it dies; which SKTool setting turns that on was not checked. A program of your own gets
nothing from the stock runtime, but the server is a program of its own, so you can start
it next to yours.

## Start at boot

The launcher template ([launcher.md](launcher.md)) starts the server at boot and keeps it
running, as long as a password file is on the unit. The password is never in the launcher,
so the launcher can go in a repository. Set it once over telnet:

```sh
echo '<password>' > /samkoon/custom/vnc-password && chmod 600 /samkoon/custom/vnc-password
```

- The launcher's settings `VNC_PORT` (5900) and `VNC_PASSWORD_FILE`
  (`$APP_DIR/vnc-password`) say where. The first line of the file is the password; a
  Windows line ending is stripped. With no file, or an empty first line, no server starts:
  the launcher never starts one without a password.
- Every 5 s the launcher starts the server again if it is not running. The server stays in
  the foreground, so the loop waits on it and starts it again 5 s after it exits.
- **The file is the switch, also while the unit runs**: to stop the server, remove the file,
  then `killall vncserver`; put the file back and it starts within 5 s. `killall` alone
  brings it back in 5 s.
- Anyone with a shell on the unit can read the password, from the file or from `ps`, but
  the shell is root with no password anyway.

## Start and stop by hand

Over telnet, on a unit whose launcher does not start it:

```sh
(cd /tmp && setsid nohup /usr/sbin/vncserver -P 5900 -p <password> -w /usr/vncwww > /dev/null 2>&1 &)
netstat -ltn                  # 5900 (VNC) and 5800 (the web pages) are listening
killall vncserver             # stop
```

- `setsid nohup … &` inside `( )` keeps it running after the telnet session closes.
- Send its output to `/dev/null`. It logs every socket write, about 4 KB for one full
  frame, and `/tmp` is RAM: on a 115 MB unit with the showcase running about 50 MB is free.
- Each stop leaves a kernel `WARNING` in `dmesg` (`ida_remove called for id=65 which is not
  allocated`, from `vncserver`) as its input device goes away. It is harmless: the server
  started again normally after each one.

Options, from its usage text: `-P` port (default 5901), `-p` password, `-w` the web
client's folder, `-f` framebuffer device (default `/dev/fb0`), `-r` rotation (0, 90, 180,
270), `-s` scale (20, 30, 50, 100, 150), `-R host:port` reverse connection, `-n` desktop
name, `-b` swap red and blue (for Rockchip framebuffers; not needed here). The usage text
also names the variables `VNC_PORT` and `VNC_PASSWORD` (not tried).

## Connect

- A VNC viewer: `<unit-ip>:5900` (display 0 in viewers that count displays from 5900).
- A browser: `http://<unit-ip>:5800/novnc/vnc.html`, host `<unit-ip>`, port 5900. The
  server answers the browser's WebSocket on the VNC port itself, so no proxy is needed.
  Checked with a WebSocket handshake from a script; not opened in a browser yet.

## What was checked (SK-102QS-G, 2026-12-16)

| Check | Result |
|---|---|
| Password | VNC password authentication only (RFB security type 2); a wrong password is refused |
| Picture | 1024 × 600, 32 bpp; a full raw frame in about 310 ms on the LAN; every pixel sampled equals `/dev/fb0` (the framebuffer stores B, G, R, A and the server sends the colours right, so no `-b`) |
| Idle | 0 % CPU with no viewer connected |
| Browser | the WebSocket upgrade on 5900 answers `101`; port 5800 serves `/usr/vncwww` |
| Input | the server creates "Generic VNC Input" through `/dev/uinput`, which appears as `/dev/input/event1` (keyboard and pointer). A click arrives as `ABS_X`, `ABS_Y` in screen pixels, `BTN_TOUCH` 1, then 0. The device reports a range of 0..4095, but the values are pixels: a click at the bottom-right corner reads 1023, 599 |
| Operating | a kit program takes viewers' clicks (below): tab changes, SET / RESET writing M100 and the keypad, all by clicks sent from a VNC client script; the automatic test passed on the same build |
| At boot | with the launcher template and a password file: listening on 5900 and 5800 when telnet came back (12 s after `reboot`), the showcase holding its input device 5 s after it started; started again 5 s after `killall`; stayed down with the file removed and came back with it put back; the right password let in and a wrong one refused |

## Operating the panel from a viewer

A kit program reads the server's input device next to the touch panel (`hk_main()` in
`kit/hk_app.h`, the device code in `kit/hk_touch.h`): a viewer's click is a tap, and a drag
is a drag, through the same callbacks. Built 2026-12-16; a drag over VNC has not been tried.

- The program finds the device by name ("VNC Input"), not by number, looks for it again
  every 2 s while no server runs, and lets go of it when the server stops, so the server
  can be started and stopped while the program runs. The log says
  `VNC input on /dev/input/event1 …` and `VNC input closed`.
- One pointer at a time: while a finger is on the panel, a viewer's press is ignored, and
  the other way round.
- The kernel passes an `ABS_X` / `ABS_Y` on only when the value changes, so a second click
  in the same row or column brings no new coordinate for it. The kit reads the position
  back from the device when it opens it; without that, the first click of a freshly
  started program landed at y = 0 (seen on the unit).
- To let viewers watch without operating, set `.vnc_view_only = 1` in the `HkApp`.

**Every button that writes the PLC can now be pressed by anyone with the password.** VNC
passwords count only their first 8 characters, and the picture and input travel
unencrypted. Keep the server on the machine's own network, never reachable from the
internet, and decide who may operate the machine remotely before you start a server on a
machine that runs.
