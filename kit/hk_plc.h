/*
 * hk_plc.h - a Modbus master for a PLC on RS232/RS485 (RTU) or Ethernet (TCP), with a local
 * copy of the addresses the screen shows.
 *
 *   The UI thread reads the copy (get_bit, get_word) and queues writes (put_value). A comm
 *   thread polls the blocks the app asked for (plc_watch) and sends each write the moment it
 *   is queued. Nothing on the UI thread ever waits for the PLC.
 *
 *   A write is for now or never: one that could not be sent within 2 s of the tap is dropped,
 *   so a START pressed during a cut does not start the machine when the link comes back. The
 *   one exception is letting go of a push-and-hold button (hold_bit): its 0 is sent until the
 *   PLC has confirmed it.
 *
 * Addresses are Samkoon PLC terms, X / Y / M bits and D words, mapped onto Modbus protocol
 * addresses counted from 0 (the SamSoar2022 Modbus map):
 *
 *     X  FC02          address  0 + n      (X is numbered in octal on the PLC: X10 = n 8)
 *     Y  FC01 / FC05   address  10000 + n  (octal too)
 *     M  FC01 / FC05   address  30000 + n
 *     D  FC03 / FC06   address  40000 + n
 *
 * Another PLC brand needs another plc_base() (one function). Without a PLC (--local) every
 * write lands in the local copy, so a screen can be built at a desk.
 */
#ifndef HK_PLC_H
#define HK_PLC_H
#include "hk_base.h"

#ifndef PLC_POLL_MS
#define PLC_POLL_MS 100          /* one read cycle of every watched block */
#endif
#define PLC_TIMEOUT_MS 300       /* answer timeout, serial */
#define PLC_TCP_TIMEOUT_MS 500   /* answer timeout, TCP: the FAs PLC answered within 150 ms */
#define PLC_WRITE_TRIES 3        /* a write whose answer is lost is sent again (FC05/FC06 are idempotent) */
#define PLC_WRITE_AGE_MS 2000    /* no try starts later than this after the tap; a connect may add 1 s */
#define PLC_BEAT_MS 500          /* the heartbeat register changes this often (plc_heartbeat) */
#define PLC_UI_QUIET_MS 2000     /* no heartbeat once the app's main loop has been silent this long */
#define PLC_MAXHOLD 32           /* push-and-hold addresses (hold_bit, plc_momentary) */
#define PLC_NBITS 8192           /* M and D held locally: M0-M8191, D0-D8191 */
#define PLC_MAXBLK 16            /* blocks of plc_watch() */
#define PLC_MAXEXTRA 16          /* and of plc_watch_extra(): the MQTT gateway's */
#define PLC_HIST 294             /* reply-time history: 29 s at 100 ms */

typedef struct { char area; int n; } Addr;                 /* 'X' 'Y' 'M' bits, 'D' 16-bit word */
typedef struct { char area; int start, cnt; } HkBlock;     /* one read: cnt bits or words from start */
typedef struct { unsigned long tx, ok, err; int fail_run; char last[64]; } HkStats;

/* ---- configuration (plc_option sets these from the command line) */
HK int  plc_local = 1, plc_sim = 0, plc_rs485 = 0;
HK const char *plc_port;
HK char plc_host[64];            /* non-empty = Modbus TCP */
HK int  plc_tcp_port = 502, plc_baud = 9600, plc_station = 1;
HK char plc_parity = 'N';

/* ---- the local copy */
HK pthread_mutex_t plc_mx = PTHREAD_MUTEX_INITIALIZER;
HK uint8_t  plc_X[128], plc_Y[128], plc_M[PLC_NBITS];
HK uint8_t  plc_okX[128], plc_okY[128], plc_okM[PLC_NBITS], plc_okD[PLC_NBITS];  /* 1 = last read succeeded */
HK uint16_t plc_D[PLC_NBITS];
HK HkStats  plc_st;

HK uint8_t *plc_bit_slot(char a, int n, uint8_t **ok)
{
    switch (a) {
    case 'X': if (n >= 0 && n < 128) { *ok = &plc_okX[n]; return &plc_X[n]; } break;
    case 'Y': if (n >= 0 && n < 128) { *ok = &plc_okY[n]; return &plc_Y[n]; } break;
    case 'M': if (n >= 0 && n < PLC_NBITS) { *ok = &plc_okM[n]; return &plc_M[n]; } break;
    }
    return NULL;
}

/* A bit (or bit 0 of a D word). Returns 1 when the value is known: read from the PLC by the
 * last poll, or local mode. */
HK int get_bit(Addr a, int *v)
{
    uint8_t *ok, *p;
    int good = 0;
    pthread_mutex_lock(&plc_mx);
    if (a.area == 'D') {
        if (a.n >= 0 && a.n < PLC_NBITS) { *v = plc_D[a.n] & 1; good = plc_local || plc_okD[a.n]; }
    } else if ((p = plc_bit_slot(a.area, a.n, &ok))) {
        *v = *p; good = plc_local || *ok;
    }
    pthread_mutex_unlock(&plc_mx);
    return good;
}

HK int get_word(int n, int *v, int is_signed)
{
    int good = 0;
    pthread_mutex_lock(&plc_mx);
    if (n >= 0 && n < PLC_NBITS) {
        *v = is_signed ? (int)(int16_t)plc_D[n] : (int)plc_D[n];
        good = plc_local || plc_okD[n];
    }
    pthread_mutex_unlock(&plc_mx);
    return good;
}

/* Two registers as one 32-bit value, the low word in D n (the Samkoon PLC's order), both from the
 * same read. */
HK int get_dword(int n, uint32_t *v)
{
    int good = 0;
    pthread_mutex_lock(&plc_mx);
    if (n >= 0 && n + 1 < PLC_NBITS) {
        *v = plc_D[n] | (uint32_t)plc_D[n + 1] << 16;
        good = plc_local || (plc_okD[n] && plc_okD[n + 1]);
    }
    pthread_mutex_unlock(&plc_mx);
    return good;
}

/* ---- writes: UI thread -> comm thread */
typedef struct { Addr a; int v; long long at; } HkWrite;
HK HkWrite plc_wq[32];
HK int plc_wq_head, plc_wq_tail, plc_cv_ok;
HK pthread_cond_t plc_cv;

