/*
 * screen_controls.h - CONTROLS: the SKTool controls rebuilt (bit buttons in the four modes,
 * bit lamps, numeric inputs with a keypad, numeric displays with scaling and range marks).
 * PLC addresses: writes M100 M101 M102 D100 D102; reads those and Y0.
 */

static void shell_redraw(void);

enum { K_BTN, K_LAMP, K_NIN, K_NOUT };
enum { B_SET, B_RESET, B_INCH, B_ALT };
enum { T_S16, T_U16 };

typedef struct {
    int kind, x, y, w, h;
    const char *title, *sub;
    Addr wr, mon;          /* write address; monitor (read) address */
    int mode;              /* bit button mode */
    int bitno;             /* lamp on a word: bit number 0..15, -1 = plain bit */
    int flicker;           /* lamp flashes while ON */
    int type, dec, digits, lead0;
    int min, max;          /* input limits, raw units */
    int gain_x100, off;    /* display = raw * gain_x100 / 100 + off (raw units) */
    int lo, hi;            /* range marks on the displayed raw value; lo < hi to enable */
    int cells;             /* 7-segment digit cells shown at least (unused ones stay unlit) */
    int pressed;
    long long key;         /* what was drawn last */
} Ctl;

#define A(c, n) ((Addr){ c, n })
static Ctl ctl[] = {
    { .kind = K_BTN, .x = 24,  .y = 92, .w = 230, .h = 112, .title = "SET",       .wr = A('M', 100), .mon = A('M', 100), .mode = B_SET },
    { .kind = K_BTN, .x = 270, .y = 92, .w = 230, .h = 112, .title = "RESET",     .wr = A('M', 100), .mon = A('M', 100), .mode = B_RESET },
    { .kind = K_BTN, .x = 516, .y = 92, .w = 230, .h = 112, .title = "INCHING",   .wr = A('M', 101), .mon = A('M', 101), .mode = B_INCH },
    { .kind = K_BTN, .x = 762, .y = 92, .w = 230, .h = 112, .title = "ALTERNATE", .wr = A('M', 102), .mon = A('M', 102), .mode = B_ALT },
    { .kind = K_LAMP, .x = 24,  .y = 242, .w = 182, .h = 100, .title = "M100",   .sub = "ตั้ง / รีเซ็ต",  .mon = A('M', 100), .bitno = -1 },
    { .kind = K_LAMP, .x = 222, .y = 242, .w = 182, .h = 100, .title = "M101",   .sub = "กดค้างไว้",  .mon = A('M', 101), .bitno = -1 },
    { .kind = K_LAMP, .x = 420, .y = 242, .w = 182, .h = 100, .title = "M102",   .sub = "กะพริบ",  .mon = A('M', 102), .bitno = -1, .flicker = 1 },
    { .kind = K_LAMP, .x = 618, .y = 242, .w = 182, .h = 100, .title = "D102.0", .sub = "บิตในเวิร์ด", .mon = A('D', 102), .bitno = 0 },
    { .kind = K_LAMP, .x = 816, .y = 242, .w = 176, .h = 100, .title = "Y0",     .sub = "เอาต์พุต",      .mon = A('Y', 0),   .bitno = -1 },
    { .kind = K_NIN,  .x = 24,  .y = 380, .w = 230, .h = 150, .title = "SETPOINT D100", .sub = "0.0 - 150.0",
      .wr = A('D', 100), .mon = A('D', 100), .type = T_S16, .dec = 1, .min = 0, .max = 1500, .gain_x100 = 100, .cells = 4 },
    { .kind = K_NOUT, .x = 270, .y = 380, .w = 230, .h = 150, .title = "READ D100", .sub = "รูปแบบเดียวกัน",
      .mon = A('D', 100), .type = T_S16, .dec = 1, .gain_x100 = 100, .cells = 4 },
    { .kind = K_NOUT, .x = 516, .y = 380, .w = 230, .h = 150, .title = "D100 X0.5+10", .sub = "LOW <20 HIGH >60",
      .mon = A('D', 100), .type = T_S16, .dec = 1, .gain_x100 = 50, .off = 100, .lo = 200, .hi = 600, .cells = 4 },
    { .kind = K_NIN,  .x = 762, .y = 380, .w = 230, .h = 150, .title = "COUNT D102", .sub = "0000 - 9999",
      .wr = A('D', 102), .mon = A('D', 102), .type = T_U16, .digits = 4, .lead0 = 1, .min = 0, .max = 9999, .gain_x100 = 100, .cells = 4 },
};
#define NCTL ((int)(sizeof ctl / sizeof ctl[0]))

