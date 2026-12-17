/* page_recipe.h - the recipe page of batch.c: pick one, change its values, send it to the PLC. */
#define RX 328                     /* the values */
#define RW 672
#define RY 124
#define RROW 48
#define COL_OWN 330                /* from RX: the recipe's value, then the PLC's */
#define COL_PLC 560

static int sel;                    /* the recipe on the screen */
static const Box *sure;            /* the button that asks once more before it replaces a recipe */
static long long sure_until;
static const Box SEND = { RX, 424, 260, 60 }, TAKE = { RX + 276, 424, 396, 60 };
static const Box XOUT = { 24, 424, 134, 60 }, XIN = { 170, 424, 134, 60 };

static Box rcp_box(int r) { return (Box){ 24, 80 + r * 66, 280, 60 }; }
static Box val_box(int i) { return (Box){ RX + COL_OWN - 130, RY + i * RROW, 180, RROW - 6 }; }

static void recipe_static(void)
{
    ft_text(RX, RY - 12, "รายการ", 20, FT_REGULAR, C_S500);
    ft_text_r(RX + COL_OWN + 36, RY - 12, "ในสูตร", 20, FT_REGULAR, C_S500);
    ft_text_r(RX + COL_PLC, RY - 12, "ใน PLC", 20, FT_REGULAR, C_S500);
    for (int i = 0; i < NITEM; i++) {
        int y = RY + i * RROW;
        fill(RX, y + RROW - 3, RW, 1, C_S200);
        ft_text(RX, y + 30, ITEMS[i].label, 24, FT_REGULAR, C_TEXT);
        ft_text(RX + COL_PLC + 16, y + 30, ITEMS[i].unit, 20, FT_REGULAR, C_S500);
    }
}

static const char *why_words(char *s, size_t n)
{
    HkRcpWhy w;
    char a[24], b[24];
    recipe_why(&w);
    const HkRcpItem *it = &ITEMS[w.item];
    switch (w.code) {
    case WHY_UTF8: snprintf(s, n, "ตัวอักษรในไฟล์อ่านไม่ได้ ใน Excel ให้ Save เป็น CSV UTF-8"); break;
    case WHY_QUOTES: snprintf(s, n, "บรรทัด %d ห้ามมีเครื่องหมายคำพูดหรือ Comma ในชื่อ", w.line); break;
    case WHY_COLUMNS: snprintf(s, n, "บรรทัด %d หัวตารางไม่ตรงกับโปรแกรมนี้", w.line); break;
    case WHY_NAME: snprintf(s, n, "บรรทัด %d ชื่อสูตรว่างหรือยาวเกินไป", w.line); break;
    case WHY_MANY: snprintf(s, n, "มีเกิน %d สูตร", NRECIPE); break;
    case WHY_NUMBER: snprintf(s, n, "บรรทัด %d %s \"%s\" ไม่ใช่ตัวเลขที่มีทศนิยมไม่เกิน %d ตำแหน่ง", w.line, it->label, w.text, it->dec); break;
    case WHY_RANGE: snprintf(s, n, "บรรทัด %d %s %s ต้องอยู่ระหว่าง %s ถึง %s", w.line, it->label, w.text,
                             rcp_fmt(a, sizeof a, it->min, it->dec), rcp_fmt(b, sizeof b, it->max, it->dec)); break;
    case WHY_EMPTY: snprintf(s, n, "ไม่มีสูตรในไฟล์"); break;
    default: snprintf(s, n, "ไม่ใช่ไฟล์ CSV");
    }
    return s;
}

