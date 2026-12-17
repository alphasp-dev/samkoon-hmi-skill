/* page_alarm.h - the alarm page of batch.c: what needs a person now, and everything that happened. */
#define AROWS 8
#define AY 164
#define AROW 44
static int past, skip;             /* past = the history; skip = how many lines it has been paged back */
static const Box NOW = { 24, 76, 190, 50 }, PAST = { 222, 76, 190, 50 };
static const Box OUT = { 420, 76, 210, 50 };     /* the history to the stick */
static const Box QUIET = { 420, 76, 344, 50 };   /* no beeps for 10 minutes */
static const Box ALL = { 780, 76, 220, 50 }, NEWER = { 650, 76, 170, 50 }, OLDER = { 830, 76, 170, 50 };

static void alarm_static(void)
{
    static const char *const H[2][4] = { { "เกิด", "การเตือน", "ค่า", "สถานะ" }, { "เกิด", "การเตือน", "รับทราบ", "หาย" } };
    static const int X[2][4] = { { 24, 220, 640, 740 }, { 24, 220, 740, 880 } };
    for (int i = 0; i < 4; i++) ft_text(X[past][i], AY - 12, H[past][i], 20, FT_REGULAR, C_S500);
    for (int i = 0; i <= AROWS; i++) fill(24, AY + i * AROW, 976, 1, C_S200);
}

static const char *clock_of(char *s, size_t n, time_t t, int day)
{
    struct tm tm;
    if (!t) return "";
    gmtime_r(&t, &tm);
    strftime(s, n, day ? "%d/%m %H:%M:%S" : "%H:%M:%S", &tm);
    return s;
}

static void alarm_tick(int force)
{
    static unsigned sh_ver;
    static int sh_held, sh_usb, sh_quiet;
    int quiet = (alarm_silent() + 59) / 60, h = held ? held->x : 0, rows = alarm_history_rows();
    unsigned ver = alarm_version();
    HkUsb u;
    usb_state(&u);
    if (!force && ver == sh_ver && h == sh_held && u.state == sh_usb && quiet == sh_quiet) return;
    sh_ver = ver; sh_held = h; sh_usb = u.state; sh_quiet = quiet;
    int active, waiting;
    char s[160];
    alarm_count(&active, &waiting);
    button(&NOW, "ตอนนี้", 1, !past);
    button(&PAST, "ประวัติ", 1, past);
    if (!past) {
        button(&ALL, "รับทราบทั้งหมด", waiting > 0, 1);
        snprintf(s, sizeof s, quiet ? "เปิดเสียง (เงียบอีก %d นาที)" : "ปิดเสียง %d นาที", quiet ? quiet : 10);
        button(&QUIET, s, 1, quiet > 0);
    }
    else button(&OUT, u.state == USB_BUSY ? "กำลังเขียน" : u.state == USB_DONE && !strncmp(u.file, "ALARM", 5) ? "เสร็จ ถอดได้" :
                      u.state == USB_FAILED ? "เขียนไม่ได้" : "ลง USB", u.state != USB_NONE && u.state != USB_BUSY, 0);
    if (past) { button(&NEWER, "ใหม่กว่า", skip > 0, 0); button(&OLDER, "เก่ากว่า", skip + AROWS < rows, 0); }

    HkAlmLine l[AROWS];
    int n = past ? alarm_history(l, AROWS, skip) : alarm_list(l, AROWS);
    restore_bg(24, AY, 976, AROWS * AROW + 2);
    if (!n) ft_text(220, AY + 31, "ไม่มีการเตือน", 24, FT_REGULAR, C_S400);
    for (int i = 0; i < n; i++) {
        int y = AY + i * AROW + 31, p = 1;
        ft_text(24, y, clock_of(s, sizeof s, l[i].on, 1), 22, FT_REGULAR, C_S500);
        if (!l[i].no) { ft_text(220, y, "เปิดโปรแกรม", 22, FT_REGULAR, C_S400); continue; }
        ft_text(220, y, l[i].text, 24, l[i].acked ? FT_REGULAR : FT_BOLD, l[i].active ? C_TEXT : C_S500);
        if (past) {
            ft_text(740, y, clock_of(s, sizeof s, l[i].ack, 0), 22, FT_REGULAR, C_S500);
            ft_text(880, y, l[i].active ? "ยังอยู่" : clock_of(s, sizeof s, l[i].off, 0), 22, FT_REGULAR, l[i].active ? C_TEXT : C_S500);
            continue;
        }
        for (int d = 0; d < l[i].dec; d++) p *= 10;
        if (l[i].has_val) { snprintf(s, sizeof s, "%.*f", l[i].dec, (double)l[i].val / p); ft_text(640, y, s, 24, FT_REGULAR, C_TEXT); }
        ft_text(740, y, !l[i].active ? "หายแล้ว รอรับทราบ" : l[i].acked ? "ยังอยู่ รับทราบแล้ว" : "ยังอยู่ รอรับทราบ", 22,
                l[i].acked ? FT_REGULAR : FT_BOLD, l[i].acked ? C_S500 : C_A400);
    }
    present(24, AY, 976, AROWS * AROW + 2);
}

static void alarm_down(int x, int y)
{
    const Box *const B[2][5] = { { &NOW, &PAST, &QUIET, &ALL, &ALL }, { &NOW, &PAST, &OUT, &NEWER, &OLDER } };
    for (int i = 0; i < 5; i++) if (in(B[past][i], x, y)) held = B[past][i];
}

static void alarm_up(int x, int y)
{
    const Box *b = held && in(held, x, y) ? held : NULL;
    held = NULL;
    if (b == &ALL) alarm_ack_all();
    else if (b == &QUIET) alarm_silence(alarm_silent() ? 0 : 600);
    else if (b == &OUT) usb_export("ALARM", alarm_csv, NULL);
    else if (b == &NEWER || b == &OLDER) {
        int rows = alarm_history_rows();
        skip += b == &OLDER ? AROWS : -AROWS;
        if (skip >= rows) skip -= AROWS;
        if (skip < 0) skip = 0;
        alarm_tick(1);
    } else if (b) { past = b == &PAST; skip = 0; draw(); }
}