static long long pow10i(int n) { long long p = 1; while (n-- > 0) p *= 10; return p; }

/* Format a raw integer the way SKTool's numeric controls do: shift the decimal point by
 * `dec`, keep only the lowest `digits` digits (the manual: "the display exceeds this value,
 * ignores the redundant bits"), pad with zeros when lead0 is set. */
static void fmt_num(char *s, size_t n, long long v, int dec, int digits, int lead0)
{
    int neg = v < 0;
    unsigned long long a = (unsigned long long)(neg ? -v : v), p = (unsigned long long)pow10i(dec);
    if (digits > 0) a %= (unsigned long long)pow10i(digits);
    int iw = (digits > 0 && lead0) ? digits - dec : 1;
    if (iw < 1) iw = 1;
    if (dec > 0) snprintf(s, n, "%s%0*llu.%0*llu", neg ? "-" : "", iw, a / p, dec, a % p);
    else snprintf(s, n, "%s%0*llu", neg ? "-" : "", iw, a);
}

static int in_ctl(const Ctl *c, int x, int y) { return hit(x, y, c->x, c->y, c->w, c->h); }

/* Current state of a control; *valid = 0 when the PLC did not answer. */
static long long ctl_value(const Ctl *c, int *valid)
{
    int v = 0;
    if (c->kind == K_BTN) { *valid = get_bit(c->mon, &v); return v; }
    if (c->kind == K_LAMP) {
        if (c->bitno >= 0) { *valid = get_word(c->mon.n, &v, 0); return (v >> c->bitno) & 1; }
        *valid = get_bit(c->mon, &v); return v;
    }
    *valid = get_word(c->mon.n, &v, c->type == T_S16);
    return (long long)v * c->gain_x100 / 100 + c->off;
}

static int flash_phase;

static long long ctl_key(const Ctl *c)
{
    int valid;
    long long v = ctl_value(c, &valid);
    int fl = c->kind == K_LAMP && c->flicker && v ? flash_phase : 0;
    return (long long)(((unsigned long long)v << 8) | (unsigned)(valid << 2) | (unsigned)(c->pressed << 1) | (unsigned)fl);
}

#define GLOW 8   /* how far outside its rectangle a control's glow may reach */

