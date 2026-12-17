/*
 * hk_mqtt.h - an MQTT 3.1.1 client: connect, publish, subscribe, last will. Plain TCP (port
 * 1883); no TLS yet, so a password crosses the network readable.
 *
 * One HkMqtt is used by ONE thread, which may wait here for seconds: never the UI thread.
 * hk_gateway.h runs that thread; an app normally uses that and not this file.
 */
#ifndef HK_MQTT_H
#define HK_MQTT_H
#include "hk_base.h"
#include <netdb.h>

#define MQ_BUF 16384               /* the largest packet, in and out; a larger message coming in is passed over */
#define MQ_WAIT_MS 5000            /* for the connection, and for each answer of the broker */

typedef struct {
    char host[96], client[64], user[64], pass[96], will[128];      /* will: topic that gets "offline" */
    int port, keepalive;           /* keepalive in s */
} HkMqttConf;

typedef struct HkMqtt HkMqtt;
struct HkMqtt {
    int fd;                        /* -1 = not connected */
    char why[96];                  /* what ended the last connection, or kept it from opening */
    long long asked_at, ping_at;   /* the last ping; the one that has no answer yet, or 0 */
    int keepalive, id, acked;      /* acked: the id of the last PUBACK */
    int have, skip;                /* bytes in in[]; bytes still to come of a message that is too large */
    uint8_t in[MQ_BUF], out[MQ_BUF];
    void (*message)(HkMqtt *m, const char *topic, char *payload, int len, int retained);
};

HK void mq_close(HkMqtt *m, const char *why)
{
    if (why) snprintf(m->why, sizeof m->why, "%s", why);
    if (m->fd >= 0) close(m->fd);
    m->fd = -1;
}

HK int mq_wait(int fd, int events, long long until)
{
    for (;;) {
        long long left = until - now_ms();
        struct pollfd p = { fd, (short)events, 0 };
        int r = poll(&p, 1, left > 0 ? (int)left : 0);
        if (r > 0) return 1;
        if (r == 0 || errno != EINTR) return 0;
    }
}

HK int mq_send(HkMqtt *m, int n)
{
    long long until = now_ms() + MQ_WAIT_MS;
    for (int at = 0; at < n; ) {
        ssize_t k = send(m->fd, m->out + at, (size_t)(n - at), MSG_NOSIGNAL);
        if (k > 0) { at += (int)k; continue; }
        if (k < 0 && errno == EINTR) continue;
        if (k < 0 && errno == EAGAIN && mq_wait(m->fd, POLLOUT, until)) continue;
        mq_close(m, k < 0 && errno != EAGAIN ? strerror(errno) : "the broker stopped reading");
        return -1;
    }
    return 0;
}

/* Packets are built from the front of out[] with room for the longest header; mq_pack() puts
 * the header in and returns the packet's length, or -1 if it does not fit. */
HK int mq_str(HkMqtt *m, int at, const char *s, int n)
{
    if (at < 0 || at + 2 + n > MQ_BUF - 8) return -1;
    m->out[at] = (uint8_t)(n >> 8); m->out[at + 1] = (uint8_t)n;
    memcpy(m->out + at + 2, s, (size_t)n);
    return at + 2 + n;
}
HK int mq_pack(HkMqtt *m, int type, int end)
{
    if (end < 5) return -1;
    int n = end - 5, k = 0;
    uint8_t h[5] = { (uint8_t)type };
    for (int v = n; k < 4; ) { h[++k] = (uint8_t)(v % 128 | (v > 127 ? 128 : 0)); v /= 128; if (!v) break; }
    memmove(m->out + k + 1, m->out + 5, (size_t)n);
    memcpy(m->out, h, (size_t)k + 1);
    return k + 1 + n;
}

/* Reads what has come in, for at most ms. Returns the type of the last packet handled (2 CONNACK,
 * 3 a message, 4 PUBACK, 9 SUBACK, 13 PINGRESP), 0 = nothing, -1 = the connection is gone. */
