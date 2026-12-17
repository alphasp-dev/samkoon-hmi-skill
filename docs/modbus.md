# Talking to a PLC: Modbus RTU and TCP

`kit/hk_plc.h` is a Modbus **master** (the HMI asks, the PLC answers) over a COM port (RTU)
or Ethernet (TCP), with a local copy of the PLC addresses the screen shows.

## Addresses: the Samkoon map, counted from 0

The kit speaks in Samkoon PLC terms and turns them into Modbus **protocol addresses counted
from 0**, as SamSoar2022's Modbus map and every Samkoon tool do:

| PLC area | Modbus function | Protocol address | Example |
|---|---|---|---|
| X (inputs) | FC02 read | `0 + n` | X0 = 0 |
| Y (outputs) | FC01 read / FC05 write | `10000 + n` | Y0 = 10000 |
| M (relays) | FC01 read / FC05 write | `30000 + n` | M100 = 30100 |
| D (16-bit words) | FC03 read / FC06 write | `40000 + n` | D100 = 40100 |

- **Samkoon's 40000 is not the `4xxxx` notation** some other tools use. It is a 0-based
  offset: D0 is sent as address 40000 (`9C 40`). A master that counts from 1 (Base 1) needs
  40001 for D0.
- **X and Y are numbered in octal** on the PLC (X0–X7, X10–X17, no X8 or X9): X10 is n = 8,
  Y17 is address 10015. In the kit `{ 'Y', 8 }` means Y10.
- Another PLC brand needs a different `plc_base()`: one function, four numbers.

## Choosing the link

Every kit app takes these options (from `PLC_USAGE`):

```
--local                no PLC: writes land in local memory (the default)
--tcp IP[:PORT]        Modbus TCP (port 502 unless given)
--port DEV             Modbus RTU on a serial port, e.g. /dev/ttyS1
--baud N  --parity N|E|O  --station N  --rs485
--sim-plc              a simulated PLC behind a pseudo-terminal (tests the RTU path)
--probe                ask every serial port for D0, read-only, and exit
```

- **TCP port: 502 is the Modbus standard, but a Samkoon FAs PLC set up as a TCP slave in
  SamSoar2022 answered on 2000**, with 502 closed. Give the port: `--tcp 192.168.3.200:2000`.
  The unit ID is `--station` (default 1).
- **RTU**: `ttyS1`–`ttyS3` are the COM ports; `ttyS0` is the console, never a PLC. Which
  `ttyS` is which COM on the back panel is not mapped yet: `--probe` asks all of them.
  `--rs485` switches on the kernel's RS485 mode (RTS high while sending) for a port whose
  transceiver needs it; the SSC020A driver accepts it on all three ports. If a wired PLC
  stays silent, try it before suspecting the wiring.
- **`--sim-plc`** runs a Modbus RTU slave in a second thread behind a pseudo-terminal, with
  its own memory and one rung, Y0 = M100 (`plc_sim_logic`). The master's frames and CRCs
  then cross a real serial link with no hardware on the bench.

## Using it in an app

```c
static const HkBlock WATCH[] = { { 'M', 100, 3 }, { 'Y', 0, 8 }, { 'D', 100, 3 } };

static int setup(void) { return plc_watch(WATCH, 3); }     /* what to poll */

/* on the UI thread, any time: */
int v;
if (get_bit((Addr){ 'Y', 0 }, &v)) { /* v is the PLC's Y0 */ } else { /* unknown: draw dashes */ }
if (get_word(100, &v, 1)) { /* D100 as a signed 16-bit value */ }
put_value((Addr){ 'M', 100 }, 1);                          /* queue a write, returns at once */
hold_bit((Addr){ 'M', 101 }, 1);                           /* a push-and-hold button: finger down */
hold_bit((Addr){ 'M', 101 }, 0);                           /* finger up, wherever it is by then */
```

**Use `hold_bit()` for every push-and-hold (momentary) button**, never two `put_value()` calls:
its 0 is sent until the PLC confirms it, also after a lost link. If nothing else writes that
address, name it in `setup()` too: `plc_momentary(list, count)` sends each one a 0 at the first
contact, which settles a button that was held when the program was killed or the power went.

### The heartbeat: letting the PLC see that the panel is gone

While the link is down the PLC keeps a held button's 1, and only its own program can clear it.
`plc_heartbeat(500)` in `setup()` gives it something to watch: D500 counts up every 500 ms (1 to
9999, then 1 again) while the link is up **and** the app's main loop runs, so it also stops when the
screen hangs. At the end of the PLC's program (SamSoar2022), for a push-and-hold bit M101:

```
LDW=  D500  D501          the same number as in the last scan ...
TON   TV190 K20           ... for 2 s

LD    M8151               remember it for the next scan
MOV   D500  D501

LD    T190                nothing new for 2 s: the panel is gone
RST   M101  K1
```

The order matters: the comparison comes before the MOV. D500, D501 and T190 must be free in the PLC's
program. The panel's half was measured (a change every 500 ms, 568 ms at most; it stops when the
program is frozen); **the rungs have not been tried on a PLC yet.** The showcase and `examples/datalog`
write D500.

`get_bit()` / `get_word()` return 0 when the last read of that address failed. Show that
(the examples draw `----`); never show a stale value as if it were live.

## How the comm thread behaves