HK void put_value(Addr a, int v)          /* also used by hold_bit() */
{
    pthread_mutex_lock(&plc_mx);
    if (plc_local) {
        uint8_t *ok, *p;
        if (a.area == 'D' && a.n >= 0 && a.n < PLC_NBITS) plc_D[a.n] = (uint16_t)v;
        else if ((p = plc_bit_slot(a.area, a.n, &ok))) *p = v ? 1 : 0;
        snprintf(plc_st.last, sizeof plc_st.last, "SET %c%d = %d (LOCAL)", a.area, a.n, v);
    } else if ((plc_wq_head + 1) % 32 != plc_wq_tail) {
        plc_wq[plc_wq_head] = (HkWrite){ a, v, now_ms() };
        plc_wq_head = (plc_wq_head + 1) % 32;
        if (plc_cv_ok) pthread_cond_signal(&plc_cv);
    } else {
        snprintf(plc_st.last, sizeof plc_st.last, "WRITE QUEUE FULL");
    }
    pthread_mutex_unlock(&plc_mx);
    printf("write %c%d = %d%s\n", a.area, a.n, v, plc_local ? " (local)" : " (queued)");
}

HK int plc_wq_room(void)                   /* how many more writes the queue takes now */
{
    pthread_mutex_lock(&plc_mx);
    int n = 31 - (plc_wq_head - plc_wq_tail + 32) % 32;
    pthread_mutex_unlock(&plc_mx);
    return n;
}

/* Push-and-hold buttons. The finger going down is an ordinary write of 1. Letting go is a debt:
 * the 0 is sent after the writes queued before it, and again after every reconnect, until the
 * PLC confirms it. Only the debt is kept, never the 1: after a cut the button must be pressed
 * again. While the link is down the PLC still holds its 1; only the PLC's own program can turn
 * it off then: plc_heartbeat() gives that program something to watch. */
typedef struct { Addr a; int owed; unsigned seq; long long at; int tries; } HkHold;
HK HkHold plc_hold[PLC_MAXHOLD];
HK int plc_nhold, plc_owed_new;            /* plc_owed_new = wake the comm thread now */

HK HkHold *plc_hold_slot(Addr a)           /* call with plc_mx held; NULL = table full */
{
    for (int i = 0; i < plc_nhold; i++)
        if (plc_hold[i].a.area == a.area && plc_hold[i].a.n == a.n) return &plc_hold[i];
    if (plc_nhold >= PLC_MAXHOLD) return NULL;
    plc_hold[plc_nhold] = (HkHold){ .a = a };
    return &plc_hold[plc_nhold++];
}

HK int plc_owe_zero(Addr a)
{
    pthread_mutex_lock(&plc_mx);
    HkHold *h = plc_hold_slot(a);
    if (h) {
        h->owed = 1; h->seq++; h->at = now_ms(); h->tries = 0;
        plc_owed_new = 1;
        if (plc_cv_ok) pthread_cond_signal(&plc_cv);
    }
    pthread_mutex_unlock(&plc_mx);
    return h ? 0 : -1;
}

/* A push-and-hold button: hold_bit(a, 1) in touch.down, hold_bit(a, 0) in touch.up, wherever
 * the finger is by then. */
HK void hold_bit(Addr a, int on)
{
    if (plc_local) { put_value(a, on); return; }
    if (!on) {
        if (plc_owe_zero(a) == 0) { printf("write %c%d = 0 (let go)\n", a.area, a.n); return; }
        printf("%s: more than %d push-and-hold addresses\n", hk_name, PLC_MAXHOLD);
    } else {
        pthread_mutex_lock(&plc_mx);
        HkHold *h = plc_hold_slot(a);
        if (h) h->owed = 0;                         /* pressed again: the coming release settles it */
        pthread_mutex_unlock(&plc_mx);
    }
    put_value(a, on);
}

/* In setup(), for addresses that only push-and-hold buttons of this program write: each gets a
 * 0 at the first contact with the PLC. That settles a button which was down when the program
 * was killed or the HMI lost its power. */
HK void plc_momentary(const Addr *a, int n)
{
    for (int i = 0; i < n; i++)
        if (plc_owe_zero(a[i]) < 0) printf("%s: more than %d push-and-hold addresses\n", hk_name, PLC_MAXHOLD);
}

/* In setup(): a D register that this program counts up every 500 ms (1 to 9999, then 1 again)
 * while the link is up AND the app's main loop runs. The PLC's program turns its push-and-hold
 * bits off when the register stops changing: the one thing that works while the link is down
 * (the rungs are in docs/modbus.md). The address must be free in the PLC's program. */
HK int plc_beat_reg = -1;
HK volatile long long plc_ui_at;           /* when the main loop last came round; hk_main() sets it */
HK void plc_heartbeat(int d) { plc_beat_reg = d; }

/* ---- a longer exchange that nothing may come between, e.g. a recipe (hk_recipe.h): fn runs once
 * on the comm thread, between two polls, and uses mb_write(), mb_write_words() and mb_read(). It
 * must end by itself within a few seconds: nothing else is read meanwhile. -1 = one is already
 * waiting, or there is no PLC (--local). */
typedef void (*HkPlcTask)(int fd);
HK HkPlcTask plc_task;

HK int plc_run(HkPlcTask fn)
{
    int r = -1;
    pthread_mutex_lock(&plc_mx);
    if (!plc_local && !plc_task) {
        plc_task = fn; r = 0;
        if (plc_cv_ok) pthread_cond_signal(&plc_cv);
    }
    pthread_mutex_unlock(&plc_mx);
    return r;
}

HK int plc_pop_write(HkWrite *w)
{
    int got = 0;
    pthread_mutex_lock(&plc_mx);
    if (plc_wq_tail != plc_wq_head) { *w = plc_wq[plc_wq_tail]; plc_wq_tail = (plc_wq_tail + 1) % 32; got = 1; }
    pthread_mutex_unlock(&plc_mx);
    return got;
}

/* ---- what to poll */
HK HkBlock plc_blk[PLC_MAXBLK], plc_xblk[PLC_MAXEXTRA];
HK int plc_nblk, plc_nxblk;