static void draw_ctl(Ctl *c)
{
    int valid;
    long long v = ctl_value(c, &valid);
    char s[40];
    int cx = c->x + c->w / 2;
    c->key = ctl_key(c);
    restore_bg(c->x - GLOW, c->y - GLOW, c->w + 2 * GLOW, c->h + 2 * GLOW);

    if (c->kind == K_BTN) {
        int lit = valid && v;
        if (c->pressed) {
            chamfer_fill(c->x, c->y, c->w, c->h, 14, C_S200, C_S200);
            chamfer_line(c->x, c->y, c->w, c->h, 14, C_T300, 255);
        } else if (lit) {
            chamfer_glow(c->x, c->y, c->w, c->h, 14, C_T500, 120, 6);
            chamfer_fill(c->x, c->y, c->w, c->h, 14, RGB(0x0B, 0x45, 0x40), C_T950);
            chamfer_line(c->x, c->y, c->w, c->h, 14, C_T400, 255);
        } else {
            chamfer_fill(c->x, c->y, c->w, c->h, 14, C_S100, C_S50);
            chamfer_line(c->x, c->y, c->w, c->h, 14, C_S300, 255);
        }
        text_c(cx, c->y + 16, c->title, 2, lit || c->pressed ? C_TEXT : C_S500);
        snprintf(s, sizeof s, "%c%d", c->wr.area, c->wr.n);
        text_c(cx, c->y + 40, s, 2, lit ? C_T300 : C_S400);
        text_c(cx, c->y + 66, valid ? (v ? "ON" : "OFF") : "----", 4, lit ? C_T300 : C_S400);
    } else if (c->kind == K_LAMP) {
        int on = valid && v && !(c->flicker && flash_phase);
        chamfer_fill(c->x, c->y, c->w, c->h, 10, C_S50, C_S50);
        chamfer_line(c->x, c->y, c->w, c->h, 10, C_S200, 255);
        int lx = c->x + 38, ly = c->y + c->h / 2;
        if (!valid) { ring(lx, ly, 15, 2, C_S300); text_c(lx + 1, ly - 7, "?", 2, C_S400); }
        else if (on) led(lx, ly, 15, 30, C_T300, C_T500, C_T500, 150);
        else { disc_aa(lx, ly, 15, RGB(0x0A, 0x14, 0x14)); ring(lx, ly, 15, 2, C_S300); }
        text(c->x + 70, c->y + 20, c->title, 2, C_TEXT);
        text(c->x + 70, c->y + 44, c->sub, 2, C_S400);
        text(c->x + 70, c->y + 68, valid ? (v ? "ON" : "OFF") : "----", 2, valid && v ? C_T300 : C_S400);
    } else {                                /* numeric input / display */
        uint32_t on = C_TEXT;
        int glow = 50;
        const char *tag = NULL;
        if (valid && c->lo < c->hi) {      /* range marks: dim below, teal above */
            if (v < c->lo) { on = C_S400; glow = 0; tag = "LOW"; }
            else if (v > c->hi) { on = C_T300; glow = 140; tag = "HIGH"; }
        }
        chamfer_fill(c->x, c->y, c->w, c->h, 12, C_S50, C_S50);
        chamfer_line(c->x, c->y, c->w, c->h, 12, C_S200, 255);
        text(c->x + 14, c->y + 14, c->title, 2, C_TEXT);
        text(c->x + 14, c->y + 38, c->sub, 2, C_S400);
        if (tag) text_r(c->x + c->w - 14, c->y + 14, tag, 2, glow ? C_T400 : C_S500);
        int bx = c->x + 12, by = c->y + 62, bw = c->w - 24, bh = 74;
        fill(bx, by, bw, bh, c->pressed ? C_S100 : C_WELL);
        if (c->kind == K_NIN) corners(bx, by, bw, bh, 12, c->pressed ? C_T300 : C_S500);
        else frame(bx, by, bw, bh, 1, C_S200);
        if (valid) fmt_num(s, sizeof s, v, c->dec, c->digits, c->lead0);
        else snprintf(s, sizeof s, "----");
        const Seg7 *g = seg_width(&SEG_BIG, s, c->cells) <= bw - 24 ? &SEG_BIG : &SEG_SMALL;
        seg_text(g, bx + bw - 22, by + (bh - g->h) / 2, s, c->cells, valid ? on : C_S400, valid ? glow : 0);
    }
    present(c->x - GLOW, c->y - GLOW, c->w + 2 * GLOW, c->h + 2 * GLOW);
}

/* ---- the keypad of a numeric input. Opening it dims the whole screen once (into `under`);
 * after that only the keypad's own rectangle is redrawn. */
static Ctl *kp_ctl;              /* the input being edited, NULL = keypad closed */
static char kp_buf[16];
static const char *kp_msg = "";
static uint32_t *under;          /* the dimmed screen behind the keypad */
#define KP_X 262
#define KP_Y 44
#define KP_W 500
#define KP_H 532
#define KP_M 12                  /* the keypad's glow margin */
static const char *KP_KEYS[16] = { "7", "8", "9", "DEL", "4", "5", "6", "CLR",
                                   "1", "2", "3", "ESC", "+/-", "0", ".", "ENTER" };
static int kp_pressed = -1, kp_fresh;

static void kp_key_rect(int i, int *x, int *y, int *w, int *h)
{
    *w = 110; *h = 70;
    *x = KP_X + 15 + (i % 4) * 120;
    *y = KP_Y + 222 + (i / 4) * 77;
}

static int kp_key_at(int x, int y)
{
    for (int i = 0; i < 16; i++) {
        int kx, ky, kw, kh;
        kp_key_rect(i, &kx, &ky, &kw, &kh);
        if (hit(x, y, kx, ky, kw, kh)) return i;
    }
    return -1;
}