The UI thread never waits for the PLC. A second thread owns the link:

- **One cycle every 100 ms** (`PLC_POLL_MS`): send queued writes, then read each watched
  block, sending any write queued meanwhile between blocks. A write queued during the wait
  wakes the thread at once, so a tap reaches the PLC without waiting for the cycle.
- **Timeouts**: 300 ms for a serial reply, 500 ms for a TCP reply.
- **A write is sent up to 3 times** if its reply is lost. FC05/FC06 write the same value
  again, so a repeat is harmless. A PLC exception reply is not repeated.
- **A write older than 2 s is dropped**, not sent (`PLC_WRITE_AGE_MS`; a connect in progress can
  add 1 s): a START pressed while the link is down does not start the machine when it comes
  back. The log says `write M100 = 1 dropped, 2.9 s old`.
- **The 0 of a push-and-hold button is the exception**: it stays owed until the PLC confirms it,
  through any number of reconnects. The log says `M101: the 0 arrived 4.7 s after it was due`.
- **A closed TCP link discards what the PLC had not acknowledged** (`SO_LINGER` 0). After a plain
  `close()` Linux goes on sending it for a few seconds: on the bench a bit turned itself on 1 s
  after a short cut, though the program had already given that write up.
- **TCP reconnects**: a lost or malformed reply closes the socket and the next exchange
  reconnects at once. A failed connect waits 1 s before the next attempt. Exchanges skipped
  during that second count as neither sent nor failed (`MB_NOLINK`); a write waits for the
  next attempt and the skipped tries do not use up its 3.
- **Link state** (`plc_link()`): ONLINE after a good exchange, CONNECTING before the first
  answer, NO ANSWER after 3 failures in a row or as soon as the PLC does not take a TCP
  connection. An exception reply counts as an error, not as a failure in that run: the PLC
  answered. Only the block with the wrong address is unknown then.
- **While the link reads NO ANSWER, every watched address is unknown** (`get_bit()` and
  `get_word()` return 0), all at once. Measured on the SK-102QS-G with a PLC that went silent:
  1.6 s until the last value turned to dashes, 0.6 s until all were back after it answered
  again. Until 2026-12-17 each block waited for its own read to fail, about 1 s a block, so a
  page with ten blocks would have shown old values as live for some 10 s.
- **The log** (stdout) stamps each connect, drop and failed connect with the uptime, writes
  one line a minute while a connect keeps failing, and notes replies slower than 150 ms.
- **The log is emptied when it passes 1 MB**: it lives in RAM, and every write is a line in it.
- The MQTT gateway's addresses ([mqtt.md](mqtt.md)) are read in the same cycle, as a second list
  beside `plc_watch()`'s. Up to 16 blocks each.
- `plc_stats()` gives the OK / ERR counts and the last write; `plc_hist()` the slowest reply
  of each cycle over the last 29 s (the showcase footer draws it).

## What the bench showed

A Samkoon FAs PLC on the same switch as an SK-102QS-G, over Modbus TCP:

- The map holds: what the HMI wrote at 30100 / 40100 / 40102 read back from the PLC at the
  same addresses, from the HMI and from a PC.
- The PLC serves a second client while the HMI polls (reads from a PC went through).
- **It answered within 150 ms or not at all.** For about ten minutes once it sometimes did
  not answer (5 drops); a lost ENTER on the keypad in one of those gaps is why writes are
  repeated now.
- **Most drops are the HMI's own network, not the PLC.** Over 2 h 21 min (2026-12-16) the
  showcase had 5 errors in 253,498 exchanges: one at boot and one at each of the unit's
  network restarts, every 30 minutes ([architecture.md](architecture.md) → The network
  restarts every 30 minutes). A PC reading the PLC every 100 ms through one of those
  restarts got all 6,544 answers, none slower than 100 ms.
- **A push-and-hold button let go during a cut** goes to 0 within about 1 s of the link coming
  back, and a press more than about 2 s old by then does nothing (`tests/hold-release.json`).
  In 40 cuts of 0.2 to 3 s at random moments no bit was left on. Until 2026-12-17 the 0 was
  given up after 3 tries and the bit stayed 1.
- **While the link is down the PLC keeps the 1.** Nothing on the panel can change that; only the
  PLC's own program can (The heartbeat, above). Until it does, do not let a push-and-hold button move anything that
  is dangerous when it keeps running.
- While SamSoar2022 downloaded a program into it, the PLC left the network for 12 minutes;
  the HMI kept trying once a second, logged one line a minute, and reconnected by itself.
- After boot the first connect can fail with "Network unreachable" because the link is not
  up yet; the next attempt, 1 s later, connected.

## Checking from the PC

`tools/ModbusTcp.psm1` reads (and only reads) a PLC from the PC, to check what an HMI
program wrote, independently of the HMI:

```powershell
Import-Module .\tools\ModbusTcp.psm1
Read-SamkoonPlc -Ip 192.168.3.200 -Port 2000 -Name M100 -Count 3   # M100..M102
Read-SamkoonPlc -Ip 192.168.3.200 -Port 2000 -Name Y0 -Count 8     # Y0..Y7 (Y names are octal)
Read-ModbusTcp -Ip 192.168.3.200 -Port 2000 -Function 3 -Address 40100 -Count 3
```

It has no write function on purpose.