HK int plc_set_blocks(HkBlock *list, int *cnt, int most, const HkBlock *b, int n)
{
    if (n < 0 || n > most) { fprintf(stderr, "%s: plc_watch: at most %d blocks\n", hk_name, most); return -1; }
    for (int i = 0; i < n; i++) {
        int lim = b[i].area == 'X' || b[i].area == 'Y' ? 128 : PLC_NBITS;
        int max = b[i].area == 'D' ? 125 : 2000;                 /* Modbus limits per request */
        if (!strchr("XYMD", b[i].area) || b[i].area == 0 || b[i].start < 0 || b[i].cnt < 1 ||
            b[i].cnt > max || b[i].start + b[i].cnt > lim) {
            fprintf(stderr, "%s: plc_watch: bad block %c%d x%d\n", hk_name, b[i].area ? b[i].area : '?', b[i].start, b[i].cnt);
            return -1;
        }
    }
    pthread_mutex_lock(&plc_mx);
    memcpy(list, b, sizeof *b * (size_t)n);
    *cnt = n;
    pthread_mutex_unlock(&plc_mx);
    return 0;
}

/* Replace the polled blocks (any time; the next cycle uses them). -1 if a block is invalid. */
HK int plc_watch(const HkBlock *b, int n) { return plc_set_blocks(plc_blk, &plc_nblk, PLC_MAXBLK, b, n); }

/* A second list beside it, so that the gateway's addresses and the screen's do not replace each
 * other (hk_gateway.h). */
HK int plc_watch_extra(const HkBlock *b, int n) { return plc_set_blocks(plc_xblk, &plc_nxblk, PLC_MAXEXTRA, b, n); }

/* Both lists, into blk[PLC_MAXBLK + PLC_MAXEXTRA]. Call with plc_mx held. */
HK int plc_all_blocks(HkBlock *blk)
{
    memcpy(blk, plc_blk, sizeof *blk * (size_t)plc_nblk);
    memcpy(blk + plc_nblk, plc_xblk, sizeof *blk * (size_t)plc_nxblk);
    return plc_nblk + plc_nxblk;
}

/* ================================================================ Modbus RTU */

HK uint16_t crc16(const uint8_t *p, int n)
{
    uint16_t c = 0xFFFF;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++) c = (c & 1) ? (uint16_t)((c >> 1) ^ 0xA001) : (uint16_t)(c >> 1);
    }
    return c;
}

HK speed_t plc_speed(int b)
{
    switch (b) {
    case 4800: return B4800;     case 9600: return B9600;     case 19200: return B19200;
    case 38400: return B38400;   case 57600: return B57600;   case 115200: return B115200;
    }
    return 0;
}

HK int ser_open(const char *dev, int b, char par)
{
    speed_t sp = plc_speed(b);
    if (!sp) { fprintf(stderr, "%s: unsupported baud %d\n", hk_name, b); return -1; }
    int fd = open(dev, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) { perror(dev); return -1; }
    struct termios t;
    memset(&t, 0, sizeof t);
    t.c_cflag = CS8 | CLOCAL | CREAD;
    if (par == 'E') t.c_cflag |= PARENB;
    if (par == 'O') t.c_cflag |= PARENB | PARODD;
    t.c_cc[VMIN] = 0;
    t.c_cc[VTIME] = 0;
    cfsetispeed(&t, sp);
    cfsetospeed(&t, sp);
    if (tcsetattr(fd, TCSANOW, &t) < 0) { perror("tcsetattr"); close(fd); return -1; }
    tcflush(fd, TCIOFLUSH);
    if (plc_rs485) {
        struct serial_rs485 r;
        memset(&r, 0, sizeof r);
        r.flags = SER_RS485_ENABLED | SER_RS485_RTS_ON_SEND;
        if (ioctl(fd, TIOCSRS485, &r) < 0)
            fprintf(stderr, "%s: %s: RS485 mode refused (%s)\n", hk_name, dev, strerror(errno));
    }
    return fd;
}

#define MB_TIMEOUT  -1
#define MB_SHORT    -2
#define MB_CRC      -3
#define MB_BADREPLY -4
#define MB_NOLINK   -5      /* TCP: not sent, the reconnect is waiting out its one second */
#define MB_DOWN     -6      /* TCP: the PLC did not take the connection */
#define MB_EXC(c)   (-100 - (c))

/* ================================================================ Modbus TCP: the same PDU
 * behind a 7-byte MBAP header, no CRC */
HK int mb_tcp_fd = -1;
HK uint16_t mb_tcp_tid;
HK long long mb_tcp_retry_at;

/* After a drop the next exchange reconnects at once: the one-second wait in mb_tcp_connect()
 * is for a PLC that refuses or does not answer the connect, not for one lost reply. */
HK void mb_tcp_drop(const char *why)
{
    if (mb_tcp_fd < 0) return;
    /* Discard what the PLC has not acknowledged. With a plain close the kernel goes on sending
     * it for some seconds: a write given up on here then still arrived after a 1.5 s cut. */
    struct linger discard = { 1, 0 };
    setsockopt(mb_tcp_fd, SOL_SOCKET, SO_LINGER, &discard, sizeof discard);
    close(mb_tcp_fd);
    mb_tcp_fd = -1;
    mb_tcp_retry_at = 0;
    printf("[up %.1f s] modbus tcp: closed (%s)\n", now_ms() / 1000.0, why);
}

/* The socket; -1 if this attempt failed, -2 if no attempt was made (within a second of the
 * last one). */
HK int mb_tcp_connect(void)
{
    if (mb_tcp_fd >= 0) return mb_tcp_fd;
    if (now_ms() < mb_tcp_retry_at) return -2;
    mb_tcp_retry_at = now_ms() + 1000;               /* at most one attempt a second */
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)plc_tcp_port);
    if (inet_pton(AF_INET, plc_host, &sa.sin_addr) != 1) return -1;
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    int one = 1, err = 0;
    socklen_t len = sizeof err;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) < 0 && errno != EINPROGRESS) err = errno;
    else {
        struct pollfd p = { fd, POLLOUT, 0 };
        if (poll(&p, 1, 1000) != 1) err = ETIMEDOUT;
        else if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0) err = errno;
    }
    static int fails;                                /* failed connects since the last success */
    if (err) {
        if (++fails == 1 || fails % 60 == 0)         /* the log lives in RAM: not one line a second */
            printf("[up %.1f s] modbus tcp: connect failed (%s), attempt %d\n",
                   now_ms() / 1000.0, strerror(err), fails);
        close(fd);
        return -1;
    }
    mb_tcp_fd = fd;
    printf("[up %.1f s] modbus tcp: connected to %s:%d", now_ms() / 1000.0, plc_host, plc_tcp_port);
    if (fails) printf(" after %d failed attempt%s", fails, fails == 1 ? "" : "s");
    printf("\n");
    fails = 0;
    return fd;
}

