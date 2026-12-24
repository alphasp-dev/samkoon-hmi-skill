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
   .\tools\Set-HmiGateway.ps1 gateway.json -Hmi 192.168.1.100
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
  "broker": { "host": "192.168.1.101", "port": 1883, "username": "", "password": "" },
  "status": "factory/line1/status",
  "publish": [
    { "topic": "factory/line1/data", "everyMs": 1000,
      "payload": { "flow": "D100/10", "pump": "Y0", "setpoint": "D102", "start": "M100",
                   "plcOnline": "$plc" } }
  ],
  "subscribe": [
    { "topic": "factory/line1/set",
      "payload": { "setpoint": "D102 0..500", "start": "M100" } }
  ]
}
```

sends `{"flow":12.3,"pump":true,"setpoint":200,"start":false,"plcOnline":true}` every second, and on
`{"setpoint":250,"start":true}` writes D102 = 250 and M100 = 1.

| Setting | Meaning | If left out |
|---|---|---|
| `broker.host`, `port` | name or IP address, and port | port 1883, or 8883 with `tls` |
| `broker.tls` | `true` = an encrypted connection that checks the broker (see TLS below) | `false` |
| `broker.ca` | with `tls`: the CA file to trust, on the panel | Let's Encrypt's roots, built in |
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
the interlocks in the ladder. Without TLS (below) the password crosses the network readable.
Do not build push-and-hold over MQTT: if the link drops, the release never arrives.

## What happens when

| | |
|---|---|
| The PLC stops answering | its values are sent as `null` and `$plc` as `false`, within about 1.5 s; never the last number as if it were live |
| The broker goes away | the panel tries again after 1, 2, 5 and then every 10 s. What would have been sent meanwhile is not kept |
| A topic the login may not use | Mosquitto says nothing: the panel connects, a subscribe is granted but nothing arrives on it, and a QoS 0 message sent there is dropped. When a panel is connected and no data moves, compare its topics, letter by letter, with the login's rights in the broker's acl (seen 2026-12-23) |
| The panel restarts | it connects again by itself, about 10 s after the restart |
| A new settings file | in use within about 2 s; the old `status` topic gets `offline` first |
| A settings file with a mistake | the old settings go on working; the log and `file_error` say what is wrong |
| A message every 50 ms for 30 s | all 544 were written to the PLC |

## A dashboard for it

The other half is a web page on the same broker, and an AI can write it from `gateway.json`: the
`publish` payloads are what arrives, the `subscribe` payloads are all that may be sent, one name per
message (`{"setpoint":250}` leaves `start` alone), and the range behind an address is the limit of the
input field. Most of these rules are here because test pages written without them got it wrong:

- **Open the user's own settings file by its path**, `gateway.json` in this folder's root. A search may not
  show it: some versions of Claude Code list only the first 100 files, and this folder has more.
  `examples/gateway/gateway.json` is an example for a pump. Four of eight test pages made with such a
  version took its topics, or made some up, and never showed a value. If there is no file in the root,
  ask for it.
- **The settings file must feed the page**: `status`; `"$plc"` in the payload; and every value the page
  shows, those under `subscribe` too, on a topic with `everyMs` of 1000 or less. A topic with `onChange`
  alone is silent while nothing changes, so a page opened later has no values from it until the next
  change: give it `everyMs` as well. If something is missing, tell the user which line to add.
- **With `gateway.json`, show a number as it comes, and send it the same way.** For `"D7504/10"` the HMI
  divides before it sends and multiplies what it is sent. One test page divided again and showed 8.4 s
  for 83.7 s, with nothing else on it to make anybody doubt that. A SKTool project does neither: there
  the page divides and multiplies (below).
- **A browser uses another address than the HMI**: MQTT over WebSocket, never port 1883 or 8883. That is
  `wss://<broker>/<path>` on the internet, and `ws://<broker>:<port>` for a broker on your own network
  without TLS, which must have a WebSocket listener. Ask the user for the address if they have not said.
