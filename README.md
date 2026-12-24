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

- HMI Samkoon เครื่องเดโม ต่อ LAN วงเดียวกับ PC และรู้ IP ของเครื่อง (จากโรงงานคือ `192.168.1.100`)
- PC Windows ที่ติดตั้ง **SKTool 7.1** แล้ว เพราะใช้ตัวแปลภาษา C ที่มากับ SKTool
- [Claude Code](https://claude.com/claude-code) กับบัญชี Claude แบบเสียเงิน (มีแค่ Claude chat ก็ใช้ได้ ดู[หัวข้อข้างล่าง](#มีแค่-claude-chat-ก็ใช้ได้))
- PLC Samkoon ต่อ LAN หรือ COM (ไม่มีก็เริ่มได้ ด้วยตัวเลือก `--local`)

## IP ของเครื่อง

ตัวอย่างทุกที่ในชุดนี้ใช้ IP จากโรงงาน **IP เปลี่ยนได้** ถ้าเครื่องของคุณใช้เลขอื่น ให้บอก Claude หรือใส่เลขของคุณแทนในคำสั่ง ใน launcher และในไฟล์ทดสอบ

| อุปกรณ์ | IP จากโรงงาน | เปลี่ยนที่ไหน |
|---|---|---|
| HMI | `192.168.1.100` | ที่ตัวจอ หรือใน SKTool |
| PLC Samkoon รุ่น FAT, FAs, HAs | `192.168.1.200` port 2000 | SamSoar2022: Config → Project Setting → Communication → Net |

ตั้ง IP ของ PC ให้อยู่วงเดียวกันแต่ไม่ซ้ำกับใคร เช่น `192.168.1.10` mask `255.255.255.0` แล้วลอง `ping 192.168.1.100`

เปลี่ยน IP ของ HMI ได้สองทาง ถ้ามีจอหลายเครื่องใน LAN เดียวกันต้องเปลี่ยนให้ไม่ซ้ำกัน

- **ที่ตัวจอ** เปิดสวิตช์ DIP 1 กับ 3 แล้วปิดเปิดไฟ จอจะขึ้นหน้าตั้งค่า ใส่ IP ใหม่ แล้วปิดสวิตช์ทั้งสองและปิดเปิดไฟอีกครั้ง
- **ใน SKTool** ดับเบิลคลิก Link ใต้ Ethernet ติ๊ก HMI IP ใส่ IP ใหม่ Download แล้วปิดเปิดไฟ ([บทเรียนพร้อมวิดีโอ](https://factonation.com/docs/hmi/connectivity/hmi-ipaddress-config))

ถ้าเครื่องบูตเข้าโปรแกรมของเราแล้ว ให้ถอยกลับไปใช้ SKTool ก่อน (ดูหัวข้อถอยกลับข้างล่าง) แล้วค่อยเปลี่ยน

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
   /samkoon-hmi HMI เดโมอยู่ที่ 192.168.1.100 แก้ไขเครื่องนี้ได้ ช่วยตรวจว่าเป็นรุ่นที่รองรับไหม
   ```

   ถ้าเปลี่ยน IP ของจอไว้ ให้ใส่เลขของคุณแทน 192.168.1.100

ต้องเปิด Claude Code **ในโฟลเดอร์นี้** เพราะ skill อยู่ที่ `.claude/skills/samkoon-hmi/` และใช้เครื่องมืออื่นในโฟลเดอร์ด้วย ถ้าอยากทำเองทีละคำสั่ง ดู [docs/quick-start.md](docs/quick-start.md)

## มีแค่ Claude chat ก็ใช้ได้

ไม่มี Claude Code ให้ใช้ skill ฉบับแชตที่ claude.ai หรือแอป Claude ความรู้เรื่องจอเหมือนกัน แต่ **แชตเข้าถึงจอ PLC และโฟลเดอร์ในเครื่องคุณไม่ได้** Claude จึงเขียนไฟล์ให้ดาวน์โหลดและบอกคำสั่ง ส่วนคุณเป็นคนรันแล้วส่งผลกลับ

| งาน | Claude Code | Claude chat |
|---|---|---|
| เขียนโปรแกรมจอ และหน้าเว็บ | ทำให้ | ทำให้ เป็นไฟล์ดาวน์โหลด |
| build ส่งขึ้นจอ ถ่ายภาพ อ่าน PLC | ทำให้ | คุณวางคำสั่งใน PowerShell เอง |
| ดูผลแล้วแก้ต่อ | เห็นผลเอง | คุณส่งข้อความและภาพ `screen.png` กลับไป |

**ติดตั้ง (ครั้งเดียว)**

1. ดาวน์โหลด [samkoon-hmi-chat.zip](https://github.com/alphasp-dev/samkoon-hmi-skill/releases/latest/download/samkoon-hmi-chat.zip) **ไม่ต้องแตกไฟล์**
2. ใน claude.ai เปิด Settings → Capabilities แล้วเปิด **Code execution and file creation**
3. ไปที่ Customize → Skills ([claude.ai/customize/skills](https://claude.ai/customize/skills)) กด + → Create skill → **Upload a skill** เลือก zip แล้วเปิดสวิตช์ของ skill ถ้าบัญชีของคุณไม่มีเมนู Customize ให้ไปที่ [Plugins](https://claude.ai/plugins) → Add → Upload plugin
4. จะเขียนโปรแกรมลงจอ ต้องมี **ชุดเรียนเต็ม** กับ SKTool 7.1 บน PC ด้วย ทำขั้นที่ 1 และ 2 ของหัวข้อเริ่มต้น ถ้าทำแค่หน้าเว็บ ไม่ต้องมี

ชื่อเมนูอ้างอิงจากหน้าช่วยเหลือของ Claude เมื่อ 24 ธ.ค. 2569 และอาจเปลี่ยนได้

**ประโยคแรก: ทำจอ**

```text
ใช้ skill samkoon-hmi-chat HMI เดโมอยู่ที่ 192.168.1.100 PLC อยู่ที่ 192.168.1.200 พอร์ต 2000 ฉันแตกไฟล์ชุดเรียนเต็มไว้บน PC แล้ว
พาฉันตรวจรุ่นและสำรองข้อมูลทีละขั้น บอกคำสั่งให้วาง แล้วรอผลจากฉันก่อนไปขั้นถัดไป
```

**ประโยคแรก: ทำหน้าเว็บ** ไม่ต้องมีจอ เติมบรรทัด `ใช้ skill samkoon-hmi-chat` ไว้บนประโยคใน [prompts/fleet.md](prompts/fleet.md) ดาวน์โหลดไฟล์ที่ได้ แล้วเปิดด้วยการดับเบิลคลิก ภาพตัวอย่างในแชตอาจต่อ broker ไม่ได้

ส่งข้อความกลับไปทั้งก้อน อย่าสรุปเอง และอย่าส่งรหัสผ่านของ broker หรือไฟล์สำรองของจอเข้าไปในแชต

## ประโยคสั่ง AI ที่คัดลอกไปใช้ได้

[**prompts/**](prompts/README.md) รวมประโยคสั่งงานจากคอร์ส เรียงจากง่ายไปยาก ตั้งแต่ตรวจรุ่น จอแรก สูตร การเตือน จนถึง dashboard บนเว็บ

ยังไม่มีจอก็ลองได้: [หน้า SCADA ของเครื่องจักร 6 เครื่อง](prompts/fleet.md) มีโหมดสาธิตที่จำลองทุกเครื่องในเบราว์เซอร์

## ทำ dashboard บนเว็บ

ให้จอส่งค่าขึ้น broker ด้วย `gateway.json` ก่อน ([docs/mqtt.md](docs/mqtt.md)) แล้วเปิด Claude ในโฟลเดอร์นี้ พิมพ์ข้อความข้างล่าง โดยแก้ที่อยู่ broker (แบบ wss) และรายการที่ให้แสดงให้เป็นของคุณก่อน ถ้า PLC เก็บค่าเป็น 0.1 วินาที ให้ใส่ `/10` ใน `gateway.json` ทั้งตอนส่งและตอนรับ เช่น `"D7500/10"` กับ `"D7500/10 1..60"` แล้วจอจะแปลงหน่วยให้เอง

```
สร้าง dashboard จาก gateway.json ในโฟลเดอร์นี้ (ไม่ใช่ตัวอย่างใน examples) เป็นไฟล์ dashboard.html ไฟล์เดียว ต่อ wss://mqtt.example.com/mqtt
แสดงไฟ 3 ดวง จำนวนรอบ และกราฟเวลารอบ มีช่องตั้งเวลาไฟเขียวเป็นวินาที กับปุ่ม AUTO / Manual
```

จอที่ยังใช้โปรเจกต์ SKTool ก็ทำได้ ใน SKTool ให้ตั้ง topic ที่ส่งค่าแบบนี้

- **Send mode: Automatic และ Period: 1 second** ถ้าส่งเฉพาะตอนค่าเปลี่ยน หรือตั้ง Period ตั้งแต่ 5 วินาทีขึ้นไป หน้าเว็บจะขึ้นว่าจอหลุดทั้งที่ยังทำงานอยู่
- **ส่งบิตที่บอกว่า PLC ยังตอบมาด้วย** เลือกตามพอร์ตที่ต่อ PLC จริง: LB60107 คือ COM1, LB60108 คือ COM2, LB60186 คือ COM3 และ LB60165 คือ Ethernet (บิตของพอร์ต COM ที่ไม่ได้ใช้ก็เป็น ON)
- **ส่งทุกค่าที่จะสั่งจากหน้าเว็บมาด้วย** เช่น `d7500` และ `m100` ไม่อย่างนั้นหน้าเว็บไม่รู้ว่า PLC รับคำสั่งแล้วหรือยัง

จอแบบนี้ไม่มี `gateway.json` ให้ Claude อ่าน จึงต้องเขียนเองในคำสั่งให้ครบ

- จอนี้ใช้โปรเจกต์ SKTool
- ทำตามหัวข้อ A dashboard for it ใน `docs/mqtt.md`
- ที่อยู่ broker แบบ wss (broker ในวง LAN ของคุณเองที่ไม่ใช้ TLS เป็น `ws://` พร้อมพอร์ต)
- topic ที่จอส่งค่ามา พร้อมข้อความจริงหนึ่งข้อความที่คัดลอกจาก broker
- แต่ละค่าคืออะไร หน่วยอะไร
- topic ที่จอรับคำสั่ง และสั่งอะไรได้บ้าง ครบทุกค่าพร้อมช่วงที่ใส่ได้ และบอกด้วยว่าตัวเลขตัวอย่างหมายถึงเท่าไร เช่น `{"d7500":50}` หมายถึง 5 วินาที (ถ้าไม่บอก AI อาจส่ง 5 ซึ่ง PLC อ่านเป็นครึ่งวินาที)

**หน้าเว็บที่แสดงค่าถูกต้องตอนปกติ ยังเชื่อไม่ได้** และเราทดสอบหน้าเว็บแบบนี้กับจอจำลองบน PC เท่านั้น ยังไม่เคยลองกับจอจริง ก่อนใช้ ให้ล็อกอิน เทียบไฟและตัวเลขกับเครื่องจริงทีละตัว และลองสั่งหนึ่งครั้ง แล้วลองสี่อย่างนี้

- ถอดสายสื่อสารของ PLC (ไม่ใช่สายไฟ) แล้วเสียบกลับ
- ปิดไฟเลี้ยงจอ HMI รอ 30 วินาที แล้วโหลดหน้าเว็บใหม่ ต้องขึ้นว่าจอหลุด (จอ SKTool ขึ้นว่ายังไม่มีข้อมูล)
- พิมพ์ค่าใหม่รอไว้ ถอดสาย internet ที่ router แล้วกดส่งทันที รอจนหน้าเว็บขึ้นว่าต่อ broker ไม่ได้ (ไม่เกิน 1 นาทีครึ่ง) แล้วเสียบกลับ คำสั่งนั้นต้องไม่ไปถึง broker
  - ดูด้วย MQTTX บนเครื่องที่ใช้เน็ตอื่น เช่น hotspot มือถือ โดย subscribe topic ที่จอรับคำสั่งไว้ก่อนถอดสาย ดูแค่ที่จอไม่พอ เพราะจอที่ใช้ router ตัวเดียวกันก็หลุดด้วย
  - การปิด WiFi ของ PC มักใช้ทดสอบไม่ได้ เพราะ browser รู้ทันที หน้าเว็บที่ดีจึงล็อกปุ่มก่อนที่จะกดทัน
  - ถ้า broker อยู่ในวง LAN ของคุณเอง ให้ถอดสายของเครื่องที่รัน broker แทน และเปิดหน้าเว็บบนเครื่องอื่น
- กดส่ง แล้วรอ 10 วินาทีก่อนตอบยืนยัน คำสั่งต้องไป หรือหน้าเว็บต้องบอกว่าไม่ได้ส่ง

ตัวเลขและไฟต้องไม่ค้างค่าเก่า กราฟเก็บรอบที่ผ่านมาไว้ได้ แต่ต้องไม่มีรอบที่เป็น 0 โผล่มาหลังเสียบสายกลับ และทุกครั้งที่ต่อกลับ หน้าเว็บต้องกลับมาแสดงค่าเอง ถ้าหน้าค้าง กด F12 เปิด Console แล้วคัดลอกบรรทัดสีแดงที่ขึ้นต้นด้วย `Uncaught` พร้อมบรรทัด `at …` ที่อยู่ข้างใต้ ไปให้ Claude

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

บอก Claude ว่า "ถอยกลับเป็นจอ SKTool เดิม" หรือทำเองตามนี้

### ทำเองจาก PowerShell

เปิด PowerShell ในโฟลเดอร์ชุดเรียนนี้ (ปลดล็อกไฟล์ตามขั้นที่ 2 ของหัวข้อเริ่มต้นแล้ว) ใส่ IP ของ **HMI** ไม่ใช่ของ PLC

**1. ต่อเข้าจอ แล้วเก็บสำเนา launcher ไว้ในเครื่อง**

```powershell
Import-Module .\tools\SamkoonHmi.psm1
$h = Connect-Hmi 192.168.1.100
Invoke-Hmi $h 'mkdir -p /user_data/bak; cp /samkoon/samkoonhmi_launch.sh /user_data/bak/ && echo COPIED'
```

ต้องเห็น `COPIED` ก่อนจึงไปข้อ 2 ถ้าขึ้น `No such file` แปลว่าเครื่องไม่มี launcher ของเรา คือเป็นจอ SKTool อยู่แล้ว ไม่ต้องทำต่อ

**2. ลบ launcher แล้วรีบูต**

```powershell
Invoke-Hmi $h 'rm /samkoon/samkoonhmi_launch.sh'
$h = Restart-Hmi $h -Wait
```

| คำสั่ง | ทำอะไร |
|---|---|
| `mkdir -p /user_data/bak` | สร้างโฟลเดอร์สำรองบนจอ ถ้ามีอยู่แล้วก็ไม่เป็นไร |
| `cp … /user_data/bak/` | คัดลอก launcher ไปเก็บไว้ ทับสำเนาเก่าที่ชื่อเดียวกัน |
| `rm …` | ลบ launcher ตัวจริง โปรแกรมที่รันอยู่ยังไม่หยุดจนกว่าจะรีบูต |
| `Restart-Hmi` | รีบูต จอหา launcher ไม่เจอ จึงเปิดจอ SKTool เดิม |

โปรแกรมของเรากับโปรเจกต์ SKTool ยังอยู่ในเครื่องทั้งคู่ เพราะลบแค่ไฟล์ที่สั่งให้โปรแกรมของเราเปิดตอนบูต **แต่ประกันไม่กลับมา** จากนั้น Download จาก SKTool ได้ตามปกติ

**จะกลับมาใช้โปรแกรมของเราอีก**

```powershell
Import-Module .\tools\SamkoonHmi.psm1
$h = Connect-Hmi 192.168.1.100
Invoke-Hmi $h 'cp /user_data/bak/samkoonhmi_launch.sh /samkoon/ && echo RESTORED'
$h = Restart-Hmi $h -Wait
```

## ในโฟลเดอร์นี้มีอะไร

AI ไม่ได้อ่านทั้งโฟลเดอร์ ตอนเริ่มจะได้แค่ `AGENTS.md` กับชื่อและคำอธิบายสั้นๆ ของ skill พอคำสั่งตรงกับงานของ skill จึงโหลด `SKILL.md` แล้วเปิดคู่มือใน `docs/` เฉพาะหน้าที่ต้องใช้ ดังนั้นต้องเปิด AI ในโฟลเดอร์นี้ ไม่ใช่โฟลเดอร์ที่ครอบอยู่

| โฟลเดอร์ | คืออะไร |
|---|---|
| `AGENTS.md`, `CLAUDE.md` | บันทึกสั้นๆ ที่ AI ได้รับทันทีที่เปิดในโฟลเดอร์นี้ บอกว่างานไหนให้เปิดไฟล์ไหน |
| `.claude/skills/samkoon-hmi/` | skill ที่บอก Claude เรื่องลำดับงาน ข้อห้าม และกับดักที่เคยเจอ (`.agents/skills/` คือไฟล์เดียวกัน สำหรับเครื่องมือ AI อื่น) |
| `prompts/` | ประโยคสั่ง AI ที่คัดลอกไปใช้ได้ เรียงจากง่ายไปยาก |
| `gateway.json` | ไม่ได้มากับชุดนี้ เป็นการตั้งค่า MQTT ของคุณเอง วางไว้ที่ชั้นบนสุดของโฟลเดอร์ ข้าง `README.md` |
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
[docs/quick-start.md](docs/quick-start.md); prompts to copy, from simple to a six-machine web dashboard, are in
[prompts/](prompts/README.md) (Thai). With only Claude chat, upload
[samkoon-hmi-chat.zip](https://github.com/alphasp-dev/samkoon-hmi-skill/releases/latest/download/samkoon-hmi-chat.zip)
as a skill: Claude writes the files and you run the commands; how the panel works is in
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