/* Read exactly n bytes before the deadline: n, fewer on timeout, -1 if the peer closed. */
HK int mb_read_full(int fd, uint8_t *b, int n, long long deadline)
{
    int got = 0;
    while (got < n) {
        int left = (int)(deadline - now_ms());
        if (left <= 0) break;
        struct pollfd p = { fd, POLLIN, 0 };
        if (poll(&p, 1, left) <= 0) break;
        ssize_t r = read(fd, b + got, (size_t)(n - got));
        if (r == 0) return -1;
        if (r < 0) { if (errno == EAGAIN || errno == EINTR) continue; return -1; }
        got += (int)r;
    }
    return got;
}

/* req = unit ID + PDU (n bytes). The reply is laid out like an RTU frame (unit, PDU, two
 * unused CRC bytes) so the callers need not know which transport answered. */
HK int mb_tcp_xfer(const uint8_t *req, int n, uint8_t *rsp, int want, int tmo)
{
    int fd = mb_tcp_connect();
    if (fd == -2) return MB_NOLINK;
    if (fd < 0) return MB_DOWN;
    uint8_t q[270], h[7];
    uint16_t tid = ++mb_tcp_tid;
    q[0] = (uint8_t)(tid >> 8); q[1] = (uint8_t)tid;        /* transaction ID */
    q[2] = 0; q[3] = 0;                                     /* protocol ID: Modbus */
    q[4] = (uint8_t)(n >> 8); q[5] = (uint8_t)n;            /* length: unit ID + PDU */
    memcpy(q + 6, req, (size_t)n);
    if (write(fd, q, (size_t)(6 + n)) != 6 + n) { mb_tcp_drop("write failed"); return MB_TIMEOUT; }
    long long sent = now_ms(), dl = sent + tmo;
    int g = mb_read_full(fd, h, 7, dl);
    if (g != 7) { mb_tcp_drop(g < 0 ? "closed by the PLC" : "timeout"); return g > 0 ? MB_SHORT : MB_TIMEOUT; }
    long long took = now_ms() - sent;
    if (took > 150) printf("modbus tcp: slow reply, %lld ms (FC%02d)\n", took, req[1]);
    int len = h[4] << 8 | h[5];
    if (h[2] || h[3] || (h[0] << 8 | h[1]) != tid || len < 3 || len > want - 2) {
        mb_tcp_drop("bad header");
        return MB_BADREPLY;
    }
    rsp[0] = h[6];
    g = mb_read_full(fd, rsp + 1, len - 1, dl);
    if (g != len - 1) { mb_tcp_drop("short reply"); return MB_SHORT; }
    if (rsp[0] != req[0]) return MB_BADREPLY;
    if (rsp[1] == (req[1] | 0x80)) return MB_EXC(rsp[2]);
    if (rsp[1] != req[1] || len + 2 != want) return MB_BADREPLY;
    return want;
}

/* Send req (n bytes; the CRC is appended here, so req needs n + 2 bytes of room) and read a
 * reply of `want` bytes including the CRC. The reply length, or a negative MB_* code. */
HK int mb_xfer(int fd, uint8_t *req, int n, uint8_t *rsp, int want, int tmo)
{
    if (plc_host[0]) return mb_tcp_xfer(req, n, rsp, want, tmo > PLC_TCP_TIMEOUT_MS ? tmo : PLC_TCP_TIMEOUT_MS);
    uint16_t c = crc16(req, n);
    req[n] = (uint8_t)(c & 0xFF);
    req[n + 1] = (uint8_t)(c >> 8);
    tcflush(fd, TCIFLUSH);
    if (write(fd, req, (size_t)n + 2) != n + 2) return MB_BADREPLY;
    tcdrain(fd);

    int got = 0;
    long long deadline = now_ms() + tmo;
    while (got < want) {
        int left = (int)(deadline - now_ms());
        if (got) left = 40;                          /* gap inside a frame */
        if (left <= 0) break;
        struct pollfd p = { fd, POLLIN, 0 };
        if (poll(&p, 1, left) <= 0) break;
        ssize_t r = read(fd, rsp + got, (size_t)(want - got));
        if (r > 0) got += (int)r;
        if (got >= 5 && (rsp[1] & 0x80)) break;     /* an exception reply is 5 bytes */
    }
    if (got == 0) return MB_TIMEOUT;
    if (got >= 5 && rsp[0] == req[0] && rsp[1] == (req[1] | 0x80)) {
        if (crc16(rsp, 3) != (uint16_t)(rsp[3] | rsp[4] << 8)) return MB_CRC;
        return MB_EXC(rsp[2]);
    }
    if (got < want) return MB_SHORT;
    if (crc16(rsp, want - 2) != (uint16_t)(rsp[want - 2] | rsp[want - 1] << 8)) return MB_CRC;
    if (rsp[0] != req[0] || rsp[1] != req[1]) return MB_BADREPLY;
    return got;
}

HK const char *mb_err(int e)
{
    static char s[24];
    switch (e) {
    case MB_TIMEOUT: case MB_DOWN: return "NO ANSWER";
    case MB_SHORT: return "SHORT REPLY";
    case MB_CRC: return "CRC ERROR";
    case MB_BADREPLY: return "BAD REPLY";
    case MB_NOLINK: return "NO LINK";
    }
    if (e <= -100) { snprintf(s, sizeof s, "EXCEPTION %d", -100 - e); return s; }
    return "OK";
}

/* The Samkoon PLC map. Another brand: change these four numbers. */
HK int plc_base(char area)
{
    return area == 'Y' ? 10000 : area == 'M' ? 30000 : area == 'D' ? 40000 : 0;
}

/* Count an exchange. One skipped while the TCP reconnect waits (MB_NOLINK) is not an exchange
 * and not an error, but it keeps the failure run going, so the link still reads NO ANSWER.
 * A connection the PLC did not take (MB_DOWN) settles it at once. An exception reply (a wrong
 * address, say) is an error, but the PLC did answer: it ends the run.
 * While the link reads NO ANSWER no value may look live, so every watched address becomes
 * unknown together. Waiting for each block's own read to fail took a second per block. */
