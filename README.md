# เขียนโปรแกรม HMI Samkoon เองด้วย AI

> [!WARNING]
> **ประกันของ HMI สิ้นสุดทันทีที่คุณใช้วิธีนี้กับเครื่อง**
> แม้จะลองแค่ครั้งเดียว และการถอยกลับไปใช้ SKTool ไม่ทำให้ประกันกลับมา
> ใช้กับเครื่องเดโมหรือเครื่องสำรองของคุณเองเท่านั้น ห้ามใช้กับเครื่องที่รอขายหรือเครื่องที่คุมเครื่องจักรอยู่
>
> **The warranty on the HMI ends the moment you use this technique on it.**
> This holds even if you try it only once, and going back to SKTool does not bring the warranty back.
> Use your own demo or spare unit only, never one that is for sale or runs a machine.

ชุดเรียนสำหรับคนที่ใช้จอ Samkoon และ SKTool เป็นอยู่แล้ว บอก Claude เป็นภาษาไทยว่าอยากได้จอแบบไหน Claude จะเขียนโปรแกรมภาษา C ส่งขึ้นเครื่อง ถ่ายภาพหน้าจอ และอ่าน PLC มาตรวจให้

ทดสอบแล้วกับรุ่นเดียวคือ **SK-102QS-G** รุ่นอื่นให้เริ่มจากขั้นตรวจรุ่นก่อนเสมอ

## สิ่งที่ต้องมี