- **The library by this exact line, before the page's own script**:
  `<script src="https://unpkg.com/mqtt@5.18.1/dist/mqtt.min.js"></script>`. A version written from memory
  is old, or was never released, and then the page never connects; one test page had no such line at all.
  Look for it in the finished file. Where the PC has no internet, save that file beside the page and load
  it from there.
- **The page's own script inside one function**, `(() => { … })()`, with `addEventListener` instead of
  `onclick="…"`. At the top of a plain `<script>`, a name can hide one of the browser's from every script on
  the page: one test page called its address `const URL`, so MQTT.js failed with
  `URL.createObjectURL is not a function` and the page said "connecting" for ever.
- **Write the whole file in one piece, then read it once from the top.** Of eight test pages put together
  from several edits, two never worked. One had lost its last `</script>`: a browser then runs nothing and
  reports nothing, and the page said "connecting", the text in its HTML, for ever. The other had its login
  form hidden from the start, so nobody could log in.
- **The login form is on the screen when the page opens**, and the login is kept nowhere. Never copy
  `broker.password` into the page. A random client id for each tab, or two tabs throw each other out.
  Take the form off the screen when the broker has accepted the login, and bring it back when it refuses:
  on one test page it stayed over the live page, and nothing under it could be pressed.
- **Five states, in words, in a wide banner at the top**: online (data within 5 s and `$plc` true);
  the PLC does not answer (`$plc` false, values `null`); the HMI is gone (`offline` on the status
  topic, or no data for 5 s: the broker notices a pulled cable late, so silence counts); the broker is
  out of reach (in those words: "connecting" alone tells nobody that) or refused the login (say so, and
  stop trying); logged in and no data yet (below). Every state the code can return needs its own text: a
  state without one stops the page.
- **Unknown is not off and not 0.** In every state but online: `----` for the numbers, lamps that look
  different from "off", the mode "unknown", the command buttons locked, the message about the last
  command gone. When the HMI or the broker is gone no message arrives that would change the values, so
  the page must clear them itself, on a timer. Test for `null` first: `Number(null)` is 0. Read each
  value by its name in the message (`green`, not the address `Y0`), and show a name that is not in the
  message as unknown too: one test page asked for `Y0` and drew every lamp as off, under a banner that
  said online. A chart or a list of past cycles may stay, with a line that says it is old, and takes in
  only what arrives while online.
- **Ask before sending**, with the old and the new value: a phone in a pocket presses buttons. Ask in a
  `<dialog>` of the page's own, not with the browser's `confirm()`: while that box is open, the page's
  timers and messages stand still. When the person says yes, look at the state again: if the page is not
  online any more, send nothing and say so beside the button. Of 34 test pages that used `confirm()`, 19
  sent nothing when the answer took 7 s, because their data looked old by then, and 18 of those did not
  say so. The other 15 sent, even with the PLC gone meanwhile.
- **No push-and-hold button**, such as a jog, for either kind of HMI: if the link drops while it is held,
  the release never arrives and the machine goes on moving. If the user asks for one, tell them so:
  jogging belongs on the HMI or at the machine.
- **Commands at QoS 0, not retained, with `queueQoSZero: false`, and only while online.** At QoS 1
  MQTT.js keeps a press made while the link was dying and sends it when the same client connects again,
  however long that takes: in the tests 2 to 3 s after the network came back.
- **Subscribe once.** After a reconnect MQTT.js subscribes again by itself, and it answers a second
  `subscribe()` for the same topic with an empty list. One test page took that for "this login has no
  rights" and stayed there, with the machine running, until it was loaded again.
