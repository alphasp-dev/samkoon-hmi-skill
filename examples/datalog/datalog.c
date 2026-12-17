/*
 * datalog.c - logs eight D registers once a second and writes the log to a USB stick as CSV.
 *
 *   D100 ... D106  read and logged
 *   D500           this program counts it up twice a second (plc_heartbeat), so that the log has
 *                  one value that always moves; the only address it writes
 *
 * The stick must be FAT32 (docs/usb.md).
 *
 *   build:  .\build.ps1 examples\datalog\datalog.c
 *   run:    ./datalog --tcp 192.168.3.200:2000
 */
#define HK_SARABUN
#include "../../kit/hk.h"
#include "../../kit/hk_usb.h"
#include "../../kit/hk_datalog.h"

#define NCOL 8
static const HkLogCol COLS[NCOL] = {
    { "D100", { 'D', 100 }, 0, 1 }, { "D101", { 'D', 101 }, 0, 1 }, { "D102", { 'D', 102 }, 0, 1 }, { "D103", { 'D', 103 }, 0, 1 },
    { "D104", { 'D', 104 }, 0, 1 }, { "D105", { 'D', 105 }, 0, 1 }, { "D106", { 'D', 106 }, 0, 1 }, { "D500", { 'D', 500 }, 0, 1 },
};
static const HkBlock WATCH[] = { { 'D', 100, 7 }, { 'D', 500, 1 } };

#define CW 232                     /* a value's box: four across, two down */
#define CH 112
#define CX(i) (24 + (i) % 4 * (CW + 16))
#define CY(i) (92 + (i) / 4 * (CH + 16))
#define BX 664                     /* the export button */
#define BY 440
#define BW 336
#define BH 104

static int sh_val[NCOL], sh_link, sh_btn, sh_usb, pressed;
static long long sh_rows;

static int setup(void)
{
    if (plc_watch(WATCH, 2) < 0 || usb_start() < 0) return -1;
    plc_heartbeat(500);
    return log_start(COLS, NCOL, 1000, 24);
}

static void draw(void)
{
    bg_reset();
    ft_text(24, 50, "บันทึกค่าจาก PLC", 34, FT_BOLD, C_TEXT);
    fill(0, 72, W, 1, C_S200);
    for (int i = 0; i < NCOL; i++) {
        card(CX(i), CY(i), CW, CH, 12);
        ft_text(CX(i) + 16, CY(i) + 30, COLS[i].label, 22, FT_REGULAR, C_S500);
    }
    ft_text(24, 396, "บันทึกแล้ว", 24, FT_REGULAR, C_S500);
    ft_text(24, 486, "USB", 24, FT_REGULAR, C_S500);
    bg_capture();
    for (int i = 0; i < NCOL; i++) sh_val[i] = INT32_MIN;
    sh_link = sh_btn = sh_usb = -9;
    sh_rows = -1;
    present_all();
}

/* What the USB line says, and how it looks: 0 plain, 1 teal */
static int usb_words(const HkUsb *u, char *a, char *b, size_t n)
{
    a[0] = b[0] = 0;
    switch (u->state) {
    case USB_READY:
        snprintf(a, n, "พร้อมบันทึก");
        snprintf(b, n, "ว่าง %lld.%lld GB", u->free_mb / 1024, u->free_mb % 1024 * 10 / 1024);
        return 0;
    case USB_BUSY:
        snprintf(a, n, "กำลังเขียน อย่าถอด USB");
        return 0;
    case USB_DONE:
        snprintf(a, n, "เขียนเสร็จแล้ว ถอด USB ได้");
        snprintf(b, n, "%s", u->file);
        return 1;
    case USB_FAILED:
        snprintf(a, n, "%s", u->error == ENODEV ? "USB ถูกถอดก่อนเขียนเสร็จ" : u->error == ENOSPC ? "USB เต็ม" :
                 u->error == EROFS ? "USB ล็อกห้ามเขียนอยู่" : "เขียนลง USB ไม่สำเร็จ");
        snprintf(b, n, "%s", u->error == ENODEV ? "เสียบกลับแล้วกดบันทึกใหม่" : u->error == ENOSPC ? "ลบไฟล์เก่าออกก่อนแล้วลองใหม่" :
                 u->error == EROFS ? "ปลดล็อกที่ตัว USB แล้วลองใหม่" : "ลองใช้ USB ตัวอื่น");
        return 0;
    default:
        snprintf(a, n, "ยังไม่ได้เสียบ");
        snprintf(b, n, "ใช้ USB แบบ FAT32");
        return 0;
    }
}

