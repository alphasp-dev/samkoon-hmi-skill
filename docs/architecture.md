# How the panel works

What a program of your own needs to know. Read from an **SK-102QS-G**; other models may differ, and
`tools/probe.sh` prints the same facts for yours.

## Hardware

| Part | SK-102QS-G |
|---|---|
| Chip | SigmaStar SSC020A: 2 × ARM Cortex-A7, ARMv7, NEON, VFPv4 |
| RAM | 115 MB |
| 3D | no GPU: 3D is drawn by the CPU ([3d.md](3d.md)) |
| Display | `/dev/fb0`, **1024 × 600, 32 bpp**, stride 4096 bytes |
| Touch | resistive, single touch, `/dev/input/event0` ([touch.md](touch.md)) |
| Serial | `ttyS1`, `ttyS2`, `ttyS3` = the COM ports. **Never use `/dev/ttyS0` for a PLC**: it is the console |

Do not assume the resolution from the model name; read it from `/sys/class/graphics/fb0/modes`.

## Software

Linux 4.9.84 with BusyBox and glibc 2.30. The HMI you see is Samkoon's program `Simulator`, which draws the
project SKTool downloads. `build.ps1` links **statically**, so a program of yours needs nothing from the
unit ([toolchain.md](toolchain.md)).

**The load average reads about 5 on an idle unit**: driver threads that sleep uninterruptibly count as
load. Judge CPU use with `top -b -n 1`.

## Storage

| Mount | Writable | Holds |
|---|---|---|
| `/`, `/config`, `/usr/local` | no | the system: nothing you do from the shell can damage it |
| **`/samkoon`** | **yes** | the stock runtime, the downloaded project, the launcher override, your program (about 7 MB free) |
| **`/user_data`** | **yes** | logs, room for backups (about 28 MB free) |
| `/tmp` | yes | RAM: gone at reboot |

```
/samkoon/samkoonhmi_launch.sh       the launcher override: absent on a stock unit
/samkoon/custom/                    where this kit puts your program
/etc/pointercal                     the touch calibration of this unit
/tmp/messages                       the system log
```

## Boot

The boot script starts telnet first, then runs **`/samkoon/samkoonhmi_launch.sh`** if that file exists, and
the stock launcher otherwise. The override must put every long-running program in the background, because the
boot script waits for it. How to use it: [launcher.md](launcher.md).

Recipes, alarms, history, macros and MQTT are features of `Simulator` and the project. A program of your own
gets none of them. The VNC server is a program of its own that can run beside yours ([vnc.md](vnc.md)), and
the kit brings its own MQTT ([mqtt.md](mqtt.md)), data log ([usb.md](usb.md)), recipes
([recipes.md](recipes.md)), alarms with a history ([alarms.md](alarms.md)) and trends ([trends.md](trends.md)).

## Telnet has no password

Telnet on port 23 logs in as `root` with no password, and that is how the tools here work. Anyone on the same
network can do the same, so keep the HMI on a network you control and never reachable from the internet.

Telnet needs the Ethernet cable. With a USB-A to USB-C cable to a Windows PC, the SK-102QS-G shows up as
Samkoon's own download device ("SK60 HMI", USB id `5345:5289`, on the driver SKTool installs), not as a
network adapter, so the tools here have nothing to connect to over USB.

## The network restarts every 30 minutes

On a LAN with no way to the internet, the unit sets its own network up again about every 30 minutes, and
every open TCP connection drops. It also does so within about 20 s of an Ethernet cable being plugged back in.
The kit's Modbus link reconnects by itself. A program has to live with it: reconnect at once, and do not take a
short NO ANSWER on that schedule for a fault of its own.

## WiFi

Samkoon's USB WiFi dongle (the one sold with the `-G` models, 2.4 GHz) works under the launcher: on
2026-12-23 an SK-102QS-G on an office WiFi sent its internet traffic over WiFi and kept the PLC on the
Ethernet port. How to join a network from the shell is not in this release.

Telnet (root, no password) and VNC answer on the WiFi network too, so put the unit only on a network you
control.

## Going back

From least to most drastic:

1. `rm /samkoon/samkoonhmi_launch.sh; reboot` over telnet: the stock HMI comes back.
2. Put your backups back (`tar xf` of the files you pulled, [quick-start.md](quick-start.md)).
3. HMIManager (it comes with SKTool) **Download**: send the project again.
4. HMIManager **Firmware**: flash the unit.

With a custom launcher in place, a Download from SKTool / HMIManager does not go through, over USB or the LAN
(tried 2026-12-21 and 2026-12-23: nothing on the unit changed), so always do step 1 before a Download.
**None of these brings the warranty back.**