/* One line under the buttons: how the last thing went. Returns its colour. */
static uint32_t recipe_words(char *s, size_t n)
{
    HkRcpState st;
    HkUsb u;
    static HkRcpState was;
    static int was_usb;
    static int about;              /* 1 = the PLC, 2 = the stick: whichever happened last */
    recipe_state(&st);
    usb_state(&u);
    if (memcmp(&st, &was, sizeof st)) { was = st; about = 1; }
    if (u.state != was_usb) { if (u.state >= USB_BUSY) about = 2; else if (about == 2) about = 0; was_usb = u.state; }
    s[0] = 0;
    if (sure == &XIN && now_ms() < sure_until) { snprintf(s, n, "แตะอีกครั้ง เพื่อทับทุกสูตรด้วยไฟล์ RECIPE.csv จาก USB"); return C_TEXT; }
    int r = recipe_loaded();
    if (about == 1 && st.state == RCP_FAILED && r == st.recipe + 1 && recipe_in_plc(st.recipe) == 1) st.state = RCP_SENT;   /* only the last answer was lost */
    if (about == 1) switch (st.state) {
    case RCP_SENDING: snprintf(s, n, "กำลังส่งสูตร %d", st.recipe + 1); return C_TEXT;
    case RCP_SENT: snprintf(s, n, "ส่งสูตร %d ครบ %d ค่า อ่านกลับมาตรงกัน", st.recipe + 1, NITEM); return C_T300;
    case RCP_FAILED:
        if (!st.mixed) snprintf(s, n, "ส่งไม่ได้ PLC %s ค่าใน PLC ยังเป็นชุดเดิม", st.error == RCP_REFUSED ? "ไม่รับ Address" : "ไม่ตอบ");
        else if (st.error == RCP_DIFFERENT) snprintf(s, n, "PLC ไม่รับค่า %s ส่งใหม่ก่อนเดินเครื่อง", st.item < 0 ? "เลขสูตร" : ITEMS[st.item].label);
        else snprintf(s, n, "ส่งไม่ครบ ค่าใน PLC ปนกันอยู่ ส่งใหม่ก่อนเดินเครื่อง");
        return C_A400;
    }
    if (about == 2) {
        if (u.state == USB_BUSY) snprintf(s, n, u.import ? "กำลังอ่านจาก USB" : "กำลังเขียนลง USB อย่าเพิ่งถอด");
        else if (u.state == USB_DONE) snprintf(s, n, u.import ? "นำสูตรเข้าจาก %s แล้ว" : "เขียน %s แล้ว ถอด USB ได้", u.file);
        else if (u.error == ENOENT) snprintf(s, n, "ไม่พบไฟล์ RECIPE.csv ใน USB");
        else if (u.import && u.error == EINVAL) { char w[200]; snprintf(s, n, "ไม่รับไฟล์นี้ %s", why_words(w, sizeof w)); }
        else snprintf(s, n, u.error == ENODEV ? "USB ถูกถอดก่อนเสร็จ" : "ใช้ USB นี้ไม่ได้ ลองตัวอื่น");
        return u.state == USB_FAILED ? C_A400 : C_TEXT;
    }
    switch (recipe_health()) {
    case RCP_OLDER: snprintf(s, n, "ไฟล์สูตรเสีย ค่าที่แก้ครั้งล่าสุดหายไป ตรวจค่าก่อนส่ง"); return C_A400;
    case RCP_LOST: snprintf(s, n, "อ่านสูตรที่เก็บไว้ไม่ได้ ค่าที่เห็นเป็นค่าเริ่มต้น ตรวจก่อนส่ง"); return C_A400;
    case RCP_UNSAVED: snprintf(s, n, "เก็บสูตรลงจอไม่ได้ ค่าที่แก้จะหายเมื่อปิดไฟ"); return C_A400;
    }
    if (r == 0) snprintf(s, n, "ใน PLC ยังไม่มีสูตรที่ครบ ส่งสูตรก่อนเดินเครื่อง");
    return C_TEXT;
}