HK int mq_read(HkMqtt *m, int ms)
{
    if (m->fd < 0) return -1;
    if (!mq_wait(m->fd, POLLIN, now_ms() + ms)) return 0;
    ssize_t k = recv(m->fd, m->in + m->have, sizeof m->in - (size_t)m->have, 0);
    if (k < 0 && (errno == EAGAIN || errno == EINTR)) return 0;
    if (k <= 0) { mq_close(m, k == 0 ? "the broker closed the connection" : strerror(errno)); return -1; }
    m->have += (int)k;
    if (m->skip) {
        int n = m->skip < m->have ? m->skip : m->have;
        m->skip -= n; m->have -= n;
        memmove(m->in, m->in + n, (size_t)m->have);
    }
    int type = 0;
    for (;;) {
        int len = 0, h = 1, mul = 1;
        while (h < 5 && h < m->have) { len += (m->in[h] & 127) * mul; mul *= 128; if (!(m->in[h++] & 128)) { h = -h; break; } }
        if (h > 0) { if (h >= 5) { mq_close(m, "a bad packet from the broker"); return -1; } break; }    /* header not complete */
        h = -h;
        if (h + len >= MQ_BUF) {
            printf("mqtt: a message of %d bytes is too large and was passed over\n", len);
            m->skip = h + len - m->have;
            m->have = 0;
            break;
        }
        if (h + len > m->have) break;
        uint8_t *p = m->in + h;
        int t = m->in[0] >> 4, qos = m->in[0] >> 1 & 3;
        type = t;
        if (t == 2) {
            static const char *const NO[] = { "", "this MQTT version is refused", "the client id is refused", "the broker is unavailable",
                                              "wrong username or password", "not authorised" };
            int rc = len >= 2 ? p[1] : 255;
            if (rc) { mq_close(m, rc < 6 ? NO[rc] : "the broker refused the connection"); return -1; }
        } else if (t == 3 && len >= 2) {
            int tl = p[0] << 8 | p[1], at = 2 + tl + (qos ? 2 : 0);
            if (at > len) { mq_close(m, "a bad packet from the broker"); return -1; }
            int id = qos ? p[2 + tl] << 8 | p[3 + tl] : 0;
            char topic[256], *body = (char *)p + at, *end = (char *)p + len, keep = *end;
            snprintf(topic, sizeof topic, "%.*s", tl, (char *)p + 2);
            *end = 0;                                  /* there is room: h + len < MQ_BUF */
            m->message(m, topic, body, len - at, m->in[0] & 1);
            *end = keep;
            if (m->fd < 0) return -1;
            if (qos == 1) { m->out[0] = 0x40; m->out[1] = 2; m->out[2] = (uint8_t)(id >> 8); m->out[3] = (uint8_t)id; if (mq_send(m, 4) < 0) return -1; }
        } else if (t == 4 && len >= 2) m->acked = p[0] << 8 | p[1];
        else if (t == 9 && len >= 3 && p[2] == 0x80) printf("mqtt: the broker refused a subscription\n");
        else if (t == 13) m->ping_at = 0;
        m->have -= h + len;
        memmove(m->in, m->in + h + len, (size_t)m->have);
    }
    return type;
}

/* 0 = connected. -1 = not; the reason is in m->why. May take some 10 s (name, connection, answer). */
HK int mq_open(HkMqtt *m, const HkMqttConf *c)
{
    char port[8];
    struct addrinfo hint = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM }, *ai = NULL;
    mq_close(m, NULL);
    m->have = m->skip = 0; m->ping_at = 0; m->acked = 0; m->asked_at = now_ms();
    m->keepalive = c->keepalive;
    snprintf(port, sizeof port, "%d", c->port);
    if (getaddrinfo(c->host, port, &hint, &ai) != 0 || !ai) { mq_close(m, "the broker's name was not found (DNS)"); return -1; }
    m->fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    int one = 1, user_ms = 10000, e = 0;
    socklen_t el = sizeof e;
    int r = m->fd < 0 ? -1 : connect(m->fd, ai->ai_addr, ai->ai_addrlen);
    if (r < 0 && m->fd >= 0 && errno == EINPROGRESS) {
        if (!mq_wait(m->fd, POLLOUT, now_ms() + MQ_WAIT_MS)) errno = ETIMEDOUT;
        else { getsockopt(m->fd, SOL_SOCKET, SO_ERROR, &e, &el); errno = e; r = e ? -1 : 0; }
    }
    freeaddrinfo(ai);
    if (r < 0) { mq_close(m, strerror(errno)); return -1; }
    setsockopt(m->fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    setsockopt(m->fd, IPPROTO_TCP, 18 /* TCP_USER_TIMEOUT */, &user_ms, sizeof user_ms);   /* a dead line shows within 10 s */

    int flags = 2, at = mq_str(m, 5, "MQTT", 4);                   /* 2 = clean session: no old commands after a cut */
    if (c->will[0]) flags |= 4 | 32;                               /* last will, retained */
    if (c->user[0]) flags |= 128 | (c->pass[0] ? 64 : 0);
    m->out[at++] = 4; m->out[at++] = (uint8_t)flags;
    m->out[at++] = (uint8_t)(c->keepalive >> 8); m->out[at++] = (uint8_t)c->keepalive;
    at = mq_str(m, at, c->client, (int)strlen(c->client));
    if (c->will[0]) { at = mq_str(m, at, c->will, (int)strlen(c->will)); at = mq_str(m, at, "offline", 7); }
    if (c->user[0]) { at = mq_str(m, at, c->user, (int)strlen(c->user)); if (c->pass[0]) at = mq_str(m, at, c->pass, (int)strlen(c->pass)); }
    if (mq_send(m, mq_pack(m, 0x10, at)) < 0) return -1;
    for (long long until = now_ms() + MQ_WAIT_MS; now_ms() < until; ) {
        int t = mq_read(m, 200);
        if (t < 0) return -1;
        if (t == 2) return 0;
    }
    mq_close(m, "no answer from the broker");
    return -1;
}

