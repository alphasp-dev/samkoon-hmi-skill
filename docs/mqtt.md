# The panel as an MQTT gateway

Every program built with the kit can pass PLC values to an MQTT broker and take commands from it.
The program has no MQTT code in it: **the screen is the C program, the gateway is one settings
file**, `gateway.json`, beside the program on the panel. Change the file and the payload, the
topics or the broker change, with no build and no restart.

```
PLC  <-- Modbus -->  panel (any kit program + gateway.json)  <-- MQTT -->  broker  <-->  dashboard
```

## Start

1. Copy `examples/gateway/gateway.json` to this folder's root and put in your broker, topics and
   addresses. Git ignores `/gateway*.json`, because the file may hold a password.
2. Send it to the panel:

   ```powershell
   .\tools\Set-HmiGateway.ps1 gateway.json -Hmi 192.168.3.100
   ```

   The panel checks the file first. A mistake is named with its line and nothing changes; a good
   file is in use some seconds later, and the last lines of the log say whether the broker took
   the connection.
3. `-Remove` takes the file away: the gateway says "offline" and stops, the screen goes on.

`examples/gateway/gateway.c` is a page that shows both links, every value in the file with its
address, and the last command: useful while setting up.

## The settings file

JSON, and `//` comments are allowed. **A payload is written the way it goes over the wire, with an
address wherever a value belongs**:

```json
{
  "broker": { "host": "192.168.3.101", "port": 1883, "username": "", "password": "" },
  "status": "factory/line1/status",
  "publish": [
    { "topic": "factory/line1/data", "everyMs": 1000,
      "payload": { "flow": "D100/10", "pump": "Y0", "plcOnline": "$plc" } }
  ],
  "subscribe": [
    { "topic": "factory/line1/set",
      "payload": { "setpoint": "D102 0..500", "start": "M100" } }
  ]
}
```

sends `{"flow":12.3,"pump":true,"plcOnline":true}` every second, and on
`{"setpoint":250,"start":true}` writes D102 = 250 and M100 = 1.

| Setting | Meaning | If left out |
|---|---|---|
| `broker.host`, `port` | name or IP address, and port | port 1883 |
| `broker.clientId` | must be different on every device of one broker, or they throw each other out | `hmi-` and the panel's network address |
| `broker.username`, `password` | the login | none |
| `broker.keepAliveSec` | 5 to 3600; a silent broker is noticed after about half of it plus 5 s | 20 |
| `status` | topic that holds `online` or `offline`, retained. The broker itself sends `offline` when the panel is gone (last will) | none |
| `publish[].topic`, `payload` | where and what | |
| `publish[].everyMs` | 100 to 86400000 | 1000, or never with `onChange` |
| `publish[].onChange` | `true` = also when a value changes, at most every 100 ms | `false` |
| `publish[].qos`, `retain` | 0 or 1; `true` = the broker keeps the last message for newcomers | 0, `false` |
| `subscribe[].topic`, `payload`, `qos` | `+` and `#` may be used in the topic | qos 0 |
| `subscribe[].acceptRetained` | `true` = carry out a message the broker had kept. See below before using it | `false` |

`$client` in a topic becomes the client id, so one file can serve many panels. A name that is not
in this table is an error, so a spelling mistake does not go unnoticed. Limits: 16 topics out and
16 in, 512 values, 64 names with `@`, payloads of 5 KB out and 16 KB in (a longer message coming
in is passed over).

### What can stand for a value

| Written | Is |
|---|---|
| `"M100"`, `"Y0"`, `"X10"` | a bit, `true` or `false`. **X and Y are octal, as on the PLC**: there is no X8 |
| `"D100"` | a whole number, -32768 to 32767 |
| `"D100:uint16"`, `"D100:int32"`, `"D100:float"` | 0 to 65535; two registers as one number, low word in D100 |
| `"D100/10"`, `/100`, `/1000` | with decimals: 123 is sent as 12.3, and 12.3 received is written as 123 |
| `"D102 0..500"` | for `subscribe`: the values allowed, as they are in the payload |
| `"@recipe"` | a value that lives on the panel and not in the PLC; the screen's program uses it (below) |
| `"$plc"`, `"$time"`, `"$client"` | is the PLC answering; the panel's clock; the client id. For `publish` |
| `"'LINE 1'"` | a text, sent as it is. The single quotes are needed, so that `"D10O"` is an error and not a text |
| `5`, `true`, `null`, `{ }`, `[ ]` | themselves; a payload may be nested |

