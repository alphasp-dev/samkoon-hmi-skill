/*
 * screen_process.h - PROCESS: a fill line drawn with the process widgets. The PLC holds the
 * commands and the pump's feedback; the HMI simulates the hydraulics (labelled SIMULATED).
 *
 *   M100  pump command (tap PUMP: alternate)       Y0    pump running (the PLC: Y0 = M100)
 *   M101  inlet valve XV-101 (tap VALVE: alternate)
 *   D100  flow set point, 0.1 L/min (the -10 / +10 keys; 0 - 1500)
 *
 * Flow into the tank = the set point while the pump runs AND the valve is open, eased over
 * about a second. The tank (100 L) drains through its outlet at 60 L/min x sqrt(level), so
 * the level settles where outflow equals inflow: 30 L/min holds it at 25 %, 60 L/min fills it.
 */

static const HkPump P101 = { 190, 400, 34 };
static const HkValve XV101 = { 360, 400, 26 };
static const HkTank TK101 = { 500, 160, 120, 310 };
static HkGauge FT101 = { .cx = 858, .cy = 262, .r = 120, .min = 0, .max = 150, .majors = 6, .minors = 5,
                         .hi = 120, .unit = "L/MIN", .dec = 1 };
static const HkPipe PIPE_IN[] = {
    { 2, { 40, 156 }, { 400, 400 } },                                   /* inlet to the pump */
    { 2, { 224, 334 }, { 400, 400 } },                                  /* pump to the valve */
    { 5, { 386, 470, 470, 560, 560 }, { 400, 400, 124, 124, 160 } },    /* valve to the tank top */
};
#define NPIPE_IN ((int)(sizeof PIPE_IN / sizeof PIPE_IN[0]))
static const HkPipe PIPE_OUT = { 3, { 560, 560, 690 }, { 470, 508, 508 } };

#define PB_PUMP_X 40
#define PB_VALVE_X 206
#define PB_Y 452
#define PB_W 150
#define PB_H 72
#define SP_DN_X 732
#define SP_UP_X 864
#define SP_Y 436
#define SP_W 120
#define SP_H 76

#define TANK_L 100.0             /* litres */
#define OUT_FULL 60.0            /* L/min through the outlet with the tank full */

static double pr_flow, pr_out, pr_level, pr_angle, pr_ph_in, pr_ph_out;
static long long pr_t;
static int pr_press = -1;        /* 0 pump, 1 valve, 2 minus, 3 plus */
static int sp_next = -1;         /* a set point just written, until the poll reads it back */
static long long sp_at;

/* What was drawn last, so a frame redraws only what changed. */
static int sh_valve = -2, sh_run = -2, sh_level = -1, sh_flow_in, sh_flow_out, sh_btn[4] = { -1, -1, -1, -1 };
static char sh_lvl[16], sh_io[48], sh_sp[24];

typedef struct { int run, run_ok, cmd, cmd_ok, open, open_ok, sp, sp_ok; } ProcIn;

static void proc_read(ProcIn *s)
{
    s->run_ok = get_bit(A('Y', 0), &s->run);
    s->cmd_ok = get_bit(A('M', 100), &s->cmd);
    s->open_ok = get_bit(A('M', 101), &s->open);
    s->sp_ok = get_word(100, &s->sp, 1);
}

static void process_statics(void)
{
    card(24, 92, 676, 438, 14);
    card(716, 92, 284, 438, 14);
    text(40, 106, "TK-101 LEVEL", 2, C_TEXT);
    text(40, 196, "จำลองในจอ HMI:", 2, C_S400);
    text(40, 218, "ถัง 100 ลิตร ไหลออก 60 ลิตร/นาที", 2, C_S400);
    text_c(P101.cx, 344, "P-101", 2, C_S400);
    text_c(XV101.cx, 326, "XV-101", 2, C_S400);
    text(732, 106, "FT-101 FLOW", 2, C_TEXT);
    text_r(984, 106, "ค่าจำลอง", 2, C_S400);
    text(732, 402, "SETPOINT D100", 2, C_S400);
    pipe_static(PIPE_IN, NPIPE_IN);
    pipe_static(&PIPE_OUT, 1);
    pump_static(&P101);
    valve_static(&XV101);
    tank_static(&TK101);
    gauge_static(&FT101);
}