static void recipe_tick(int force)
{
    static char sh[NITEM][48], sh_row[NRECIPE][RCP_NAME + 8], sh_say[256], sh_btn[32];
    char k[RCP_NAME + 8], name[RCP_NAME], a[16], b[16], s[256];
    int loaded = recipe_loaded();
    for (int r = 0; r < NRECIPE; r++) {
        int in_plc = loaded == r + 1 ? recipe_in_plc(r) : -1;
        recipe_name(r, name, sizeof name);
        snprintf(k, sizeof k, "%d%d%s", r == sel, in_plc, name);
        if (!force && !strcmp(k, sh_row[r])) continue;
        snprintf(sh_row[r], sizeof sh_row[r], "%s", k);
        Box q = rcp_box(r);
        restore_bg(q.x, q.y, q.w, q.h);
        chamfer_fill(q.x, q.y, q.w, q.h, 10, r == sel ? C_S200 : C_S50, r == sel ? C_S200 : C_S50);
        chamfer_line(q.x, q.y, q.w, q.h, 10, r == sel ? C_S500 : C_S200, 255);
        snprintf(s, sizeof s, "%d", r + 1);
        int two = in_plc >= 0, y = q.y + (two ? 28 : 39);
        if (strcmp(name, s)) ft_text(q.x + 16, y, s, 24, FT_REGULAR, C_S500);
        snprintf(s, sizeof s, "สูตร %s", name);
        ft_text(q.x + 44, y, strlen(name) < 3 ? s : name, 24, r == sel ? FT_BOLD : FT_REGULAR, C_TEXT);
        if (two) ft_text(q.x + 44, q.y + 50, in_plc ? "อยู่ใน PLC" : "อยู่ใน PLC แต่ค่าต่างกัน", 18, FT_BOLD, in_plc ? C_T300 : C_A400);
        present(q.x, q.y, q.w, q.h);
    }
    for (int i = 0; i < NITEM; i++) {
        int v = 0, known = recipe_plc_value(i, &v), own = recipe_get(sel, i);
        kpd_fmt(a, sizeof a, own, ITEMS[i].dec);
        if (known) kpd_fmt(b, sizeof b, v, ITEMS[i].dec); else snprintf(b, sizeof b, "----");
        snprintf(k, sizeof k, "%s|%s", a, b);
        if (!force && !strcmp(k, sh[i])) continue;
        snprintf(sh[i], sizeof sh[i], "%s", k);
        Box q = val_box(i);
        restore_bg(q.x, q.y, RX + COL_PLC + 6 - q.x, q.h);
        fill(q.x, q.y, q.w, q.h, C_WELL);
        corners(q.x, q.y, q.w, q.h, 8, C_S400);
        ft_text_r(q.x + q.w - 14, q.y + 31, a, 28, FT_BOLD, C_TEXT);
        ft_text_r(RX + COL_PLC, q.y + 30, b, 24, FT_REGULAR, known && v == own ? C_S500 : C_TEXT);
        present(q.x, q.y, RX + COL_PLC + 6 - q.x, q.h);
    }
    HkRcpState st;
    HkUsb u;
    recipe_state(&st);
    usb_state(&u);
    int sending = st.state == RCP_SENDING, stick = u.state != USB_NONE && u.state != USB_BUSY;
    if (now_ms() >= sure_until) sure = NULL;
    snprintf(k, sizeof k, "%d%d%d%d%ld", sending, stick, !sure ? 0 : sure == &TAKE ? 1 : 2, loaded >= 0, held ? (long)held->x * 1000 + held->y : 0L);
    if (force || strcmp(k, sh_btn)) {
        snprintf(sh_btn, sizeof sh_btn, "%s", k);
        button(&SEND, "ส่งเข้า PLC", !sending, 1);
        button(&TAKE, sure == &TAKE ? "แตะอีกครั้ง เพื่อทับสูตรนี้" : "อ่านค่าจาก PLC มาเก็บ", loaded >= 0, sure == &TAKE);
        button(&XOUT, "ลง USB", stick, 0);
        button(&XIN, sure == &XIN ? "แตะอีกครั้ง" : "จาก USB", stick, sure == &XIN);
    }
    uint32_t c = recipe_words(s, sizeof s);
    if (force || strcmp(s, sh_say)) {
        snprintf(sh_say, sizeof sh_say, "%s", s);
        restore_bg(24, 490, 976, 46);
        ft_text(24, 522, s, ft_width(s, 24, FT_BOLD) < 976 ? 24 : 18, FT_BOLD, c);
        present(24, 490, 976, 46);
    }
}

static void value_entered(int v, void *arg)
{
    int i = (int)(intptr_t)arg;
    if (recipe_set(sel, i, v) == 0) recipe_save();
}

static void recipe_down(int x, int y)
{
    const Box *const B[] = { &SEND, &TAKE, &XOUT, &XIN };
    for (int i = 0; i < 4; i++) if (in(B[i], x, y)) held = B[i];
}

static void recipe_up(int x, int y)
{
    char s[96];
    const Box *b = held && in(held, x, y) ? held : NULL;
    HkUsb u;
    usb_state(&u);
    if ((b == &TAKE && recipe_loaded() < 0) || ((b == &XOUT || b == &XIN) && (u.state == USB_NONE || u.state == USB_BUSY))) b = NULL;   /* drawn dead */
    if ((b == &TAKE || b == &XIN) && sure != b) { sure = b; sure_until = now_ms() + 4000; return; }
    sure = NULL;
    if (b == &SEND) recipe_send(sel);
    else if (b == &XOUT) usb_export("RECIPE", recipe_csv, NULL);
    else if (b == &XIN) usb_import("RECIPE.csv", recipe_read_csv, NULL);
    else if (b == &TAKE) {
        if (recipe_take(sel) == 0) { recipe_save(); printf("batch: recipe %d taken from the PLC\n", sel + 1); }
        else printf("batch: the PLC's values cannot be taken\n");
    }
    if (held) return;
    for (int r = 0; r < NRECIPE; r++) { Box q = rcp_box(r); if (in(&q, x, y)) { sel = r; return; } }
    for (int i = 0; i < NITEM; i++) {
        Box q = val_box(i);
        if (!in(&q, x, y)) continue;
        snprintf(s, sizeof s, "%s (%s)", ITEMS[i].label, ITEMS[i].unit);
        keypad_open(s, recipe_get(sel, i), 1, ITEMS[i].min, ITEMS[i].max, ITEMS[i].dec, value_entered, (void *)(intptr_t)i, draw);
        return;
    }
}
