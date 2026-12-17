# SK-102QS-G

Verified on one demo unit, December 2026. Compare your unit's `tools/probe.sh` output with the first table
before you rely on the rest.

## What probe.sh reported

| Check | Value |
|---|---|
| `systemPara.ini` | `mode=SK-102QS-G`, `softVS=V6.0.0.7` (10.2" panel) |
| Device tree | `PIONEER3 SSC020A-S01A-S` |
| CPU | ARMv7, 2 × Cortex-A7 (part `0xc07`), features include `neon vfpv4` |
| Memory | 115 MB |
| Kernel / libc | Linux 4.9.84 / glibc 2.30 armhf |
| Display | `/dev/fb0` `U:1024x600p-153`, 32 bpp, stride 4096 |
| Touch | ADS7846 at `/dev/input/event0`, `/etc/pointercal` present |
| Serial | `ttyS0` console, `ttyS1`–`ttyS3` COM ports |
| Free space | `/samkoon` about 7 MB, `/user_data` about 28 MB |
| Verdict | ARMv7 with NEON and VFPv4: `build.ps1` as it is |

## Verified

| What | Result |
|---|---|
| Build | `build.ps1` with SKTool 7.1's compiler; static binaries run; builds are deterministic |
| Launcher override | the unit boots a program of ours |
| Going back | deleting `/samkoon/samkoonhmi_launch.sh` and rebooting brings the stock HMI back |
| Reboot | telnet back after about 12–21 s; allow 70 s before calling a unit unreachable |
| Touch | injected taps hit within 1 px; finger taps land 9–20 px from a target, so make buttons at least 60 px |
| Modbus TCP | to a Samkoon FAs PLC on port 2000, unit 1: reads and writes of M and D, reads of Y; 253,493 exchanges in 2 h 21 min with 5 errors, all at boot or at a network restart |
| Network restarts | every 30 minutes on a LAN without internet ([../docs/architecture.md](../docs/architecture.md)) |
| 3D | 516 triangles at 60 frames a second |
| Thai text | Sarabun draws correctly, stacked vowels and tone marks included |
| VNC | viewing and operating, with a password ([../docs/vnc.md](../docs/vnc.md)) |
| Screen off when idle | confirmed by a person at the panel. The touch that wakes a dark screen presses nothing ([../docs/panel.md](../docs/panel.md)) |
| Buzzer | confirmed by ear, at 3 kHz |
| Brightness | none found: the backlight is on or off |
| A PLC that goes silent | every value turns to dashes within 1.6 s, and all are back 0.6 s after it answers again |
| `tests/pump.json`, `tests/showcase-set-reset.json`, `tests/panel-wake.json`, `tests/hold-release.json` | pass against a Samkoon FAs PLC |
| A program that exits or crashes | the launcher starts it again every 2 s |
| A program that hangs | the launcher kills it 10 to 15 s after the hang and starts it again 2 s later |
| A button let go while the link is down | its bit goes to 0 within about 1 s of the link coming back; a press more than about 2 s old by then is not sent |
| Recipes, alarms, trends | `examples/batch` against a FAs PLC, 12-17: `tests/batch.json` passes; what each was put through is in [../docs/recipes.md](../docs/recipes.md), [../docs/alarms.md](../docs/alarms.md) and [../docs/trends.md](../docs/trends.md) |
| Writing several registers at once | the FAs PLC takes FC16: six values with the read-back in 147 ms |
| Files on the flash | 20 restarts without a sync in the middle of saving (about 5,100 saves): nothing lost, nothing damaged (`kit/hk_store.h`) |
| A real power cut | once, while alarms were being written: the program ran again 12 s after the power came back, and recipes, history and log were whole |

## Known limits

| What | Result |
|---|---|
| A button held while the link drops | the bit stays 1 in the PLC until the link is back. Only the PLC's own program can turn it off before that |
| Modbus RTU | tested against the kit's simulated PLC only (`--sim-plc`), not yet with a PLC on a COM port |
| Which `ttyS` is which COM port on the back | not mapped |
| An HMIManager Download on a unit with the launcher override | not tested |

## Another model

Copy this file to `units/<model>.md`, paste your unit's `probe.sh` output into the first table, and record each
step as you verify it: what you ran, what you saw, and what did not work.