static void draw_keypad(void)
{
    char s[96], a[20], b[20];   /* Thai is 3 bytes a character in UTF-8 */
    int full = kp_fresh;
    if (kp_fresh) {
        for (size_t i = 0; i < (size_t)W * H; i++) {
            uint32_t p = px[i];
            under[i] = RGB(((p >> 16) & 255) * 3 / 10, ((p >> 8) & 255) * 3 / 10, (p & 255) * 3 / 10);
        }
        memcpy(px, under, (size_t)W * H * 4);
        kp_fresh = 0;
    }
    restore_from(under, KP_X - KP_M, KP_Y - KP_M, KP_W + 2 * KP_M, KP_H + 2 * KP_M);
    chamfer_glow(KP_X, KP_Y, KP_W, KP_H, 20, C_T500, 100, 8);
    chamfer_fill(KP_X, KP_Y, KP_W, KP_H, 20, C_S100, C_S50);
    chamfer_line(KP_X, KP_Y, KP_W, KP_H, 20, C_T400, 255);
    text_c(KP_X + KP_W / 2, KP_Y + 16, kp_ctl->title, 3, C_TEXT);
    int valid, cur = (int)ctl_value(kp_ctl, &valid);
    if (valid) fmt_num(a, sizeof a, cur, kp_ctl->dec, kp_ctl->digits, kp_ctl->lead0);
    snprintf(s, sizeof s, "ค่าปัจจุบัน %s", valid ? a : "----");
    text_c(KP_X + KP_W / 2, KP_Y + 50, s, 2, C_S400);
    fill(KP_X + 15, KP_Y + 74, KP_W - 30, 72, C_WELL);
    corners(KP_X + 15, KP_Y + 74, KP_W - 30, 72, 14, C_T400);
    seg_text(&SEG_KP, KP_X + KP_W - 44, KP_Y + 74 + (72 - SEG_KP.h) / 2, kp_buf, 6, C_TEXT, 50);
    fmt_num(a, sizeof a, kp_ctl->min, kp_ctl->dec, kp_ctl->digits, 0);
    fmt_num(b, sizeof b, kp_ctl->max, kp_ctl->dec, kp_ctl->digits, 0);
    snprintf(s, sizeof s, "ต่ำสุด %s   สูงสุด %s", a, b);
    text_c(KP_X + KP_W / 2, KP_Y + 160, s, 2, C_S400);
    text_c(KP_X + KP_W / 2, KP_Y + 188, kp_msg, 2, C_TEXT);
    for (int i = 0; i < 16; i++) {
        int x, y, w, h;
        kp_key_rect(i, &x, &y, &w, &h);
        int enter = i == 15, fn = strlen(KP_KEYS[i]) > 1 && !enter, down = i == kp_pressed;
        if (down) {
            chamfer_fill(x, y, w, h, 8, C_T900, C_T950);
            chamfer_line(x, y, w, h, 8, C_T300, 255);
        } else if (enter) {
            chamfer_fill(x, y, w, h, 8, C_T400, C_T500);
            chamfer_line(x, y, w, h, 8, C_T300, 255);
        } else {
            chamfer_fill(x, y, w, h, 8, C_S200, C_S100);
            chamfer_line(x, y, w, h, 8, C_S300, 255);
        }
        int sc = strlen(KP_KEYS[i]) > 3 ? 2 : 3;
        text_c(x + w / 2, y + (h - 7 * sc) / 2, KP_KEYS[i], sc, enter && !down ? C_PAGE : fn ? C_S500 : C_TEXT);
    }
    if (full) present_all();
    else present(KP_X - KP_M, KP_Y - KP_M, KP_W + 2 * KP_M, KP_H + 2 * KP_M);
}

/* Parse the keypad text to a raw value with `dec` implied decimals. */
static int kp_parse(const char *t, int dec, long long *out)
{
    int neg = 0, seen_dot = 0, fd = 0, any = 0;
    long long v = 0;
    if (*t == '-') { neg = 1; t++; }
    for (; *t; t++) {
        if (*t == '.') { if (seen_dot || dec == 0) return -1; seen_dot = 1; continue; }
        if (*t < '0' || *t > '9') return -1;
        if (seen_dot) { if (++fd > dec) return -2; }
        v = v * 10 + (*t - '0');
        any = 1;
        if (v > 1000000000LL) return -1;
    }
    if (!any) return -1;
    v *= pow10i(dec - fd);
    *out = neg ? -v : v;
    return 0;
}

static void kp_close(void) { kp_ctl = NULL; kp_pressed = -1; shell_redraw(); }