#define PLC_DOWN_RUN 3           /* failures in a row that mean NO ANSWER */
HK void plc_count(int r)
{
    pthread_mutex_lock(&plc_mx);
    if (r == MB_NOLINK) plc_st.fail_run++;
    else {
        plc_st.tx++;
        if (r > 0) { plc_st.ok++; plc_st.fail_run = 0; } else { plc_st.err++; plc_st.fail_run = r <= MB_EXC(0) ? 0 : plc_st.fail_run + 1; }
        if (r == MB_DOWN && plc_st.fail_run < PLC_DOWN_RUN) plc_st.fail_run = PLC_DOWN_RUN;
    }
    if (plc_st.fail_run >= PLC_DOWN_RUN) {
        HkBlock blk[PLC_MAXBLK + PLC_MAXEXTRA];
        int nb = plc_all_blocks(blk);
        for (int b = 0; b < nb; b++)
            for (int n = blk[b].start; n < blk[b].start + blk[b].cnt; n++) {
                uint8_t *ok;
                if (blk[b].area == 'D') { if (n >= 0 && n < PLC_NBITS) plc_okD[n] = 0; }
                else if (plc_bit_slot(blk[b].area, n, &ok)) *ok = 0;
            }
    }
    pthread_mutex_unlock(&plc_mx);
}

/* Reply time per poll cycle (the slowest read of the cycle, ms; -1 = a read failed). */
HK short plc_hbuf[PLC_HIST];
HK int plc_hn, plc_hhead;
HK unsigned plc_hseq;

HK void plc_hist_push(int ms)
{
    pthread_mutex_lock(&plc_mx);
    plc_hbuf[plc_hhead] = (short)(ms > 9999 ? 9999 : ms);
    plc_hhead = (plc_hhead + 1) % PLC_HIST;
    if (plc_hn < PLC_HIST) plc_hn++;
    plc_hseq++;
    pthread_mutex_unlock(&plc_mx);
}

/* Copy the history, oldest first, into h[PLC_HIST]; returns the count. *seq changes with
 * every cycle, so a screen can redraw only when it moved. */
HK int plc_hist(short *h, unsigned *seq)
{
    pthread_mutex_lock(&plc_mx);
    int n = plc_hn;
    for (int i = 0; i < n; i++) h[i] = plc_hbuf[(plc_hhead - n + i + PLC_HIST) % PLC_HIST];
    if (seq) *seq = plc_hseq;
    pthread_mutex_unlock(&plc_mx);
    return n;
}

HK void plc_stats(HkStats *s)
{
    pthread_mutex_lock(&plc_mx);
    *s = plc_st;
    pthread_mutex_unlock(&plc_mx);
}

/* Read `cnt` bits or words of one area into the copy. */
HK int mb_read(int fd, char area, int start, int cnt)
{
    uint8_t q[8], r[256];
    int fc = area == 'X' ? 2 : area == 'D' ? 3 : 1;
    int addr = plc_base(area) + start;
    q[0] = (uint8_t)plc_station; q[1] = (uint8_t)fc;
    q[2] = (uint8_t)(addr >> 8); q[3] = (uint8_t)addr;
    q[4] = (uint8_t)(cnt >> 8); q[5] = (uint8_t)cnt;
    int want = fc == 3 ? 5 + 2 * cnt : 5 + (cnt + 7) / 8;
    int e = mb_xfer(fd, q, 6, r, want, PLC_TIMEOUT_MS);
    if (e > 0 && r[2] != want - 5) e = MB_BADREPLY;
    plc_count(e);
    pthread_mutex_lock(&plc_mx);
    for (int i = 0; i < cnt; i++) {
        int n = start + i;
        if (area == 'D') {
            if (n >= PLC_NBITS) break;
            if (e > 0) plc_D[n] = (uint16_t)(r[3 + 2 * i] << 8 | r[4 + 2 * i]);
            plc_okD[n] = e > 0;
        } else {
            uint8_t *ok, *p = plc_bit_slot(area, n, &ok);
            if (!p) continue;
            if (e > 0) *p = (r[3 + i / 8] >> (i % 8)) & 1;
            *ok = e > 0;
        }
    }
    pthread_mutex_unlock(&plc_mx);
    return e;
}

HK int mb_write(int fd, HkWrite w, int quiet)     /* quiet: log only a success */
{
    uint8_t q[8], r[16];
    int addr = plc_base(w.a.area) + w.a.n;
    int fc = w.a.area == 'D' ? 6 : 5;
    int val = fc == 5 ? (w.v ? 0xFF00 : 0x0000) : (w.v & 0xFFFF);
    q[0] = (uint8_t)plc_station; q[1] = (uint8_t)fc;
    q[2] = (uint8_t)(addr >> 8); q[3] = (uint8_t)addr;
    q[4] = (uint8_t)(val >> 8); q[5] = (uint8_t)val;
    int e = mb_xfer(fd, q, 6, r, 8, PLC_TIMEOUT_MS);
    plc_count(e);
    if (e == MB_NOLINK) return e;                    /* not sent: nothing to report yet */
    pthread_mutex_lock(&plc_mx);
    snprintf(plc_st.last, sizeof plc_st.last, "WRITE %c%d = %d %s", w.a.area, w.a.n, w.v, e > 0 ? "OK" : mb_err(e));
    pthread_mutex_unlock(&plc_mx);
    if (!quiet || e > 0 || e <= MB_EXC(0)) printf("modbus FC%02d addr %d = %d -> %s\n", fc, addr, w.v, e > 0 ? "ok" : mb_err(e));
    return e;
}

/* Write cnt D words from D start on in one request (FC16), so the PLC takes them together. */
#define MB_MAXWORDS 120
HK int mb_write_words(int fd, int start, int cnt, const uint16_t *v)
{
    uint8_t q[7 + 2 * MB_MAXWORDS + 2], r[16];
    int addr = plc_base('D') + start;
    if (cnt < 1 || cnt > MB_MAXWORDS) return MB_BADREPLY;
    q[0] = (uint8_t)plc_station; q[1] = 16;
    q[2] = (uint8_t)(addr >> 8); q[3] = (uint8_t)addr;
    q[4] = 0; q[5] = (uint8_t)cnt; q[6] = (uint8_t)(2 * cnt);
    for (int i = 0; i < cnt; i++) { q[7 + 2 * i] = (uint8_t)(v[i] >> 8); q[8 + 2 * i] = (uint8_t)v[i]; }
    int e = mb_xfer(fd, q, 7 + 2 * cnt, r, 8, PLC_TIMEOUT_MS + 2 * cnt);
    if (e > 0 && memcmp(q + 2, r + 2, 4) != 0) e = MB_BADREPLY;
    plc_count(e);
    if (e != MB_NOLINK) printf("modbus FC16 addr %d, %d words -> %s\n", addr, cnt, e > 0 ? "ok" : mb_err(e));
    return e;
}

