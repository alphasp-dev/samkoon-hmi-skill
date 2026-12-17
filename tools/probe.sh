#!/bin/sh
# probe.sh - identify a Samkoon HMI. READ-ONLY: it reads files and runs status commands,
# and changes nothing on the unit. Run it before anything else on a unit you have not seen.
#
#   Push-HmiFile $h .\tools\probe.sh /tmp/probe.sh      (tools/SamkoonHmi.psm1)
#   Invoke-Hmi $h 'sh /tmp/probe.sh > /tmp/probe.txt; rm /tmp/probe.sh'
#   then read /tmp/probe.txt (it is in RAM, gone at the next reboot)
#
# The VERDICT at the end says whether build.ps1 can target the unit as it is. What each
# section means: docs/architecture.md and docs/toolchain.md.

line() { echo; echo "== $1"; }

line model
cat /proc/device-tree/model 2>/dev/null | tr -d '\000'; echo
for f in /samkoon/samhmi*/system/systemPara.ini; do [ -f "$f" ] && grep -E '^(mode|softVS)=' "$f"; done
line cpu
grep -E '^(model name|Processor|CPU architecture|CPU part|Features|Hardware)' /proc/cpuinfo | sort -u
grep -c '^processor' /proc/cpuinfo | sed 's/^/cores: /'
line memory
grep -E '^(MemTotal|MemFree|MemAvailable)' /proc/meminfo
line kernel
uname -a
busybox 2>&1 | head -n 1
line "C library (only matters for dynamically linked programs)"
ls /lib/ld-* /lib/libc.so* /lib/libc-* 2>/dev/null
line display
for f in name modes virtual_size stride bits_per_pixel; do
  echo "fb0 $f: $(cat /sys/class/graphics/fb0/$f 2>/dev/null)"
done
line "touch and keys"
cat /proc/bus/input/devices
echo "pointercal: $(ls -l /etc/pointercal 2>&1 | sed 's/.* -> /-> /')"
cat /etc/pointercal 2>/dev/null
line serial
ls /dev/ttyS* /dev/ttyUSB* 2>/dev/null
cat /proc/tty/driver/* 2>/dev/null | head -n 8
line storage
df -h 2>/dev/null || df
line "launcher (rcS prefers /samkoon/samkoonhmi_launch.sh when it exists)"
grep -n 'samkoonhmi_launch' /etc/init.d/rcS 2>/dev/null
ls -l /samkoon/samkoonhmi_launch.sh /etc/init.d/samkoonhmi_launch.sh 2>&1
line processes
ps
line network
ifconfig eth0 2>/dev/null | head -n 3
line watchdog
ls -l /dev/watchdog* 2>/dev/null
for p in /proc/[0-9]*; do
  ls -l "$p/fd" 2>/dev/null | grep -q '/dev/watchdog' && echo "held by: $(cat "$p/cmdline" | tr '\0' ' ')"
done

line VERDICT
feat=$(grep -m1 '^Features' /proc/cpuinfo)
arch=$(grep -m1 '^CPU architecture' /proc/cpuinfo | sed 's/.*: *//')
if [ "$arch" = "7" ] && echo "$feat" | grep -q vfpv4 && echo "$feat" | grep -q neon; then
  echo "ARMv7 with NEON and VFPv4: build.ps1 as it is (static, musl, hard-float)."
elif [ "$arch" = "7" ] && echo "$feat" | grep -q neon; then
  echo "ARMv7 with NEON but no VFPv4 (a Cortex-A8?): try build.ps1 -Fpu neon. Not tested."
elif [ "$arch" = "7" ]; then
  echo "ARMv7 without NEON: try build.ps1 -Fpu vfpv3-d16. Not tested."
else
  echo "CPU architecture '$arch': build.ps1 targets ARMv7 only. Not supported yet."
fi
bpp=$(cat /sys/class/graphics/fb0/bits_per_pixel 2>/dev/null)
[ "$bpp" = "32" ] || echo "Framebuffer is ${bpp:-?} bpp: the kit draws 32 bpp only."
[ -c /dev/input/event0 ] || echo "No /dev/input/event0: the kit's touch code will not find the panel."
[ -f /etc/pointercal ] || echo "No /etc/pointercal: touch calibration is missing."
grep -q '/samkoon/samkoonhmi_launch.sh' /etc/init.d/rcS 2>/dev/null \
  || echo "rcS does not name /samkoon/samkoonhmi_launch.sh: the launcher override (docs/launcher.md) will not work."
echo "Model and screen: compare with units/ before trusting anything else in the docs."