static void kp_press(int k)
{
    size_t n = strlen(kp_buf);
    const char *key = KP_KEYS[k];
    kp_msg = "";
    if (k == 3) { if (n) kp_buf[n - 1] = '\0'; }
    else if (k == 7) kp_buf[0] = '\0';
    else if (k == 11) { printf("keypad %s: ESC\n", kp_ctl->title); kp_close(); return; }
    else if (k == 12) {
        if (kp_ctl->min >= 0) kp_msg = "ค่าติดลบไม่ได้";
        else if (kp_buf[0] == '-') memmove(kp_buf, kp_buf + 1, n);
        else if (n < sizeof kp_buf - 1) { memmove(kp_buf + 1, kp_buf, n + 1); kp_buf[0] = '-'; }
    } else if (k == 15) {
        long long raw;
        int r = kp_parse(kp_buf, kp_ctl->dec, &raw);
        if (r == -2) kp_msg = "ทศนิยมเกินกำหนด";
        else if (r < 0) kp_msg = "ใส่ตัวเลขก่อน";
        else if (raw < kp_ctl->min || raw > kp_ctl->max) kp_msg = "เกินช่วงที่กำหนด";
        else {
            printf("keypad %s: ENTER %s -> %c%d = %lld\n", kp_ctl->title, kp_buf, kp_ctl->wr.area, kp_ctl->wr.n, raw);
            put_value(kp_ctl->wr, (int)raw);
            kp_close();
            return;
        }
        printf("keypad %s: %s rejected (%s)\n", kp_ctl->title, kp_buf, kp_msg);
    } else if (n < 9) {
        if (key[0] == '.' && (kp_ctl->dec == 0 || strchr(kp_buf, '.'))) kp_msg = "ใส่จุดทศนิยมได้จุดเดียว";
        else { kp_buf[n] = key[0]; kp_buf[n + 1] = '\0'; }
    }
    draw_keypad();
}

/* ---- the Screen */
static int ctl_active = -1;

static int controls_setup(void)
{
    under = malloc((size_t)W * H * 4);
    return under ? 0 : -1;
}

static void controls_statics(void)
{
    section(24, 68, 1000, "BIT BUTTON · ปุ่มสั่งงานบิต");
    section(24, 218, 1000, "BIT LAMP · ไฟแสดงสถานะบิต");
    section(24, 356, 1000, "NUMERIC INPUT / DISPLAY · ป้อนและแสดงค่าตัวเลข");
}

static void controls_dynamic(int force)
{
    if (kp_ctl) { if (force) { kp_fresh = 1; draw_keypad(); } return; }
    for (int i = 0; i < NCTL; i++)
        if (force || ctl_key(&ctl[i]) != ctl[i].key) draw_ctl(&ctl[i]);
}

static int controls_tick(void)
{
    flash_phase = (int)((now_ms() / 500) & 1);       /* 1 s flicker period */
    controls_dynamic(0);
    return 50;
}

static void controls_down(int x, int y)
{
    if (kp_ctl) {
        kp_pressed = kp_key_at(x, y);
        if (kp_pressed >= 0) draw_keypad();
        return;
    }
    ctl_active = -1;
    for (int i = 0; i < NCTL; i++)
        if (in_ctl(&ctl[i], x, y) && (ctl[i].kind == K_BTN || ctl[i].kind == K_NIN)) ctl_active = i;
    if (ctl_active < 0) return;
    Ctl *c = &ctl[ctl_active];
    c->pressed = 1;
    if (c->kind == K_BTN) {
        int v = 0, valid = get_bit(c->mon, &v);
        switch (c->mode) {          /* bit buttons act on press, like the stock HMI */
        case B_SET:   put_value(c->wr, 1); break;
        case B_RESET: put_value(c->wr, 0); break;
        case B_INCH:  put_value(c->wr, 1); break;
        case B_ALT:   put_value(c->wr, valid ? !v : 1); break;
        }
    }
    draw_ctl(c);
}

static void controls_up(int x, int y)
{
    if (kp_ctl) {
        int k = kp_pressed;
        kp_pressed = -1;
        if (k >= 0 && kp_key_at(x, y) == k) kp_press(k);
        else if (kp_ctl) draw_keypad();
        return;
    }
    if (ctl_active < 0) return;
    Ctl *c = &ctl[ctl_active];
    ctl_active = -1;
    c->pressed = 0;
    if (c->kind == K_BTN && c->mode == B_INCH) put_value(c->wr, 0);   /* released anywhere */
    draw_ctl(c);                                     /* unpressed, before the keypad dims it */
    if (c->kind == K_NIN && in_ctl(c, x, y)) {
        kp_ctl = c; kp_buf[0] = '\0'; kp_msg = "";
        printf("keypad open %s\n", c->title);
        kp_fresh = 1;
        draw_keypad();
    }
}

static int controls_modal(void) { return kp_ctl != NULL; }

static const Screen SCREEN_CONTROLS = {
    .tab = "CONTROLS", .setup = controls_setup, .statics = controls_statics, .dynamic = controls_dynamic,
    .tick = controls_tick, .down = controls_down, .up = controls_up, .modal = controls_modal,
};