/* The zeros owed by push-and-hold buttons. What fails stays owed; the first one the PLC does
 * not answer ends the round, and the next round starts after it. */
HK void plc_send_owed(int fd)
{
    static int from;
    for (int k = 0, i = from; k < PLC_MAXHOLD; k++, i = (i + 1) % PLC_MAXHOLD) {
        pthread_mutex_lock(&plc_mx);
        plc_owed_new = 0;
        HkHold h = plc_hold[i];
        int due = i < plc_nhold && h.owed && plc_wq_head == plc_wq_tail;   /* its 1 may still be queued */
        pthread_mutex_unlock(&plc_mx);
        if (!due) continue;
        int e = mb_write(fd, (HkWrite){ h.a, 0, h.at }, h.tries > 0);
        if (e == MB_NOLINK) return;
        pthread_mutex_lock(&plc_mx);
        HkHold *p = &plc_hold[i];
        if (p->seq == h.seq) {                       /* not let go again meanwhile */
            p->tries++;
            if (e > 0 || e <= MB_EXC(0)) p->owed = 0;                /* the PLC answered */
        }
        pthread_mutex_unlock(&plc_mx);
        if (e <= 0 && e > MB_EXC(0)) { from = (i + 1) % PLC_MAXHOLD; return; }
        if (e > 0 && h.tries) printf("%c%d: the 0 arrived %.1f s after it was due\n", h.a.area, h.a.n, (now_ms() - h.at) / 1000.0);
    }
}

HK void plc_send_writes(int fd)
{
    HkWrite w;
    while (plc_pop_write(&w)) {
        for (int t = 0; t < PLC_WRITE_TRIES; ) {
            long long age = now_ms() - w.at;
            if (age > PLC_WRITE_AGE_MS) {
                pthread_mutex_lock(&plc_mx);
                snprintf(plc_st.last, sizeof plc_st.last, "WRITE %c%d = %d NOT SENT", w.a.area, w.a.n, w.v);
                pthread_mutex_unlock(&plc_mx);
                printf("write %c%d = %d dropped, %.1f s old\n", w.a.area, w.a.n, w.v, age / 1000.0);
                break;
            }
            int e = mb_write(fd, w, 0);
            if (e > 0 || e <= MB_EXC(0)) break;      /* the PLC answered */
            if (e != MB_NOLINK) { t++; continue; }
            long long wait = mb_tcp_retry_at - now_ms();     /* not sent: wait for the next connect */
            if (wait > 0) usleep((useconds_t)(wait * 1000)); /* attempt, which does not use a try */
        }
    }
    plc_send_owed(fd);
}

/* Not a queued write: a late count is worthless, so it is sent once and never repeated, and it
 * says nothing in the log. */
HK void plc_send_beat(int fd)
{
    static long long last;
    static int n, told;
    uint8_t q[8], r[16];
    long long t = now_ms();
    if (plc_beat_reg < 0 || t - last < PLC_BEAT_MS || t - plc_ui_at > PLC_UI_QUIET_MS) return;
    last = t;
    n = n % 9999 + 1;
    int addr = plc_base('D') + plc_beat_reg;
    q[0] = (uint8_t)plc_station; q[1] = 6;
    q[2] = (uint8_t)(addr >> 8); q[3] = (uint8_t)addr;
    q[4] = (uint8_t)(n >> 8);    q[5] = (uint8_t)n;
    int e = mb_xfer(fd, q, 6, r, 8, PLC_TIMEOUT_MS);
    plc_count(e);
    if (e <= MB_EXC(0) && !told) { told = 1; printf("heartbeat D%d: %s\n", plc_beat_reg, mb_err(e)); }
}

/* Writes first, then every watched block; then wait out the period, or less if a write is
 * queued meanwhile (it goes out at once, and the read after it shows the PLC's answer). */
HK void *plc_comm_thread(void *arg)
{
    int fd = *(int *)arg;
    for (;;) {
        HkBlock blk[PLC_MAXBLK + PLC_MAXEXTRA];
        pthread_mutex_lock(&plc_mx);
        int nb = plc_all_blocks(blk);
        pthread_mutex_unlock(&plc_mx);

        long long t0 = now_ms(), worst = 0;
        int failed = 0;
        plc_send_writes(fd);
        pthread_mutex_lock(&plc_mx);
        HkPlcTask task = plc_task;
        pthread_mutex_unlock(&plc_mx);
        if (task) {
            task(fd);
            pthread_mutex_lock(&plc_mx);
            plc_task = NULL;
            pthread_mutex_unlock(&plc_mx);
        }
        plc_send_beat(fd);
        for (int b = 0; b < nb; b++) {
            long long t1 = now_ms();
            if (mb_read(fd, blk[b].area, blk[b].start, blk[b].cnt) <= 0) failed = 1;
            else if (now_ms() - t1 > worst) worst = now_ms() - t1;
            plc_send_writes(fd);                         /* a tap never waits for the whole cycle */
        }
        if (nb) plc_hist_push(failed ? -1 : (int)worst);

        long long until = t0 + PLC_POLL_MS;
        pthread_mutex_lock(&plc_mx);
        while (plc_wq_tail == plc_wq_head && !plc_owed_new && !plc_task) {
            long long left = until - now_ms();
            if (left <= 0) break;
            struct timespec ts;
            clock_gettime(CLOCK_MONOTONIC, &ts);
            ts.tv_sec += left / 1000;
            ts.tv_nsec += (left % 1000) * 1000000L;
            if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
            pthread_cond_timedwait(&plc_cv, &plc_mx, &ts);
        }
        pthread_mutex_unlock(&plc_mx);
    }
    return NULL;
}

/* ================================================================ simulated PLC (--sim-plc)
 * A Modbus RTU slave on a pseudo-terminal, with its own memory, so a value on the screen has
 * really crossed a serial link: tests the whole path with no PLC on the bench. */
HK uint8_t sim_X[128], sim_Y[128], sim_M[PLC_NBITS];
HK uint16_t sim_D[PLC_NBITS];

HK void sim_default_logic(void) { sim_Y[0] = sim_M[100]; }   /* the PLC program: Y0 = M100 */