/* Returns the packet id for qos 1 (compare with m->acked), 0 for qos 0, -1 = failed. */
HK int mq_publish(HkMqtt *m, const char *topic, const char *body, int len, int qos, int retain)
{
    if (m->fd < 0) return -1;
    int at = mq_str(m, 5, topic, (int)strlen(topic)), id = 0;
    if (at < 0 || at + 2 + len > MQ_BUF - 8) return -1;
    if (qos) { m->id = id = m->id % 65535 + 1; m->out[at++] = (uint8_t)(id >> 8); m->out[at++] = (uint8_t)id; }
    memcpy(m->out + at, body, (size_t)len);
    return mq_send(m, mq_pack(m, 0x30 | (qos ? 2 : 0) | (retain ? 1 : 0), at + len)) < 0 ? -1 : id;
}

HK int mq_subscribe(HkMqtt *m, const char *topic, int qos)
{
    if (m->fd < 0) return -1;
    m->id = m->id % 65535 + 1;
    m->out[5] = (uint8_t)(m->id >> 8); m->out[6] = (uint8_t)m->id;
    int at = mq_str(m, 7, topic, (int)strlen(topic));
    if (at < 0) return -1;
    m->out[at++] = (uint8_t)qos;
    return mq_send(m, mq_pack(m, 0x82, at));
}

/* Says goodbye: "offline" on the last-will topic, which the broker does not send by itself after
 * a proper goodbye, then closes. */
HK void mq_bye(HkMqtt *m, const char *will)
{
    if (m->fd >= 0 && will[0]) mq_publish(m, will, "offline", 7, 0, 1);
    if (m->fd >= 0) { m->out[0] = 0xE0; m->out[1] = 0; mq_send(m, 2); }
    mq_close(m, NULL);
}

/* Call often. Asks the broker for a sign of life twice per keepalive, also while messages go out
 * (sending alone proves nothing), and gives up on one that does not answer. */
HK void mq_keepalive(HkMqtt *m)
{
    long long t = now_ms();
    if (m->fd < 0) return;
    if (m->ping_at && t - m->ping_at > MQ_WAIT_MS) { mq_close(m, "the broker does not answer"); return; }
    if (!m->ping_at && t - m->asked_at > m->keepalive * 500LL) {
        m->asked_at = t;
        m->out[0] = 0xC0; m->out[1] = 0;
        if (mq_send(m, 2) == 0) m->ping_at = t;
    }
}

/* Does a topic match a subscription with + and # in it? */
HK int mq_match(const char *f, const char *t)
{
    if ((*f == '#' || *f == '+') && *t == '$') return 0;
    for (; *f; f++) {
        if (*f == '#') return 1;
        if (*f == '+') { while (*t && *t != '/') t++; continue; }
        if (*f != *t) return !*t && !strcmp(f, "/#");
        t++;
    }
    return !*t;
}

#endif
