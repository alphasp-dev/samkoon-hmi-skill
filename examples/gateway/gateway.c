/*
 * gateway.c - a page that shows what the MQTT gateway is doing: both links, every value in
 * gateway.json with its PLC address, the last command.
 *
 * The gateway itself is in the kit and runs in every kit program (docs/mqtt.md); this page only
 * looks at it. It lists whatever the settings file holds, so it needs no change when the file
 * does. The program writes nothing by itself: the PLC gets what "subscribe" lets through.
 *
 * HK_TLS builds it with TLS, so "tls": true in gateway.json works (docs/mqtt.md, "TLS").
 *
 *   build:  .\build.ps1 examples\gateway\gateway.c
 *   run:    ./gateway --tcp 192.168.3.200:2000        with gateway.json beside it
 */
#define HK_TLS
#define HK_SARABUN
#include "../../kit/hk.h"

#define ROWS 7                     /* a column's values; more are counted below them */
#define RH 36
#define LIST_Y 268
#define COL_W 460
static const int COL_X[2] = { 540, 24 };                   /* [1] left: to MQTT; [0] right: from MQTT */

static char sh_plc[128], sh_mq[400], sh_last[256], sh_row[2][ROWS][128], sh_more[2][64], sh_count[2][64];
static int sh_version;

static void draw(void)
{
    bg_reset();
    ft_text(24, 50, "เกตเวย์ PLC กับ MQTT", 34, FT_BOLD, C_TEXT);
    fill(0, 72, W, 1, C_S200);
    card(24, 88, COL_W, 116, 12);
    card(540, 88, COL_W, 116, 12);
    ft_text(24, 246, "ส่งไป MQTT", 24, FT_BOLD, C_TEXT);
    ft_text(540, 246, "รับจาก MQTT", 24, FT_BOLD, C_TEXT);
    fill(24, 258, COL_W, 1, C_S200);
    fill(540, 258, COL_W, 1, C_S200);
    fill(0, 548, W, 1, C_S200);
    bg_capture();
    memset(sh_plc, 1, sizeof sh_plc - 1); memset(sh_mq, 1, sizeof sh_mq - 1); memset(sh_last, 1, sizeof sh_last - 1);
    memset(sh_row, 0, sizeof sh_row); memset(sh_more, 0, sizeof sh_more); memset(sh_count, 0, sizeof sh_count);
    present_all();
}

/* Has this line changed since it was drawn? Remembers it if so. */
static int changed(char *shown, size_t n, const char *now)
{
    if (!strncmp(shown, now, n - 1)) return 0;
    snprintf(shown, n, "%s", now);
    return 1;
}

/* Text cut to a width, with ... at the end. */
static void fit_text(int x, int y, const char *s, int px, int wt, uint32_t c, int w)
{
    char t[200];
    size_t n = (size_t)snprintf(t, sizeof t - 4, "%s", s);
    if (n > sizeof t - 5) n = sizeof t - 5;
    while (n && ft_width(t, px, wt) > w) {
        do n--; while (n && (t[n] & 0xC0) == 0x80);        /* whole characters */
        strcpy(t + n, "...");
    }
    ft_text(x, y, t, px, wt, c);
}

static void link_card(int x, const char *what, const char *where, const char *state, const char *why, int teal)
{
    restore_bg(x + 4, 92, COL_W - 8, 108);
    ft_text(x + 16, 120, what, 22, FT_REGULAR, C_S500);
    fit_text(x + 32 + ft_width(what, 22, FT_REGULAR), 120, where, 22, FT_REGULAR, C_S400, COL_W - 48 - ft_width(what, 22, FT_REGULAR));
    ft_text(x + 16, 158, state, 30, FT_BOLD, teal ? C_T300 : C_TEXT);
    fit_text(x + 16, 188, why, 20, FT_REGULAR, C_S400, COL_W - 32);
    present(x + 4, 92, COL_W - 8, 108);
}

static void row(int out, int i, const HkGwField *f)
{
    int x = COL_X[out], y = LIST_Y + i * RH;
    int on = f && !strcmp(f->value, "true");
    char key[128] = "";
    if (f) snprintf(key, sizeof key, "%s|%s|%s", f->name, f->addr, f->value);
    if (!changed(sh_row[out][i], sizeof sh_row[out][i], key)) return;
    restore_bg(x, y, COL_W, RH);
    if (f) {
        const char *v = on ? "ON" : !strcmp(f->value, "false") ? "OFF" : !strcmp(f->value, "null") ? "----" : f->value;
        fit_text(x, y + 26, f->name, 22, FT_REGULAR, C_TEXT, 220);
        fit_text(x + 232, y + 26, f->addr, 22, FT_REGULAR, C_S500, 100);
        ft_text_r(x + COL_W, y + 26, v, 24, FT_BOLD, on ? C_T300 : C_TEXT);
    }
    present(x, y, COL_W, RH);
}