/* The simulated PLC's program, run after every request and every second. Point it at your
 * own function before plc_start() to mimic your PLC's ladder. */
HK void (*plc_sim_logic)(void) = sim_default_logic;

HK uint8_t *sim_bit(int fc, int addr)
{
    if (fc == 2) return addr >= 0 && addr < 128 ? &sim_X[addr] : NULL;
    if (addr >= 10000 && addr < 10128) return &sim_Y[addr - 10000];
    if (addr >= 30000 && addr < 30000 + PLC_NBITS) return &sim_M[addr - 30000];
    return NULL;
}

HK uint16_t *sim_reg(int addr) { return addr >= 40000 && addr < 40000 + PLC_NBITS ? &sim_D[addr - 40000] : NULL; }

HK int sim_answer(const uint8_t *q, uint8_t *r)
{
    int fc = q[1], addr = q[2] << 8 | q[3], val = q[4] << 8 | q[5], len = 0, exc = 0;
    r[0] = q[0];
    r[1] = (uint8_t)fc;
    switch (fc) {
    case 1: case 2:
        if (val < 1 || val > 2000) { exc = 3; break; }
        for (int i = 0; i < val && !exc; i++) if (!sim_bit(fc, addr + i)) exc = 2;
        if (exc) break;
        r[2] = (uint8_t)((val + 7) / 8);
        memset(r + 3, 0, r[2]);
        for (int i = 0; i < val; i++)
            if (*sim_bit(fc, addr + i)) r[3 + i / 8] |= (uint8_t)(1 << (i % 8));
        len = 3 + r[2];
        break;
    case 3:
        if (val < 1 || val > 125) { exc = 3; break; }
        for (int i = 0; i < val && !exc; i++) if (!sim_reg(addr + i)) exc = 2;
        if (exc) break;
        r[2] = (uint8_t)(2 * val);
        for (int i = 0; i < val; i++) {
            uint16_t v = *sim_reg(addr + i);
            r[3 + 2 * i] = (uint8_t)(v >> 8);
            r[4 + 2 * i] = (uint8_t)v;
        }
        len = 3 + r[2];
        break;
    case 5: {
        uint8_t *b = sim_bit(1, addr);               /* Y or M; X is read-only */
        if (!b) { exc = 2; break; }
        if (val != 0xFF00 && val != 0) { exc = 3; break; }
        *b = val == 0xFF00;
        memcpy(r, q, 6); len = 6;
        break;
    }
    case 6: {
        uint16_t *p = sim_reg(addr);
        if (!p) { exc = 2; break; }
        *p = (uint16_t)val;
        memcpy(r, q, 6); len = 6;
        break;
    }
    case 16:
        if (val < 1 || val > 123 || q[6] != 2 * val) { exc = 3; break; }
        for (int i = 0; i < val && !exc; i++) if (!sim_reg(addr + i)) exc = 2;
        if (exc) break;
        for (int i = 0; i < val; i++) *sim_reg(addr + i) = (uint16_t)(q[7 + 2 * i] << 8 | q[8 + 2 * i]);
        memcpy(r, q, 6); len = 6;
        break;
    default:
        exc = 1;
    }
    if (exc) { r[1] = (uint8_t)(fc | 0x80); r[2] = (uint8_t)exc; len = 3; }
    plc_sim_logic();
    uint16_t c = crc16(r, len);
    r[len] = (uint8_t)c;
    r[len + 1] = (uint8_t)(c >> 8);
    return len + 2;
}

HK void *sim_thread(void *arg)
{
    int fd = *(int *)arg, got = 0;
    uint8_t q[256], r[300];
    for (;;) {
        struct pollfd p = { fd, POLLIN, 0 };
        int pr = poll(&p, 1, got ? 5 : 1000);
        if (pr < 0) { if (errno == EINTR) continue; break; }
        if (pr == 0) { got = 0; plc_sim_logic(); continue; }      /* a silent gap ends a frame */
        if (p.revents & (POLLHUP | POLLERR)) { usleep(20000); continue; }   /* master side not open yet */
        ssize_t n = read(fd, q + got, sizeof q - (size_t)got);
        if (n <= 0) { usleep(10000); continue; }
        got += (int)n;
        while (got >= 8) {
            int need = (q[1] == 15 || q[1] == 16) ? 9 + q[6] : 8;
            if (need > (int)sizeof q) { got = 0; break; }
            if (got < need) break;
            if (q[0] == plc_station && crc16(q, need) == 0) {    /* CRC over frame + CRC = 0 */
                int rl = sim_answer(q, r);
                if (write(fd, r, (size_t)rl) != rl) perror("sim write");
            }
            memmove(q, q + need, (size_t)(got - need));
            got -= need;
        }
    }
    return NULL;
}

/* ================================================================ setup */

#define PLC_USAGE \
    "  --local                no PLC: writes land in local memory (the default)\n" \
    "  --tcp IP[:PORT]        Modbus TCP (port 502 unless given)\n" \
    "  --port DEV             Modbus RTU on a serial port, e.g. /dev/ttyS1\n" \
    "  --baud N  --parity N|E|O  --station N  --rs485\n" \
    "  --sim-plc              a simulated PLC behind a pseudo-terminal (tests the RTU path)\n"

/* Parse one PLC option at argv[*i]: 1 = taken (and *i moved past its value), 0 = not a PLC
 * option, -1 = a PLC option with a bad or missing value. */
HK int plc_option(int argc, char **argv, int *i)
{
    const char *a = argv[*i], *v = *i + 1 < argc ? argv[*i + 1] : NULL;
    if (!strcmp(a, "--local")) { plc_local = 1; plc_sim = 0; plc_host[0] = 0; plc_port = NULL; return 1; }
    if (!strcmp(a, "--sim-plc")) { plc_sim = 1; plc_local = 0; return 1; }
    if (!strcmp(a, "--rs485")) { plc_rs485 = 1; return 1; }
    int takes = !strcmp(a, "--tcp") || !strcmp(a, "--port") || !strcmp(a, "--baud") ||
                !strcmp(a, "--parity") || !strcmp(a, "--station");
    if (!takes) return 0;
    if (!v) return -1;
    (*i)++;
    if (!strcmp(a, "--tcp")) {
        snprintf(plc_host, sizeof plc_host, "%s", v);
        char *colon = strchr(plc_host, ':');
        if (colon) { *colon = '\0'; plc_tcp_port = atoi(colon + 1); }
        struct in_addr ia;
        if (inet_pton(AF_INET, plc_host, &ia) != 1 || plc_tcp_port < 1 || plc_tcp_port > 65535) return -1;
        plc_local = 0;
    } else if (!strcmp(a, "--port")) { plc_port = v; plc_local = 0; }
    else if (!strcmp(a, "--baud")) { plc_baud = atoi(v); if (!plc_speed(plc_baud)) return -1; }
    else if (!strcmp(a, "--parity")) { plc_parity = v[0]; if (!strchr("NEO", plc_parity) || !v[0]) return -1; }
    else { plc_station = atoi(v); if (plc_station < 1 || plc_station > 247) return -1; }
    return 1;
}

