/* page_trend.h - the trend page of batch.c. The numbers are columns of COLS. */
static HkTrend tr = {
    .x = 24, .y = 76, .w = 976, .h = 396, .lo = 0, .hi = 100, .divs = 5, .margin = 84,
    .pen = { { 0, C_TEXT }, { 1, C_S400, 1 } }, .npen = 2, .bit = { 2, 3 }, .nbit = 2, .span_s = 60,
};
static const struct { int s; const char *name; } SPAN[] = { { 60, "1 นาที" }, { 600, "10 นาที" }, { 3600, "1 ชั่วโมง" }, { 28800, "8 ชั่วโมง" }, { 86400, "24 ชั่วโมง" } };
#define NSPAN 5
static const Box LIVE = { 850, 482, 150, 50 };
static Box SPANB[NSPAN];

static void trend_static(void)
{
    for (int i = 0; i < NSPAN; i++) SPANB[i] = (Box){ 24 + i * 152, 482, 144, 50 };
}

static void trend_tick(int force)
{
    static int sh;
    trend_draw(&tr, force);
    int back = !trend_is_live(&tr) || tr.cursor, k = tr.span_s * 4 + back * 2 + 1;
    for (int i = 0; i < NSPAN; i++) if (held == &SPANB[i]) k = -k - i;
    if (held == &LIVE) k = -k - 9;
    if (!force && k == sh) return;
    sh = k;
    for (int i = 0; i < NSPAN; i++) button(&SPANB[i], SPAN[i].name, 1, SPAN[i].s == tr.span_s);
    button(&LIVE, "ไปปัจจุบัน", back, back);
}

static void trend_page_down(int x, int y)
{
    if (trend_down(&tr, x, y)) return;
    for (int i = 0; i < NSPAN; i++) if (in(&SPANB[i], x, y)) held = &SPANB[i];
    if (in(&LIVE, x, y)) held = &LIVE;
}

static void trend_page_up(int x, int y)
{
    trend_up(&tr, x, y);
    if (!held || !in(held, x, y)) return;
    if (held == &LIVE) trend_live(&tr); else trend_span(&tr, SPAN[held - SPANB].s);
}