static int tick(void)
{
    for (int i = 0; i < NCOL; i++) {
        int v = 0, now = get_word(COLS[i].a.n, &v, 1) ? v : INT32_MIN + 1;
        if (now == sh_val[i]) continue;
        char s[16];
        snprintf(s, sizeof s, now == INT32_MIN + 1 ? "----" : "%d", v);
        restore_bg(CX(i) + 8, CY(i) + 40, CW - 16, CH - 48);
        seg_text(&SEG_SMALL, CX(i) + CW - 18, CY(i) + 50, s, 5, C_TEXT, 40);
        present(CX(i) + 8, CY(i) + 40, CW - 16, CH - 48);
        sh_val[i] = now;
    }

    char addr[80];
    const char *state;
    int lvl;
    plc_link(addr, sizeof addr, 1, &state, &lvl);
    if (lvl != sh_link) {
        restore_bg(560, 10, 464, 56);
        ft_text_r(1000, 46, state, 22, FT_BOLD, lvl == 2 ? C_T300 : C_TEXT);
        ft_text_r(1000 - ft_width(state, 22, FT_BOLD) - 18, 46, addr, 22, FT_REGULAR, C_S400);
        present(560, 10, 464, 56);
        sh_link = lvl;
    }

    time_t first;
    long long rows = log_rows(&first);
    if (rows != sh_rows) {
        char s[96];
        struct tm tm;
        gmtime_r(&first, &tm);
        restore_bg(150, 364, 500, 84);
        snprintf(s, sizeof s, "%lld แถว", rows);
        ft_text(150, 396, s, 30, FT_BOLD, C_TEXT);
        if (rows) {
            snprintf(s, sizeof s, "ตั้งแต่ %02d/%02d %02d:%02d:%02d ทุก 1 วินาที", tm.tm_mday, tm.tm_mon + 1, tm.tm_hour, tm.tm_min, tm.tm_sec);
            ft_text(150, 432, s, 22, FT_REGULAR, C_S400);
        }
        present(150, 364, 500, 84);
        sh_rows = rows;
    }

    HkUsb u;
    usb_state(&u);
    if (u.state != sh_usb) {
        char a[96], b[96];
        int teal = usb_words(&u, a, b, sizeof a);
        restore_bg(90, 452, 566, 120);
        ft_text(90, 486, a, 28, FT_BOLD, teal ? C_T300 : C_TEXT);
        ft_text(90, 526, b, 22, FT_REGULAR, C_S400);
        present(90, 452, 566, 120);
        sh_usb = u.state;
    }

    int can = u.state != USB_NONE && u.state != USB_BUSY, k = can | pressed << 1;
    if (k != sh_btn) {
        restore_bg(BX, BY, BW, BH);
        chamfer_fill(BX, BY, BW, BH, 12, pressed && can ? C_S200 : C_S100, pressed && can ? C_S200 : C_S50);
        chamfer_line(BX, BY, BW, BH, 12, can ? C_S400 : C_S200, 255);
        ft_text_c(BX + BW / 2, BY + BH / 2 + 12, "บันทึกลง USB", 34, FT_BOLD, can ? C_TEXT : C_S300);
        present(BX, BY, BW, BH);
        sh_btn = k;
    }
    return 100;
}

static int in_btn(int x, int y) { return x >= BX && x < BX + BW && y >= BY && y < BY + BH; }
static void on_down(int x, int y) { pressed = in_btn(x, y); }
static void on_up(int x, int y)
{
    if (pressed && in_btn(x, y) && usb_export("LOG", log_csv, NULL) == 0) printf("datalog: export asked for\n");
    pressed = 0;
}

static HkApp app = {
    .name = "datalog", .w = 1024, .h = 600, .setup = setup, .draw = draw, .tick = tick,
    .touch = { on_down, NULL, on_up },
};
int main(int argc, char **argv) { return hk_main(argc, argv, &app); }