static int tick(void)
{
    HkGateway g;
    HkGwField f;
    char s[400], addr[80];
    const char *state;
    int lvl, n[2] = { 0, 0 };
    gateway_state(&g);
    if (g.version != sh_version) { sh_version = g.version; draw(); }

    plc_link(addr, sizeof addr, 1, &state, &lvl);
    int idle = lvl == 1 && g.link < 0;                    /* no settings, so nothing has been asked of the PLC */
    snprintf(s, sizeof s, "%s|%d%d", addr, lvl, idle);
    if (changed(sh_plc, sizeof sh_plc, s))
        link_card(24, "PLC", addr, lvl == 2 ? "ต่ออยู่" : idle ? "ยังไม่มีค่าที่ต้องอ่าน" : lvl == 1 ? "กำลังต่อ" : lvl == 0 ? "PLC ไม่ตอบ" : "ไม่ได้ใช้ PLC", "", lvl == 2);
    snprintf(s, sizeof s, "%s|%d|%s", g.broker, g.link, g.error);
    if (changed(sh_mq, sizeof sh_mq, s))
        link_card(540, "MQTT", g.broker, g.link == 2 ? "ต่ออยู่" : g.link == 1 ? "กำลังต่อ" : g.link == 0 ? "ต่อ Broker ไม่ได้" :
                  g.link == -1 ? "ไฟล์ gateway.json มีที่ผิด" : "ยังไม่มีไฟล์ gateway.json", g.error, g.link == 2);

    for (int i = 0; gateway_field(i, &f); i++) {
        if (n[f.out] < ROWS) row(f.out, n[f.out], &f);
        n[f.out]++;
    }
    for (int out = 0; out < 2; out++) {
        for (int i = n[out]; i < ROWS; i++) row(out, i, NULL);
        s[0] = 0;
        if (n[out] > ROWS) snprintf(s, sizeof s, "และอีก %d ค่า", n[out] - ROWS);
        if (changed(sh_more[out], sizeof sh_more[out], s)) {
            restore_bg(COL_X[out], LIST_Y + ROWS * RH, COL_W, 26);
            ft_text(COL_X[out], LIST_Y + ROWS * RH + 20, s, 20, FT_REGULAR, C_S400);
            present(COL_X[out], LIST_Y + ROWS * RH, COL_W, 26);
        }
        if (out) snprintf(s, sizeof s, "ส่งแล้ว %lu ครั้ง", g.sent);
        else if (g.refused) snprintf(s, sizeof s, "รับแล้ว %lu ครั้ง ไม่ทำตาม %lu", g.received, g.refused);
        else snprintf(s, sizeof s, "รับแล้ว %lu ครั้ง", g.received);
        if (changed(sh_count[out], sizeof sh_count[out], s)) {
            restore_bg(COL_X[out] + 150, 222, COL_W - 150, 34);
            ft_text_r(COL_X[out] + COL_W, 246, s, 20, FT_REGULAR, C_S400);
            present(COL_X[out] + 150, 222, COL_W - 150, 34);
        }
    }

    /* the bottom line: a mistake in the settings file comes before the last command */
    const char *what = g.file_error[0] ? (g.link >= 0 ? "ไฟล์ใหม่มีที่ผิด ยังใช้ของเดิม" : "ที่ผิดในไฟล์") : "คำสั่งล่าสุด";
    if (g.file_error[0]) snprintf(s, sizeof s, "%s", g.file_error);
    else snprintf(s, sizeof s, "%s%s", !g.last_at ? "ยังไม่มี" : g.last_ok ? "" : "ไม่ทำตาม: ", g.last);
    if (changed(sh_last, sizeof sh_last, s)) {
        int x = 44 + ft_width(what, 22, FT_REGULAR);
        restore_bg(0, 552, W, 46);
        ft_text(24, 582, what, 22, FT_REGULAR, C_S500);
        fit_text(x, 582, s, 22, FT_BOLD, C_TEXT, W - 24 - x);
        present(0, 552, W, 46);
    }
    return 100;
}

static HkApp app = { .name = "gateway", .w = 1024, .h = 600, .draw = draw, .tick = tick };
int main(int argc, char **argv) { return hk_main(argc, argv, &app); }
