/*
 * hk.h - hmikit: everything a full-screen app on a Samkoon HMI needs, in headers.
 *
 *   hk_base.h     includes, the palette, the clock
 *   hk_gfx.h      /dev/fb0, the back buffer, anti-aliased shapes, panels, images, the page
 *   hk_text.h     bitmap text, 7-segment numerals; Sarabun with Thai if HK_SARABUN is defined
 *   hk_font.h     Sarabun (TrueType, Thai), included by hk_text.h for HK_SARABUN
 *   hk_touch.h    the touch panel and its calibration, VNC viewers' clicks; tap / drag injection for tests
 *   hk_panel.h    the screen off when idle, the buzzer
 *   hk_plc.h      Modbus RTU / TCP master, the local copy of PLC addresses, a simulated PLC
 *   hk_gateway.h  the panel as a gateway between the PLC and MQTT, set up in gateway.json;
 *                 hk_mqtt.h (the MQTT client) and hk_json.h belong to it
 *   hk_process.h  gauge, pipes with flow, pump, valve, tank
 *   hk_3d.h       a software 3D renderer (meshes, depth buffer, Gouraud shading)
 *   hk_app.h      hk_main(): the command line, the screen, the PLC, the touch loop
 *
 * Include these yourself, after this file, in an app that uses them:
 *   hk_recipe.h   recipes: kept on the panel, sent to the PLC together, edited in Excel
 *   hk_alarm.h    alarms on PLC bits and values, with a history on the flash
 *   hk_trend.h    curves over time from the data log
 *   hk_datalog.h  log PLC values, on the flash too if asked, and write them as CSV
 *   hk_usb.h      a USB stick: is one in, write a file to it, read one from it
 *   hk_keypad.h   a keypad over the screen for typing a number (needs HK_SARABUN)
 *   hk_store.h    small files on the flash that survive a power cut
 *
 * Build with build.ps1 (static, SKTool's ARM compiler). See docs/graphics.md for the API.
 */
#ifndef HK_H
#define HK_H
#include "hk_base.h"
#include "hk_gfx.h"
#include "hk_text.h"
#include "hk_touch.h"
#include "hk_panel.h"
#include "hk_plc.h"
#include "hk_process.h"
#include "hk_3d.h"
#include "hk_app.h"
#endif