static void process_dynamic(int force)
{
    ProcIn s;
    proc_read(&s);
    int valid = s.run_ok && s.open_ok && s.sp_ok, run = s.run_ok && s.run, open = s.open_ok && s.open;
    char t[96];

    if (force || open != sh_valve) { valve_draw(&XV101, open); sh_valve = open; }
    if (force || run != sh_run || run) { pump_draw(&P101, pr_angle, run); sh_run = run; }

    int fin = pr_flow > 0.2, fout = pr_out > 0.2;
    if (force || fin || sh_flow_in) {
        for (int i = 0; i < NPIPE_IN; i++) pipe_flow(&PIPE_IN[i], pr_ph_in, fin);
        sh_flow_in = fin;
    }
    if (force || fout || sh_flow_out) { pipe_flow(&PIPE_OUT, pr_ph_out, fout); sh_flow_out = fout; }

    int lp = (int)(pr_level / TANK_L * (TK101.h - 8) + 0.5);
    if (force || lp != sh_level) { tank_draw(&TK101, pr_level / TANK_L, 1); sh_level = lp; }

    gauge_draw(&FT101, pr_flow, valid, s.sp_ok ? s.sp / 10.0 : NAN, force);

    snprintf(t, sizeof t, "%.1f", pr_level);
    if (force || strcmp(t, sh_lvl)) {
        snprintf(sh_lvl, sizeof sh_lvl, "%s", t);
        restore_bg(40, 128, 300, 52);
        seg_text(&SEG_BIG, 220, 130, t, 4, C_TEXT, 50);
        text(232, 162, "%", 2, C_S400);
        present(40, 128, 300, 52);
    }
    snprintf(t, sizeof t, "IN %.1f  OUT %.1f L/MIN", pr_flow, pr_out);
    if (force || strcmp(t, sh_io)) {
        snprintf(sh_io, sizeof sh_io, "%s", t);
        restore_bg(40, 244, 400, 16);
        text(40, 246, t, 2, pr_flow > 0.2 ? C_T300 : C_S500);
        present(40, 244, 400, 16);
    }
    if (s.sp_ok) snprintf(t, sizeof t, "%.1f", s.sp / 10.0); else snprintf(t, sizeof t, "----");
    if (force || strcmp(t, sh_sp)) {
        snprintf(sh_sp, sizeof sh_sp, "%s", t);
        restore_bg(900, 400, 86, 18);
        text_r(984, 402, t, 2, C_TEXT);
        present(900, 400, 86, 18);
    }

    int bs[4] = { (s.cmd_ok << 2) | ((s.cmd_ok && s.cmd) << 1) | (pr_press == 0),
                  (s.open_ok << 2) | ((s.open_ok && s.open) << 1) | (pr_press == 1),
                  (s.sp_ok << 1) | (pr_press == 2), (s.sp_ok << 1) | (pr_press == 3) };
    if (force || bs[0] != sh_btn[0]) bit_button(PB_PUMP_X, PB_Y, PB_W, PB_H, "PUMP", "M100", s.cmd_ok && s.cmd, pr_press == 0, s.cmd_ok);
    if (force || bs[1] != sh_btn[1]) bit_button(PB_VALVE_X, PB_Y, PB_W, PB_H, "VALVE", "M101", s.open_ok && s.open, pr_press == 1, s.open_ok);
    if (force || bs[2] != sh_btn[2]) key_button(SP_DN_X, SP_Y, SP_W, SP_H, "-10", pr_press == 2, s.sp_ok);
    if (force || bs[3] != sh_btn[3]) key_button(SP_UP_X, SP_Y, SP_W, SP_H, "+10", pr_press == 3, s.sp_ok);
    memcpy(sh_btn, bs, sizeof bs);
}

/* Step the simulation to now. It also runs while another tab is shown (the shell calls
 * process_background), so the tank keeps filling behind the CONTROLS screen. 1 = moving. */
static int process_step(void)
{
    long long t = now_ms();
    double dt = pr_t ? (t - pr_t) / 1000.0 : 0;
    if (dt > 0.5) dt = 0.5;
    pr_t = t;
    ProcIn s;
    proc_read(&s);
    int run = s.run_ok && s.run, open = s.open_ok && s.open;
    double target = run && open && s.sp_ok ? clampd(s.sp / 10.0, 0, 150) : 0;
    pr_flow += (target - pr_flow) * (1 - exp(-dt / 0.6));
    if (fabs(pr_flow - target) < 0.05) pr_flow = target;
    pr_out = OUT_FULL * sqrt(pr_level / TANK_L);
    pr_level = clampd(pr_level + (pr_flow - pr_out) / 60.0 * dt, 0, TANK_L);
    if (run) pr_angle += dt * 2 * M_PI * 1.5;        /* 1.5 turns a second, only while Y0 says it runs */
    pr_ph_in += pr_flow * 1.4 * dt;                  /* dash speed in proportion to the flow */
    pr_ph_out += pr_out * 1.4 * dt;
    return run || pr_flow > 0.05 || pr_out > 0.05 || pr_flow != target;
}

static void process_background(void) { process_step(); }

static int process_tick(void)
{
    int moving = process_step();
    process_dynamic(0);
    return moving ? 33 : 100;
}

static void process_down(int x, int y)
{
    ProcIn s;
    proc_read(&s);
    pr_press = -1;
    if (hit(x, y, PB_PUMP_X, PB_Y, PB_W, PB_H)) {
        pr_press = 0;
        put_value(A('M', 100), s.cmd_ok ? !s.cmd : 1);
    } else if (hit(x, y, PB_VALVE_X, PB_Y, PB_W, PB_H)) {
        pr_press = 1;
        put_value(A('M', 101), s.open_ok ? !s.open : 1);
    } else if (s.sp_ok && (hit(x, y, SP_DN_X, SP_Y, SP_W, SP_H) || hit(x, y, SP_UP_X, SP_Y, SP_W, SP_H))) {
        int up = hit(x, y, SP_UP_X, SP_Y, SP_W, SP_H);
        pr_press = up ? 3 : 2;
        int base = sp_next >= 0 && now_ms() - sp_at < 600 ? sp_next : s.sp;   /* a second tap before the read-back */
        int v = base + (up ? 100 : -100);
        v = v < 0 ? 0 : v > 1500 ? 1500 : v;
        if (v != base) { put_value(A('D', 100), v); sp_next = v; sp_at = now_ms(); }
    }
    if (pr_press >= 0) process_dynamic(0);
}

static void process_up(int x, int y)
{
    (void)x; (void)y;
    if (pr_press < 0) return;
    pr_press = -1;
    process_dynamic(0);
}

static void process_leave(void) { pr_press = -1; }

static const Screen SCREEN_PROCESS = {
    .tab = "PROCESS", .statics = process_statics, .dynamic = process_dynamic, .tick = process_tick,
    .down = process_down, .up = process_up, .leave = process_leave, .background = process_background,
};
