# The steps by hand

> **The warranty on the HMI ends the moment you use this technique on it**, even once, and going
> back to SKTool does not bring it back. Use your own demo or spare unit only.

The same steps the skill takes, in Windows PowerShell 5.1 from this folder. You need SKTool 7.1
(its ARM compiler builds the programs; `build.ps1` finds it in `C:\Program Files (x86)\SKTOOL7.1`,
or pass `-SkTool` / set `SKTOOL_DIR`) and the HMI's IP address.

## The addresses

Every example in this kit uses the factory addresses. They can be changed. Put yours in the commands
(`Connect-Hmi`, `-Hmi`, `--tcp`), in the launcher's `ARGS` and in `plc` of the test file.

| Device | From the factory | Changed in |
|---|---|---|
| HMI | `192.168.1.100` | the panel itself, or SKTool |
| Samkoon PLC (FAT, FAs, HAs) | `192.168.1.200`, port 2000 | SamSoar2022: Config → Project Setting → Communication → Net |

The PC needs a free address on the same network, such as `192.168.1.10` with mask `255.255.255.0`. Then
`ping 192.168.1.100` answers. Two devices must not share an address, so with several panels on one LAN,
change all but one.

To change the HMI's address:

- **On the panel**: DIP switches 1 and 3 on, power off and on. The panel opens its parameter page: enter
  the new address, then both switches off, and power off and on again.
- **In SKTool**: double-click the Link under Ethernet, tick **HMI IP**, enter the address, download, power
  off and on.

If the panel already boots a program of yours, go back to the SKTool project first ([launcher.md](launcher.md)
→ Revert): the download does not go through before that, and the DIP switches have not been tried.

## Identify, back up, run

```powershell
Import-Module .\tools\SamkoonHmi.psm1
$h = Connect-Hmi 192.168.1.100            # your HMI's address

# 1. Identify the unit
Push-HmiFile $h .\tools\probe.sh /tmp/probe.sh
Invoke-Hmi $h 'sh /tmp/probe.sh > /tmp/probe.txt; tail -4 /tmp/probe.txt'
```

The last lines of the probe say whether `build.ps1` suits the CPU. Compare the rest with
[../units/sk-102qs-g.md](../units/sk-102qs-g.md). If the verdict is not "build.ps1 as it is", stop: this
kit has not been tried on that model.

```powershell
# 2. Back up /samkoon (the runtime and project) and /user_data, and pull both to the PC
mkdir backup
Invoke-Hmi $h 'df -k /user_data; du -sk /samkoon /user_data'   # room for a copy of /samkoon?
Invoke-Hmi $h 'tar cf /tmp/user_data.tar /user_data' 120000
Invoke-Hmi $h 'mkdir -p /user_data/bak && tar cf /user_data/bak/samkoon.tar /samkoon' 300000
Save-HmiFile $h /tmp/user_data.tar .\backup\user_data.tar      # Match must be True
Save-HmiFile $h /user_data/bak/samkoon.tar .\backup\samkoon.tar
Invoke-Hmi $h 'rm /tmp/user_data.tar'

# 3. Build an example and run it by hand from /tmp (RAM: gone at the next reboot)
.\build.ps1 examples\minimal\minimal.c
Push-HmiFile $h .\examples\minimal\minimal /tmp/minimal -Executable
Invoke-Hmi $h '/tmp/minimal --local > /tmp/minimal.log 2>&1 &'
Get-HmiScreen $h .\screen.png
Invoke-Hmi $h 'killall minimal; rm /tmp/minimal /tmp/minimal.log'
```

The stock HMI keeps running while you do this, so both programs draw on the same screen and both
see your touches. `--local` keeps the lamp in the program's own memory; use `--tcp IP:PORT` for a
PLC ([modbus.md](modbus.md)), after checking that M100 is free in your PLC program. To make a program
own the screen at boot, follow [launcher.md](launcher.md). To write your own, start from
`examples/minimal` and read [graphics.md](graphics.md).