- **"Done" only when the value read back is the one sent.** Until then "waiting for the PLC", and
  after 5 s "the PLC did not confirm", beside the button that was pressed and as hard to miss as the
  banner: on several test pages it was one line of small text at the end of the page. Then the next
  command is allowed again: one page refused every command after the first that was not confirmed. A bit
  that the ladder takes back by itself, such as a start, may never read back as sent: ask the user which
  value shows that it worked (the pump's output, a running bit) and wait for that one.
- **Logged in, no `offline` on the status topic, and nothing has ever arrived** is a state of its own:
  the banner says "no data yet", and the page tells the user to check the topic, letter by letter, and
  the login's rights, because Mosquitto does not (the table above). Look at `offline` first: the broker
  keeps it (retained), so a page opened after it was sent gets it at once and must say that the HMI is
  gone, not that it waits for data.
- **Everything fits a phone 390 px wide** without scrolling sideways, and the screen can be read by
  the people at the machine: their language, what a value is and not its register name, and "HMI" for
  the panel (in Thai จอ HMI, not แผงควบคุม, which is the electrical cabinet).

**An HMI that runs a SKTool project** has its own MQTT, with no `$plc` and no status topic, and when its
PLC is gone it goes on sending as before, every value `false` or 0. So the project has to send three
things right:

- **The bit that says the PLC answers**, ON when it does (SKTool's manual: LB60107 for COM1, LB60108 for
  COM2, LB60186 for COM3, LB60165 for Ethernet). Take the one for the port the PLC is on, because a COM
  bit is also ON when nothing uses that port. While it is `false`, treat every value as unknown, for the
  chart too: two test pages drew the false 0 as a cycle of 0 seconds, and one of them took it for a
  counter reset and threw the real cycles away. Only LB60108 has been seen working here, so pull the
  PLC's cable once and watch the bit.
- **Every second**: Send mode Automatic, Period 1 second. With a period of 5 s or more, or only on
  change, a healthy HMI is silent for longer than the rule above allows and the page says it is gone.
- **Every value a command can change**, in the same message, such as `d7500` and `m100`: without it the page
  cannot tell whether the PLC took the command.

There is no `gateway.json` to read either, so the user has to give: the topic the values come on and one
real message copied from it, what each name in it is and its unit, and the topic for commands with every
command, all its values and its range. Told only `{"m100":false}`, three of nine test pages could switch to
Manual and never back to AUTO; told `true` as well, none had that fault. Ask for what is missing.

**SKTool sends and takes the PLC's own numbers, so a command is in the unit of the value that comes back
under its name.** `d7500` comes as 170 for 17 s: show 17, and send 50 for 5 s. Told "`{"d7500":50}`, 1 to 60
seconds", six of 20 test pages sent 5 for 5 s, which sets the machine to half a second. If the user has
not said what the example number means ("50 is 5 seconds"), work it out from the unit of the value.

A short drop that the network repairs by itself can still deliver a press some seconds late, on any
page: what must never start late is the PLC program's job.

Use the page yourself first: log in, compare every lamp and number with the machine, send one command.
Then cause the faults, because a page that looks right with live data says nothing about them: the PLC's
cable out, and in again (no 0 in the chart); the HMI off, and half a minute later the page loaded again
while it is still off; a topic with one letter wrong; the router's internet cable out, a command pressed at
once, and the cable in again only after the page says the broker is out of reach (nothing may reach the
PLC, and the page must show the machine again by itself); a question answered only after 10 s, once as it
is and once with the PLC's cable pulled meanwhile (then nothing may be sent); a wrong password; a second
tab; a number outside the range; a phone. With a broker on your own network, pull the cable of the PC it
runs on instead of the router's, with the page open on another device.
Switching off the PC's own WiFi often tests nothing: many pages lock their buttons as soon as the browser
is offline, which is right, and then there is nothing to press. Tell the user which of these you did and
which are left for them.

Keep the browser's console open meanwhile (F12). A line that starts with `Uncaught` is an error that
stopped the page. Two test pages hung on "connecting" with nothing else to see: the one above, and one
whose banner had no text for a state. Ask the user for that line and the `at …` lines under it. With them,
the smallest model repaired these pages in 9 of 9 new chats by changing one to three lines; told only that
the page hangs, in 5 of 9, and the other four rewrote 23 to 48 lines and it still hung. If the page hangs and
there is no such line, look for the last `</script>` at the end of the file. A red line about a WebSocket
that cannot connect is normal while the broker is away.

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
gateway address and a name server. The bench panel's LAN has neither; on 2026-12-23 it reached a
broker on the internet over Samkoon's USB WiFi dongle (sold with the `-G` models) while the PLC
stayed on the LAN: the unit's own network program sends internet traffic over whichever network
has a gateway. Reach a broker on the internet over TLS (next section).

## TLS

TLS encrypts the connection and proves that the broker is the one named in `host`: the password
and the values no longer cross the network readable, and a machine posing as the broker is
refused. Use it for every broker that is not on your own network.

**Status: tested on an SK-102QS-G, 2026-12-23** (see What was tested, below); not yet run for 24 hours.

1. Build the program with TLS: `#define HK_TLS` before `#include "hk.h"`, as
   `examples/gateway/gateway.c` does. The program gets about 310 KB bigger. A program built without
   it refuses a settings file with `"tls": true` and says why.
2. In the settings file:

   ```json
   "broker": { "host": "mqtt.example.com", "tls": true, "username": "panel1", "password": "..." }
   ```

   The port becomes 8883 unless `port` says otherwise.
3. Which certificates are trusted:
   - **No `ca`**: Let's Encrypt's two roots (ISRG Root X1 and X2), built into the program. Right
     for a broker whose certificate comes from Let's Encrypt, as on most cloud servers with certbot.
     Let's Encrypt now issues from its newer Root YE, and such a certificate passes only because
     the server also sends Root YE cross-signed by X2 (and X2 by X1). Seen on the class broker
     `mqtt.factonation.com` 2026-12-22, and the panel connected to it this way
     on 2026-12-23; if a broker leaves those out, use `ca`.
   - **`"ca": "my-ca.pem"`**: only the CA in that file (PEM or DER) on the panel. A name without a
     folder lies beside the settings file; `Set-HmiGateway.ps1 gateway.json -CaFile my-ca.pem` puts
     it there before the file is checked. For your own CA, or a certificate from another CA.

What is checked on every connection:

- the broker's certificate leads to a trusted CA;
- it is for `host`. A name must be in the certificate; an IP address must be in it as an IP
  address, which certificates from public CAs never have, so use the name;
- its dates, against the panel's clock. **The clock must be right**: a panel that thinks it is 2000
  refuses every certificate, and the reason says so;
- TLS 1.2 or 1.3 only, with ECDHE and AES-GCM or ChaCha20-Poly1305.

Not checked: whether a certificate was revoked (CRL, OCSP). The panel logs in with username and
password, not with a certificate of its own.

When the connection is refused, the reason is in the log and in `gateway_state()`:

| Reason | Means |
|---|---|
| `TLS: the broker's certificate is not from a trusted CA (see "ca")` | a wrong or missing `ca`, or a self-signed certificate |
| `TLS: the broker's certificate is not for <host>` | `host` is not the name in the certificate; or `host` is an IP address the certificate does not hold |
| `TLS: the broker's certificate has expired`, `… is not valid yet` | the certificate's dates, or the panel's clock |
| `TLS: the panel's clock says 2000: set the date, certificates have dates` | the clock is before 2025 |
| `TLS: the broker hung up in the handshake (a port without TLS?)` | the port is plain MQTT, or the broker takes neither TLS 1.2 nor 1.3. A connection that drops after the handshake gives the socket's reason instead, such as `Connection reset by peer` |
| `TLS: the broker did not finish the handshake` | no answer within 15 s |
| `wrong username or password` | as without TLS: the TLS part worked |

A connection that works logs its TLS version, cipher suite and how long the handshake took
(`mqtt: TLSv1.3, TLS1-3-AES-128-GCM-SHA256, handshake … ms`). The handshake is the costly part
and happens once per connection; it runs on the gateway's thread, never the screen's. The library
is Mbed TLS 3.6 (`kit/third_party/mbedtls`, its README says how it was built).

## What was tested (SK-102QS-G, FAs PLC, 2026-12-17)

A broker on the PC (Aedes), everything in the tables above, and: login right and wrong, QoS 0 and
1, retained commands before a restart, the broker stopped for 8 s, the broker's network silent for
30 s, the PLC silent for 12 s, a restart of the panel, a 100 KB message, 34 settings files of which
30 had one mistake each, and the kit's own screen tests with the gateway connected
(`showcase-set-reset`, `hold-release`, `panel-wake`, `pump`, `datalog`: all passed). The showcase
with the gateway takes 8 MB of memory; the CPU was 96 % idle at 20 commands and 10 messages a second.

TLS, 2026-12-23: every reason in the table above except the clock, a command over TLS reaching the
PLC, a broker restart survived, and then Mosquitto on the internet (`mqtt.factonation.com`) with
the built-in roots, the panel on WiFi: handshake 60 to 80 ms on the LAN and about 220 ms to
Singapore; the program's memory 7.9 MB without TLS and 8.3 MB with it.

Dashboards, 2026-12-23: 58 pages, each written in this folder by one of three Claude models from a
prompt of three to six lines, 27 from `gateway.json` and 31 for a SKTool project from an example of its
message, and each run against a simulated HMI. Two never connected. The other 56 showed the machine as
unknown with the PLC, the HMI or the broker gone, and the 55 of them whose buttons could be pressed asked
before sending, sent nothing late and refused a number outside the range. (The network cut in these tests
ends the connection for good; the short drop described above was not tried.) Twelve had another fault: three, opened while the HMI was off, said
only that they waited for data; one hung when no data had ever arrived; one refused every command after
an unconfirmed one; two drew the false 0 in the chart; one never lit a lamp; one kept its login window
over the page, so its buttons could not be tried; and three could not go back to AUTO. All of it is
described above.

**All fourteen faulty pages came from the smallest of the three models**, which wrote 39 of the 58; the 19
from the two larger ones had none. So write the page with a larger model if the account has one, and use
the page yourself before trusting it.

The same again on 2026-12-24, 18 more pages from the same prompts: the 8 by the two larger models had
nothing wrong, and 7 of the 10 by the smallest. Of its other three, two never showed a value and one stayed
away after a lost connection. The rules about the user's own settings file, about subscribing once and
about writing the file in one piece were added after that, and the one about the unit of a SKTool command
was made clearer. With them 50 new pages, 40 of them by the smallest model, passed all of that.

Then the question "send this?" was answered after 7 s instead of at once, and all 34 pages that asked
with `confirm()` failed: 19 sent nothing, 18 of them without a word, and 15 sent, also when the PLC had gone
meanwhile. The other 16 asked in a window of their own and were right. The rule about `<dialog>` comes
from that; the ones about push-and-hold and about the values a command can change come from a review. 20 more
pages were written with all of them, and all 20 ask in a `<dialog>`. The 12 that were checked, all by the
smallest model, had nothing wrong.

All of these pages show the same machine, a traffic light: another machine may bring another fault.

Nine earlier pages, from the first wording, are not counted: four sent without asking, one kept old
numbers, one was too wide for a phone and one gave no hint when no data came. Five more pages, for a pump
and from a settings file with gaps, all named the missing lines and waited for the pump's output instead
of the start bit. Three pages also ran against a broker on the internet. Not tried: a real panel behind
such a page, a real phone, or an AI other than Claude.

Not tested: 24 hours, with or without TLS.