Addresses are written as in SamSoar2022 (D100), not as Modbus numbers. A payload can also be a
single value: `"payload": "D100/10"` sends `12.3`.

## What protects the PLC

MQTT commands come from a network, so the gateway is strict:

- **Only what is under `subscribe` can be written**, M and D only. A Y or X there makes the file
  invalid: the PLC's own program should drive its outputs.
- **A message is carried out whole or not at all.** One value outside its range, of the wrong
  kind, or not valid JSON, and nothing of it is written. Names the file does not know are passed
  over. The reason is in the log and in `gateway_state()`.
- **Old commands do not run.** A retained message is refused, and the broker does not keep
  messages for a panel that was away (clean session), so nothing starts by itself when the panel
  or the link comes back. `acceptRetained` lifts the first half: for a setpoint, never for a start.
- **A command that arrives while the PLC does not answer is refused**, not kept for later.

What it cannot do for you: **whoever may publish on a `subscribe` topic operates the machine.** Use
a broker with a login and your own topics, never a public test broker for a real machine, and keep
the interlocks in the ladder. There is no TLS yet, so the password crosses the network readable.
Do not build push-and-hold over MQTT: if the link drops, the release never arrives.

## What happens when

| | |
|---|---|
| The PLC stops answering | its values are sent as `null` and `$plc` as `false`, within about 1.5 s; never the last number as if it were live |
| The broker goes away | the panel tries again after 1, 2, 5 and then every 10 s. What would have been sent meanwhile is not kept |
| The panel restarts | it connects again by itself, about 10 s after the restart |
| A new settings file | in use within about 2 s; the old `status` topic gets `offline` first |
| A settings file with a mistake | the old settings go on working; the log and `file_error` say what is wrong |
| A message every 50 ms for 30 s | all 544 were written to the PLC |

## For the program

Nothing is needed: `hk_main()` starts the gateway and reads its addresses from the PLC beside the
screen's own. `--gateway FILE` names another file, `--check FILE` says what a file does and exits.
A program that wants more:

```c
HkGateway g; gateway_state(&g);      /* g.link: 2 connected, 1 connecting, 0 no, -1 bad file, -2 no file */
double v;
if (tag_get("recipe", &v)) { }       /* "@recipe" in the file: what MQTT sent last, 0 = nothing yet */
tag_set("mode", 2);                  /* "@mode" under publish: what the screen wants to send */
HkGwField f;
for (int i = 0; gateway_field(i, &f); i++) { }   /* every value in the file: f.name, f.addr, f.value */
```

A button that should send a message and touch no PLC address: `tag_set()`, with the name in a
topic that has `onChange`.

## The network

A broker on the same network needs nothing more. For a broker on the internet the panel needs a
gateway address and a name server; the bench panel had neither, so this is **not tested**. Ports
that need TLS (8883) do not work.

## What was tested (SK-102QS-G, FAs PLC, 2026-12-17)

A broker on the PC (Aedes), everything in the tables above, and: login right and wrong, QoS 0 and
1, retained commands before a restart, the broker stopped for 8 s, the broker's network silent for
30 s, the PLC silent for 12 s, a restart of the panel, a 100 KB message, 34 settings files of which
30 had one mistake each, and the kit's own screen tests with the gateway connected
(`showcase-set-reset`, `hold-release`, `panel-wake`, `pump`, `datalog`: all passed). The showcase
with the gateway takes 8 MB of memory; the CPU was 96 % idle at 20 commands and 10 messages a second.

Not tested: 24 hours, another broker than Aedes, a broker on the internet.