/* Where the data comes from, and the link state: lvl 2 online, 1 connecting, 0 no answer,
 * -1 no PLC (local). brief = the short form for a header ("192.168.1.200:2000"). */
HK void plc_link(char *addr, size_t n, int brief, const char **state, int *lvl)
{
    if (plc_local) { snprintf(addr, n, brief ? "LOCAL" : "LOCAL MEMORY"); *state = "NO PLC"; *lvl = -1; return; }
    pthread_mutex_lock(&plc_mx);
    int fails = plc_st.fail_run;
    unsigned long ok = plc_st.ok;
    pthread_mutex_unlock(&plc_mx);
    *lvl = fails >= PLC_DOWN_RUN ? 0 : ok ? 2 : 1;
    *state = *lvl == 0 ? "NO ANSWER" : *lvl == 2 ? "ONLINE" : "CONNECTING";
    if (plc_host[0]) {
        if (brief) snprintf(addr, n, "%s:%d", plc_host, plc_tcp_port);
        else snprintf(addr, n, "MODBUS TCP %s:%d UNIT %d", plc_host, plc_tcp_port, plc_station);
        return;
    }
    const char *dev = plc_sim ? "SIM PLC" : plc_port && strrchr(plc_port, '/') ? strrchr(plc_port, '/') + 1 : plc_port;
    if (brief) snprintf(addr, n, "%s %d", dev, plc_baud);
    else snprintf(addr, n, "%s %d 8%c1 ST %d", dev, plc_baud, plc_parity, plc_station);
}

/* Start the link (threads). Call once, after plc_option() and plc_watch(). */
HK int plc_start(void)
{
    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&plc_cv, &ca);
    pthread_mutex_lock(&plc_mx);
    plc_cv_ok = 1;
    pthread_mutex_unlock(&plc_mx);

    if (plc_sim) {
        static int mfd;
        mfd = posix_openpt(O_RDWR | O_NOCTTY);
        if (mfd < 0 || grantpt(mfd) < 0 || unlockpt(mfd) < 0 || !ptsname(mfd)) { perror("pty"); return -1; }
        plc_port = strdup(ptsname(mfd));
        pthread_t st;
        if (pthread_create(&st, NULL, sim_thread, &mfd) != 0) { perror("pthread_create"); return -1; }
        printf("%s: simulated PLC (station %d) behind %s\n", hk_name, plc_station, plc_port);
    }
    static int fd = -1;
    if (plc_local) { printf("%s: local memory, no PLC\n", hk_name); return 0; }
    if (!plc_host[0]) {
        if (!plc_port) { fprintf(stderr, "%s: no PLC port\n", hk_name); return -1; }
        if ((fd = ser_open(plc_port, plc_baud, plc_parity)) < 0) return -1;
    }
    pthread_t th;
    if (pthread_create(&th, NULL, plc_comm_thread, &fd) != 0) { perror("pthread_create"); return -1; }
    char where[96];
    const char *state;
    int lvl;
    plc_link(where, sizeof where, 0, &state, &lvl);
    printf("%s: PLC on %s, poll %d ms\n", hk_name, where, PLC_POLL_MS);
    return 0;
}

/* Ask every serial port, at the usual settings, for D0 (read-only). 0 if anything answered. */
HK int plc_probe(void)
{
    const char *ports[] = { "/dev/ttyS1", "/dev/ttyS2", "/dev/ttyS3", "/dev/ttyUSB0" };
    const int bauds[] = { 9600, 19200, 38400, 115200 };
    const char pars[] = { 'N', 'E' };
    int found = 0;
    plc_host[0] = 0;                                     /* serial only */
    printf("probe: Modbus RTU FC03 station %d, read D0 (address %d); read-only\n", plc_station, plc_base('D'));
    for (unsigned p = 0; p < sizeof ports / sizeof ports[0]; p++) {
        if (access(ports[p], F_OK) != 0) continue;
        int fd = open(ports[p], O_RDWR | O_NOCTTY | O_NONBLOCK);
        if (fd >= 0) {
            /* Every 4.9 serial port answers TIOCGRS485; only a driver with RS485 support
             * accepts TIOCSRS485. Write back what was read: no change. */
            struct serial_rs485 rs;
            memset(&rs, 0, sizeof rs);
            if (ioctl(fd, TIOCGRS485, &rs) == 0) {
                int set = ioctl(fd, TIOCSRS485, &rs);
                printf("%s: RS485 flags 0x%x, kernel RS485 mode %s\n", ports[p], rs.flags,
                       set == 0 ? "available" : strerror(errno));
            } else {
                printf("%s: TIOCGRS485 failed (%s)\n", ports[p], strerror(errno));
            }
            close(fd);
        }
        for (unsigned b = 0; b < sizeof bauds / sizeof bauds[0]; b++)
            for (unsigned q = 0; q < sizeof pars; q++) {
                int sfd = ser_open(ports[p], bauds[b], pars[q]);
                if (sfd < 0) continue;
                int a = plc_base('D');
                uint8_t req[8] = { (uint8_t)plc_station, 3, (uint8_t)(a >> 8), (uint8_t)a, 0, 1 }, rsp[16];
                int e = mb_xfer(sfd, req, 6, rsp, 7, PLC_TIMEOUT_MS);
                if (e > 0) {
                    printf("  %s %6d 8%c1: ANSWER, D0 = %d\n", ports[p], bauds[b], pars[q], (int16_t)(rsp[3] << 8 | rsp[4]));
                    found++;
                } else {
                    printf("  %s %6d 8%c1: %s\n", ports[p], bauds[b], pars[q], mb_err(e));
                }
                close(sfd);
            }
    }
    printf("probe: %d answer(s)\n", found);
    return found ? 0 : 3;
}

#endif
