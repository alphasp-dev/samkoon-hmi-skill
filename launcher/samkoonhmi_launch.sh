#!/bin/sh
# samkoonhmi_launch.sh - boots your own program on a Samkoon HMI in place of the stock HMI.
#
# WARRANTY: the HMI's warranty ends the moment you use this technique on it. Going back to the
# stock HMI does not bring it back. Use your own demo or spare unit only.
#
# The stock boot script (/etc/init.d/rcS) runs /samkoon/samkoonhmi_launch.sh, when that
# file exists, instead of the stock /etc/init.d/samkoonhmi_launch.sh. Copy this file there
# with LF line endings and mode 755. How it works and how to install it: docs/launcher.md.
#
# REVERT: rm /samkoon/samkoonhmi_launch.sh ; reboot    (the stock HMI comes back untouched)
#
# Set these lines for your program:
APP=showcase                          # a static binary in APP_DIR
ARGS="--tcp 192.168.1.200:2000"       # its options (./APP --help lists them)
APP_DIR=/samkoon/custom
LOG=/tmp/$APP.log                     # in RAM; emptied at a restart once it passes 1 MB
ALIVE=/tmp/$APP.alive                 # the program's sign of life, in RAM
VNC_PORT=5900                         # VNC runs only while the file below holds a password
VNC_PASSWORD_FILE=$APP_DIR/vnc-password

echo "custom launcher ran at $(date)" >> /user_data/custom_launch.log
# The stock runtime holds /dev/watchdog open. Whether the watchdog resets the unit when
# nobody does is not known, so feed it: BusyBox's applet daemonizes and kicks every 5 s.
# Once it holds the device, do not kill it by hand.
watchdog -t 5 /dev/watchdog
# Keep the vendor's recovery routes: the patch.tar drop and netRemote (HMIManager).
if [ -f /user_data/patch.tar ]; then tar xvf /user_data/patch.tar -C / ; rm -rf /user_data/patch.tar ; fi
# The stock launcher's environment, so netRemote runs as it does there.
export QT_QWT_FONTDIR=/usr/local/qte/lib/fonts
export TSLIB_ROOT=/usr/local/tslib
export TSLIB_CALIBFILE=/etc/pointercal
export TSLIB_CONFFILE=$TSLIB_ROOT/etc/ts.conf
export TSLIB_PLUGINDIR=$TSLIB_ROOT/lib/ts
export TSLIB_CONSOLEDEVICE=none
export LD_LIBRARY_PATH=$LD_LIBRARY_PATH:$TSLIB_ROOT/lib:/samkoon/iptables/lib
export TSLIB_FBDEVICE=/dev/fb0
export TSLIB_TSDEVICE=/dev/input/event0
export QWS_MOUSE_PROTO="Tslib:/dev/input/event0  Tslibvcn:/dev/input/event1 intelliMouse:/dev/input/mice"
export QWS_USB_KEYBOARD=/dev/input/event1
export SAMKOON_HOME=/samkoon/samhmi3.4
export PATH=$PATH:$SAMKOON_HOME/driver
/samkoon/samhmi3.4/bin/netRemote &
# No core files: the kernel's core_pattern is "core" and rcS leaves the size unlimited, so a
# program that crashes would write APP_DIR/core, as big as its memory, to flash every 2 s and
# can fill /samkoon. To debug a crash, run the program by hand from telnet:
#   cd /tmp && ulimit -c unlimited && $APP_DIR/APP ...     (the core lands in /tmp, in RAM)
ulimit -c 0
# The VNC server (docs/vnc.md), kept running while VNC_PASSWORD_FILE exists and its first
# line is not empty; with no file nothing starts. Checked every 5 s, so to stop it:
# rm the file, then killall vncserver. Put the file back and it starts within 5 s.
# Its output goes to /dev/null: it logs every frame it sends, and /tmp is RAM.
( cd /tmp && while true; do
  pw=
  [ -f "$VNC_PASSWORD_FILE" ] && pw=$(head -n 1 "$VNC_PASSWORD_FILE" | tr -d '\r')
  if [ -n "$pw" ] && ! pidof vncserver > /dev/null; then
    /usr/sbin/vncserver -P "$VNC_PORT" -p "$pw" -w /usr/vncwww > /dev/null 2>&1
  fi
  sleep 5
done ) &
# A program that hangs. The kit's main loop writes "pid count" to ALIVE, a new count every
# second. Looked at every 5 s: the same count three times running means nothing for 10 s, so
# the program is killed and the loop below starts it again. A program that never writes the
# file is not watched. To freeze yours for longer (a debugger, killall -STOP), start it by hand.
( last= ; same=0
while true; do
  sleep 5
  now=
  [ -f "$ALIVE" ] && read -r now < "$ALIVE"
  if [ -n "$now" ] && [ "$now" = "$last" ]; then same=$((same + 1)); else same=0; fi
  last=$now
  [ "$same" -lt 2 ] && continue
  pid=${now%% *}
  state=$(sed -n 's/^State:[^A-Z]*//p' "/proc/$pid/status" 2>/dev/null)
  kill -9 "$pid" 2>/dev/null &&
    echo "launcher: $APP (pid $pid) gave no sign of life for 10 s, state $state: killed" >> "$LOG"
  last= ; same=0
done ) &
# The program, started again 2 s after it exits, so a crash costs 2 s. Backgrounded,
# because rcS waits for this script before it starts syslogd and netguard.
# To deploy a new build: push it as APP.new, then  mv APP.new APP; killall APP
cd "$APP_DIR" && ( while true; do
  [ -f "$LOG" ] && [ "$(wc -c < "$LOG")" -gt 1000000 ] && : > "$LOG"
  rm -f "$ALIVE"
  HK_ALIVE="$ALIVE" ./"$APP" $ARGS >> "$LOG" 2>&1
  sleep 2
done ) &