- HMI Samkoon เครื่องเดโม ต่อ LAN วงเดียวกับ PC และรู้ IP ของเครื่อง
- PC Windows ที่ติดตั้ง **SKTool 7.1** แล้ว เพราะใช้ตัวแปลภาษา C ที่มากับ SKTool
- [Claude Code](https://claude.com/claude-code) กับบัญชี Claude แบบเสียเงิน
- PLC Samkoon ต่อ LAN หรือ COM (ไม่มีก็เริ่มได้ ด้วยตัวเลือก `--local`)

## เริ่มต้น

1. ดาวน์โหลด zip จาก [หน้า Releases](https://github.com/alphasp-dev/samkoon-hmi-skill/releases/latest) แล้วแตกไฟล์ จากนั้นเปิด PowerShell ในโฟลเดอร์ที่ได้
2. ไฟล์ที่ดาวน์โหลดมา Windows อาจไม่ให้รันสคริปต์ (ขึ้นว่า `running scripts is disabled` หรือ `is not digitally signed`) ปลดล็อกครั้งเดียวด้วย

   ```powershell
   Get-ChildItem -Recurse | Unblock-File
   Set-ExecutionPolicy -Scope CurrentUser RemoteSigned
   ```

   ถ้า PowerShell ถามยืนยัน ให้พิมพ์ Y แล้วกด Enter ถ้ากด Enter เฉยๆ คือไม่เปลี่ยน

3. เรียก `claude` แล้วพิมพ์

   ```
   /samkoon-hmi HMI เดโมอยู่ที่ 192.168.3.100 แก้ไขเครื่องนี้ได้ ช่วยตรวจว่าเป็นรุ่นที่รองรับไหม
   ```

ต้องเปิด Claude Code **ในโฟลเดอร์นี้** เพราะ skill อยู่ที่ `.claude/skills/samkoon-hmi/` และใช้เครื่องมืออื่นในโฟลเดอร์ด้วย ถ้าอยากทำเองทีละคำสั่ง ดู [docs/quick-start.md](docs/quick-start.md)

## ทำ dashboard บนเว็บ

ให้จอส่งค่าขึ้น broker ด้วย `gateway.json` ก่อน ([docs/mqtt.md](docs/mqtt.md)) แล้วเปิด Claude ในโฟลเดอร์นี้ พิมพ์ข้อความข้างล่าง โดยแก้ที่อยู่ broker (แบบ wss) และรายการที่ให้แสดงให้เป็นของคุณก่อน

```
สร้าง dashboard จาก gateway.json เป็นไฟล์ dashboard.html ไฟล์เดียว ต่อ wss://mqtt.example.com/mqtt
แสดงไฟ 3 ดวง จำนวนรอบ และกราฟเวลารอบ มีช่องตั้งเวลาไฟเขียวเป็นวินาที กับปุ่ม AUTO / Manual
```

จอที่ยังใช้โปรเจกต์ SKTool ก็ทำได้ ใน SKTool ให้ตั้ง topic ที่ส่งค่าแบบนี้

- **Send mode: Automatic และ Period: 1 second** ถ้าส่งเฉพาะตอนค่าเปลี่ยน หรือห่างกว่า 5 วินาที หน้าเว็บจะขึ้นว่าจอหลุดทั้งที่ยังทำงานอยู่
- **ส่งบิตที่บอกว่า PLC ยังตอบมาด้วย** เลือกตามพอร์ตที่ต่อ PLC จริง: LB60107 คือ COM1, LB60108 คือ COM2, LB60186 คือ COM3 และ LB60165 คือ Ethernet (บิตของพอร์ต COM ที่ไม่ได้ใช้ก็เป็น ON)

จอแบบนี้ไม่มี `gateway.json` ให้ Claude อ่าน จึงต้องเขียนเองในคำสั่งให้ครบ

- ทำตามหัวข้อ A dashboard for it ใน `docs/mqtt.md`
- ที่อยู่ broker แบบ wss
- topic ที่จอส่งค่ามา พร้อมข้อความจริงหนึ่งข้อความที่คัดลอกจาก broker
- แต่ละค่าคืออะไร หน่วยอะไร
- topic ที่จอรับคำสั่ง และสั่งอะไรได้บ้าง ครบทุกค่าพร้อมช่วงที่ใส่ได้

**หน้าเว็บที่แสดงค่าถูกต้องตอนปกติ ยังเชื่อไม่ได้** ก่อนใช้ ให้ล็อกอิน เทียบไฟและตัวเลขกับเครื่องจริงทีละตัว และลองสั่งหนึ่งครั้ง แล้วลองสามอย่างนี้

- ถอดสายสื่อสารของ PLC (ไม่ใช่สายไฟ) แล้วเสียบกลับ
- ปิดไฟเลี้ยงจอ HMI แล้วโหลดหน้าเว็บใหม่
- ตัดเน็ตของ PC กดสั่งทันที รอจนหน้าเว็บขึ้นว่าต่อ broker ไม่ได้ แล้วต่อเน็ตกลับ

ตัวเลขและไฟต้องไม่ค้างค่าเก่า กราฟเก็บรอบที่ผ่านมาไว้ได้ แต่ต้องไม่มีรอบที่เป็น 0 โผล่มาหลังเสียบสายกลับ และคำสั่งต้องไม่ไปถึง PLC ทีหลัง ถ้าหน้าค้าง กด F12 เปิด Console แล้วคัดลอกบรรทัดสีแดงที่ขึ้นต้นด้วย `Uncaught` พร้อมบรรทัด `at …` ที่อยู่ข้างใต้ ไปให้ Claude

## ก่อนลงมือ อ่านตรงนี้

- **สำรองข้อมูลก่อนเขียนครั้งแรก** Claude จะพาทำในขั้นที่ 2
- **telnet ของเครื่องไม่มีรหัสผ่าน** ใครอยู่ในวง LAN เดียวกันก็เข้าได้ ให้ HMI อยู่ในวงที่คุณคุมเอง ห้ามเปิดออกอินเทอร์เน็ต
- **ตัวอย่างเขียนค่าลง PLC เฉพาะ M100, M101, M102, D100, D102, D500 และ D510 ถึง D515** ตรวจก่อนว่าโปรแกรม PLC ของคุณไม่ได้ใช้ address เหล่านี้
- **ห้ามใช้ปุ่มบนจอแทนปุ่มหยุดฉุกเฉิน** ไม่ว่าจอนั้นเขียนด้วยอะไร

## ข้อจำกัดที่รู้แล้ว

ยังไม่พร้อมสำหรับเครื่องจักรของลูกค้า ใช้เพื่อเรียนรู้และทำเดโม

- **ปุ่มกดค้างยังติดอยู่ระหว่างที่สายหลุด** ถ้าสายหลุดตอนนิ้วยังกด บิตใน PLC เป็น 1 ไปจนกว่าสายจะกลับมา แล้วโปรแกรมจึงสั่งปิดให้ ให้ PLC มีเงื่อนไขตัดเองเสมอ
- **โปรแกรมค้าง หน้าจอจะนิ่งได้ถึงราว 17 วินาที** กว่า launcher จะปิดแล้วเปิดใหม่ให้
- **ไม่มีรหัสผ่านก่อนเข้าหน้าจอ** ใครแตะจอก็แก้สูตรและรับทราบการเตือนได้
- **การเตือนบนจอมีไว้บอก ไม่ได้มีไว้ป้องกัน** สิ่งที่ต้องหยุดเครื่องให้อยู่ใน PLC หรือรีเลย์นิรภัยเสมอ
- **MQTT แบบ TLS ทดสอบบนจอจริงแล้ว** รวมถึงต่อ broker บนอินเทอร์เน็ต แต่ยังไม่เคยรันต่อเนื่อง 24 ชั่วโมง ดู [docs/mqtt.md](docs/mqtt.md)
- **LAN ที่ไม่มีอินเทอร์เน็ต** ตัว HMI ตัดการเชื่อมต่อเองสั้นๆ ทุกประมาณ 30 นาที แล้วต่อกลับเอง

## ถอยกลับไปใช้ SKTool

**จะ Download โปรเจกต์จาก SKTool ต้องถอยกลับก่อนทุกครั้ง** ระหว่างที่เครื่องบูตเข้าโปรแกรมของเรา SKTool ดาวน์โหลดไม่เข้า ทั้งทาง USB และทาง LAN และเครื่องไม่เปลี่ยนอะไรเลย

บอก Claude ว่า "ถอยกลับเป็นจอ SKTool เดิม" หรือสั่งเองทาง telnet (เก็บ launcher ไว้ก่อน แล้วลบ แล้วรีบูต)

```sh
mkdir -p /user_data/bak; cp /samkoon/samkoonhmi_launch.sh /user_data/bak/; rm /samkoon/samkoonhmi_launch.sh; reboot
```

โปรเจกต์ SKTool เดิมกลับมาหลังรีบูต เพราะวิธีนี้ไม่ได้แก้ตัวโปรแกรมของ Samkoon **แต่ประกันไม่กลับมา** จากนั้น Download จาก SKTool ได้ตามปกติ

จะกลับมาใช้โปรแกรมของเราอีก

```sh
cp /user_data/bak/samkoonhmi_launch.sh /samkoon/; reboot
```

## ในโฟลเดอร์นี้มีอะไร

| โฟลเดอร์ | คืออะไร |
|---|---|
| `.claude/skills/samkoon-hmi/` | skill ที่บอก Claude เรื่องลำดับงาน ข้อห้าม และกับดักที่เคยเจอ |
| `examples/` | `minimal` หลอดเดียว เริ่มที่นี่, `pump` หน้าปั๊มเติมน้ำภาษาไทย, `light` ไฟสัญญาณ 3 สี ขั้นตอน จำนวนรอบ และปุ่ม AUTO / Manual, `panel` หน้าตั้งค่าการปิดจอเมื่อไม่แตะ และเสียงกดปุ่ม, `datalog` บันทึกค่าจาก PLC ลง USB, `batch` ถังผสมที่มีสูตร กราฟ และการเตือน, `gateway` เกตเวย์ PLC กับ MQTT, `showcase` สามหน้าจอรวมภาพ 3D |
| `kit/` | hmikit ชุดคำสั่งวาดจอ ข้อความไทย ทัชสกรีน Modbus, MQTT, Recipe, Alarm, Trend และบันทึกลง USB |
| `tools/` | เครื่องมือบน PC: ส่งไฟล์ ถ่ายภาพหน้าจอ อ่าน PLC (อ่านอย่างเดียว) และรันไฟล์ทดสอบ |
| `tests/` | ไฟล์ทดสอบตัวอย่าง |
| `launcher/` | สคริปต์ที่ทำให้โปรแกรมของคุณเปิดเองตอนบูต |
| `docs/`, `units/` | คู่มือภาษาอังกฤษ และผลทดสอบของรุ่นที่ตรวจแล้ว |

## In English

A kit for running your own full-screen C program on a Samkoon HMI in place of the stock runtime, and a
Claude Code skill that writes, deploys and tests such programs with you. Open this folder in Claude Code
and type `/samkoon-hmi`. Verified on the SK-102QS-G only. The steps by hand are in
[docs/quick-start.md](docs/quick-start.md); how the panel works is in
[docs/architecture.md](docs/architecture.md).

**The HMI's warranty ends the moment you use this on it.** Everything here is provided as is, for learning,
at your own risk and with no warranty of any kind.

## ที่มาของไฟล์และสิทธิ์

| ไฟล์ | คืออะไร | สัญญาอนุญาต |
|---|---|---|
| `kit/third_party/stb_truetype.h` | ตัววาดฟอนต์ของ Sean Barrett v1.28 | public domain หรือ MIT (ท้ายไฟล์) |
| `kit/third_party/mbedtls/` | Mbed TLS 3.6.8 สำหรับ MQTT แบบ TLS วิธีสร้างอยู่ใน `README.md` ของโฟลเดอร์ | Apache-2.0 หรือ GPL-2.0-or-later เลือกได้ (`LICENSE` ในโฟลเดอร์) |
| `kit/fonts/sarabun*` | ฟอนต์ Sarabun ของ Cadson Demak | SIL Open Font License 1.1 (`kit/fonts/OFL.txt`) |
| `examples/showcase/img/factonation-logo*` | โลโก้ Factonation | ของ Factonation ให้เปลี่ยนเป็นของคุณเองในจอที่คุณทำ |

ไม่มีไฟล์ซอฟต์แวร์ของ Samkoon อยู่ในชุดนี้ ต้องติดตั้ง SKTool เอง

จัดทำโดย Alpha Spare Parts Co., Ltd. ในชื่อ [Factonation](https://factonation.com) ติดต่อ admin@factonation.com

**Samkoon** is a trademark of Shenzhen Samkoon Technology Co., Ltd. This kit is Factonation's own work; it is
not Samkoon software and is not endorsed or supported by Samkoon.
