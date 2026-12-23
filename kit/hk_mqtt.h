/*
 * hk_mqtt.h - an MQTT 3.1.1 client: connect, publish, subscribe, last will. Plain TCP (port
 * 1883), where a password crosses the network readable; or TLS (port 8883) in a program built
 * with HK_TLS defined before hk.h, which checks the broker's certificate and name and encrypts
 * everything (Mbed TLS, kit/third_party/mbedtls).
 *
 * One HkMqtt is used by ONE thread, which may wait here for seconds: never the UI thread.
 * hk_gateway.h runs that thread; an app normally uses that and not this file.
 */
#ifndef HK_MQTT_H
#define HK_MQTT_H
#include "hk_base.h"
#include <netdb.h>

#ifdef HK_TLS
#define MBEDTLS_CONFIG_FILE "hk_mbedtls_config.h"
#include "mbedtls/ssl.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/error.h"
#include "psa/crypto.h"
#include <sys/stat.h>
#endif

#define MQ_BUF 16384               /* the largest packet, in and out; a larger message coming in is passed over */
#define MQ_WAIT_MS 5000            /* for the connection, and for each answer of the broker */
#define MQ_TLS_MS 15000            /* for the TLS handshake */

typedef struct {
    char host[96], client[64], user[64], pass[96], will[128];      /* will: topic that gets "offline" */
    int port, keepalive;           /* keepalive in s */
    int tls;                       /* 1 = TLS (needs HK_TLS) */
    char ca[192];                  /* the CA file to trust (PEM, on the panel); "" = Let's Encrypt's roots */
} HkMqttConf;

#ifdef HK_TLS
typedef struct {
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt ca;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context drbg;
    int on, seeded;                /* on: ssl, conf and ca are set up; seeded: the random numbers are */
    int err;                       /* errno of the last failed send() or recv() */
} HkTls;
#endif

typedef struct HkMqtt HkMqtt;
struct HkMqtt {
    int fd;                        /* -1 = not connected */
    char why[96];                  /* what ended the last connection, or kept it from opening */
    long long asked_at, ping_at;   /* the last ping; the one that has no answer yet, or 0 */
    int keepalive, id, acked;      /* acked: the id of the last PUBACK */
    int have, skip;                /* bytes in in[]; bytes still to come of a message that is too large */
    uint8_t in[MQ_BUF], out[MQ_BUF];
    void (*message)(HkMqtt *m, const char *topic, char *payload, int len, int retained);
#ifdef HK_TLS
    HkTls tls;
#endif
};

HK void mq_close(HkMqtt *m, const char *why)
{
    if (why) snprintf(m->why, sizeof m->why, "%s", why);
#ifdef HK_TLS
    if (m->tls.on) {
        mbedtls_ssl_free(&m->tls.ssl);
        mbedtls_ssl_config_free(&m->tls.conf);
        mbedtls_x509_crt_free(&m->tls.ca);
        m->tls.on = 0;
    }
#endif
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

#ifdef HK_TLS
/* Let's Encrypt's two roots, trusted when gateway.json names no "ca": ISRG Root X1 (RSA 4096, until
 * 2035-06-04) and ISRG Root X2 (ECDSA P-384, until 2040-09-17), as letsencrypt.org/certs/ serves
 * them (2026-12-22). SHA-256 fingerprints, checked against Mozilla's CA list (Git for Windows'
 * ca-bundle.crt) and, for X1, the Windows root store:
 *   X1 96:BC:EC:06:26:49:76:F3:74:60:77:9A:CF:28:C5:A7:CF:E8:A3:C0:AA:E1:1A:8F:FC:EE:05:C0:BD:DF:08:C6
 *   X2 69:72:9B:8E:15:A8:6E:FC:17:7A:57:AF:B7:17:1D:FC:64:AD:D2:8C:2F:CA:8C:F1:50:7E:34:45:3C:CB:14:70 */
static const char MQ_ROOTS[] =
    "-----BEGIN CERTIFICATE-----\n"
    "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\n"
    "-----END CERTIFICATE-----\n"
    "-----BEGIN CERTIFICATE-----\n"
    "MIICGzCCAaGgAwIBAgIQQdKd0XLq7qeAwSxs6S+HUjAKBggqhkjOPQQDAzBPMQsw\n"
    "CQYDVQQGEwJVUzEpMCcGA1UEChMgSW50ZXJuZXQgU2VjdXJpdHkgUmVzZWFyY2gg\n"
    "R3JvdXAxFTATBgNVBAMTDElTUkcgUm9vdCBYMjAeFw0yMDA5MDQwMDAwMDBaFw00\n"
    "MDA5MTcxNjAwMDBaME8xCzAJBgNVBAYTAlVTMSkwJwYDVQQKEyBJbnRlcm5ldCBT\n"
    "ZWN1cml0eSBSZXNlYXJjaCBHcm91cDEVMBMGA1UEAxMMSVNSRyBSb290IFgyMHYw\n"
    "EAYHKoZIzj0CAQYFK4EEACIDYgAEzZvVn4CDCuwJSvMWSj5cz3es3mcFDR0HttwW\n"
    "+1qLFNvicWDEukWVEYmO6gbf9yoWHKS5xcUy4APgHoIYOIvXRdgKam7mAHf7AlF9\n"
    "ItgKbppbd9/w+kHsOdx1ymgHDB/qo0IwQDAOBgNVHQ8BAf8EBAMCAQYwDwYDVR0T\n"
    "AQH/BAUwAwEB/zAdBgNVHQ4EFgQUfEKWrt5LSDv6kviejM9ti6lyN5UwCgYIKoZI\n"
    "zj0EAwMDaAAwZQIwe3lORlCEwkSHRhtFcP9Ymd70/aTSVaYgLXTWNLxBo1BfASdW\n"
    "tL4ndQavEi51mI38AjEAi/V3bNTIZargCyzuFJ0nN6T5U6VR5CmD1/iQMVtCnwr1\n"
    "/q4AaOeMSQ+2b1tbFfLn\n"
    "-----END CERTIFICATE-----\n";

/* The socket under TLS: Mbed TLS calls these, and they never wait. */
HK int mq_tls_tx(void *ctx, const unsigned char *b, size_t n)
{
    HkMqtt *m = ctx;
    ssize_t k = send(m->fd, b, n, MSG_NOSIGNAL);
    if (k >= 0) return (int)k;
    if (errno == EAGAIN || errno == EINTR) return MBEDTLS_ERR_SSL_WANT_WRITE;
    m->tls.err = errno;
    return MBEDTLS_ERR_NET_SEND_FAILED;
}
HK int mq_tls_rx(void *ctx, unsigned char *b, size_t n)
{
    HkMqtt *m = ctx;
    ssize_t k = recv(m->fd, b, n, 0);
    if (k >= 0) return (int)k;                         /* 0 = the broker closed the connection */
    if (errno == EAGAIN || errno == EINTR) return MBEDTLS_ERR_SSL_WANT_READ;
    m->tls.err = errno;
    return MBEDTLS_ERR_NET_RECV_FAILED;
}

/* Ends the connection with the reason for an Mbed TLS error r, in words a person can act on. */
HK void mq_tls_fail(HkMqtt *m, int r, const char *host)
{
    char why[96], e[100];
    uint32_t v = m->tls.on ? mbedtls_ssl_get_verify_result(&m->tls.ssl) : 0;
    time_t now = time(NULL);
    struct tm tm;
    gmtime_r(&now, &tm);
    int year = tm.tm_year + 1900;
    if (r == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED && v && v != (uint32_t)-1) {
        if ((v & (MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE)) && year < 2025)
            snprintf(why, sizeof why, "TLS: the panel's clock says %d: set the date, certificates have dates", year);
        else if (v & MBEDTLS_X509_BADCERT_NOT_TRUSTED)
            snprintf(why, sizeof why, "TLS: the broker's certificate is not from a trusted CA (see \"ca\")");
        else if (v & MBEDTLS_X509_BADCERT_CN_MISMATCH)
            snprintf(why, sizeof why, "TLS: the broker's certificate is not for %.50s", host);
        else if (v & MBEDTLS_X509_BADCERT_EXPIRED)
            snprintf(why, sizeof why, "TLS: the broker's certificate has expired");
        else if (v & MBEDTLS_X509_BADCERT_FUTURE)
            snprintf(why, sizeof why, "TLS: the broker's certificate is not valid yet (panel clock: %d)", year);
        else
            snprintf(why, sizeof why, "TLS: the broker's certificate was refused (0x%x)", (unsigned)v);
        mbedtls_x509_crt_verify_info(e, sizeof e, "", v);                     /* all reasons, for the log */
        for (char *p = e; *p; p++) if (*p == '\n') *p = *(p + 1) ? ';' : 0;
        printf("mqtt: TLS: %s\n", e);
    } else if ((r == MBEDTLS_ERR_SSL_CONN_EOF || ((r == MBEDTLS_ERR_NET_RECV_FAILED || r == MBEDTLS_ERR_NET_SEND_FAILED) && m->tls.err == ECONNRESET))
               && !mbedtls_ssl_is_handshake_over(&m->tls.ssl))
        snprintf(why, sizeof why, "TLS: the broker hung up in the handshake (a port without TLS?)");
    else if (r == MBEDTLS_ERR_SSL_CONN_EOF)                                    /* after the handshake: an ordinary drop */
        snprintf(why, sizeof why, "the broker closed the connection");
    else if (r == MBEDTLS_ERR_NET_RECV_FAILED || r == MBEDTLS_ERR_NET_SEND_FAILED)
        snprintf(why, sizeof why, "%s", strerror(m->tls.err));
    else {
        mbedtls_strerror(r, e, sizeof e);
        snprintf(why, sizeof why, "TLS: %.80s", e);
        printf("mqtt: TLS error -0x%04x: %s\n", (unsigned)-r, e);
    }
    mq_close(m, why);
}

/* A whole file, for the CA: its text and length, or NULL. */
HK char *mq_slurp(const char *path, size_t *len)
{
    char *s = NULL;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    struct stat st;
    if (fd < 0) return NULL;
    if (fstat(fd, &st) == 0 && st.st_size > 0 && st.st_size < 262144 && (s = calloc(1, (size_t)st.st_size + 1))) {
        if (read(fd, s, (size_t)st.st_size) != st.st_size) { free(s); s = NULL; }
        else *len = (size_t)st.st_size;
    }
    close(fd);
    return s;
}

/* The TLS handshake on a connected socket. 0 = done; -1 = not, the reason in m->why. */
HK int mq_tls_open(HkMqtt *m, const HkMqttConf *c)
{
    static int psa;
    HkTls *t = &m->tls;
    int r;
    if (!psa) {
        if (psa_crypto_init() != PSA_SUCCESS) { mq_close(m, "TLS: no random numbers on this panel"); return -1; }
        psa = 1;
    }
    if (!t->seeded) {
        mbedtls_entropy_init(&t->entropy);
        mbedtls_ctr_drbg_init(&t->drbg);
        if (mbedtls_ctr_drbg_seed(&t->drbg, mbedtls_entropy_func, &t->entropy, (const unsigned char *)"hk_mqtt", 7) != 0) {
            mbedtls_ctr_drbg_free(&t->drbg);
            mbedtls_entropy_free(&t->entropy);
            mq_close(m, "TLS: no random numbers on this panel");
            return -1;
        }
        t->seeded = 1;
    }
    mbedtls_x509_crt_init(&t->ca);
    mbedtls_ssl_config_init(&t->conf);
    mbedtls_ssl_init(&t->ssl);
    t->on = 1;
    t->err = 0;

    if (c->ca[0]) {
        size_t len = 0;
        char *pem = mq_slurp(c->ca, &len);
        if (!pem) { mq_close(m, "TLS: the CA file cannot be read"); return -1; }
        r = strstr(pem, "-----BEGIN") ? mbedtls_x509_crt_parse(&t->ca, (const unsigned char *)pem, len + 1)
                                       : mbedtls_x509_crt_parse_der(&t->ca, (const unsigned char *)pem, len);
        free(pem);
        if (r < 0 || !t->ca.version) { mq_close(m, "TLS: the CA file holds no certificate"); return -1; }
    } else if (mbedtls_x509_crt_parse(&t->ca, (const unsigned char *)MQ_ROOTS, sizeof MQ_ROOTS) != 0) {
        mq_close(m, "TLS: the built-in roots do not load");
        return -1;
    }
    if ((r = mbedtls_ssl_config_defaults(&t->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT)) != 0) { mq_tls_fail(m, r, c->host); return -1; }
    mbedtls_ssl_conf_authmode(&t->conf, MBEDTLS_SSL_VERIFY_REQUIRED);        /* the certificate and the name must check out */
    mbedtls_ssl_conf_ca_chain(&t->conf, &t->ca, NULL);
    mbedtls_ssl_conf_rng(&t->conf, mbedtls_ctr_drbg_random, &t->drbg);
    mbedtls_ssl_conf_min_tls_version(&t->conf, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_max_tls_version(&t->conf, MBEDTLS_SSL_VERSION_TLS1_3);
    if ((r = mbedtls_ssl_setup(&t->ssl, &t->conf)) != 0 || (r = mbedtls_ssl_set_hostname(&t->ssl, c->host)) != 0) { mq_tls_fail(m, r, c->host); return -1; }
    mbedtls_ssl_set_bio(&t->ssl, m, mq_tls_tx, mq_tls_rx, NULL);

    for (long long t0 = now_ms(), until = t0 + MQ_TLS_MS;;) {
        r = mbedtls_ssl_handshake(&t->ssl);
        if (r == 0) {
            printf("mqtt: %s, %s, handshake %lld ms\n", mbedtls_ssl_get_version(&t->ssl), mbedtls_ssl_get_ciphersuite(&t->ssl), now_ms() - t0);
            return 0;
        }
        if (r != MBEDTLS_ERR_SSL_WANT_READ && r != MBEDTLS_ERR_SSL_WANT_WRITE) { mq_tls_fail(m, r, c->host); return -1; }
        if (!mq_wait(m->fd, r == MBEDTLS_ERR_SSL_WANT_READ ? POLLIN : POLLOUT, until)) {
            mq_close(m, "TLS: the broker did not finish the handshake");
            return -1;
        }
    }
}

/* Sends out[0..n) through TLS, waiting at most MQ_WAIT_MS for room. */
HK int mq_tls_send(HkMqtt *m, int n)
{
    long long until = now_ms() + MQ_WAIT_MS;
    for (int at = 0; at < n; ) {
        int k = mbedtls_ssl_write(&m->tls.ssl, m->out + at, (size_t)(n - at));
        if (k > 0) { at += k; continue; }
        if ((k == MBEDTLS_ERR_SSL_WANT_WRITE || k == MBEDTLS_ERR_SSL_WANT_READ)
            && mq_wait(m->fd, k == MBEDTLS_ERR_SSL_WANT_READ ? POLLIN : POLLOUT, until)) continue;
        if (k == MBEDTLS_ERR_SSL_WANT_WRITE || k == MBEDTLS_ERR_SSL_WANT_READ) mq_close(m, "the broker stopped reading");
        else mq_tls_fail(m, k, "");
        return -1;
    }
    return 0;
}

/* Reads what has come in through TLS into in[], waiting at most ms. Bytes read, 0 = nothing,
 * -1 = the connection is gone. Data Mbed TLS already holds is read before the socket is asked. */
HK int mq_tls_recv(HkMqtt *m, int ms)
{
    long long until = now_ms() + ms;
    for (;;) {
        int k = mbedtls_ssl_read(&m->tls.ssl, m->in + m->have, sizeof m->in - (size_t)m->have);
        if (k > 0) return k;
        if (k == MBEDTLS_ERR_SSL_WANT_READ || k == MBEDTLS_ERR_SSL_WANT_WRITE) {
            if (!mq_wait(m->fd, k == MBEDTLS_ERR_SSL_WANT_READ ? POLLIN : POLLOUT, until)) return 0;
            continue;
        }
        if (k == 0 || k == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || k == MBEDTLS_ERR_SSL_CONN_EOF) mq_close(m, "the broker closed the connection");
        else mq_tls_fail(m, k, "");
        return -1;
    }
}
#endif

HK int mq_send(HkMqtt *m, int n)
{
#ifdef HK_TLS
    if (m->tls.on) return mq_tls_send(m, n);
#endif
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
    ssize_t k;
#ifdef HK_TLS
    if (m->tls.on) {
        if ((k = mq_tls_recv(m, ms)) <= 0) return (int)k;
    } else
#endif
    {
        if (!mq_wait(m->fd, POLLIN, now_ms() + ms)) return 0;
        k = recv(m->fd, m->in + m->have, sizeof m->in - (size_t)m->have, 0);
        if (k < 0 && (errno == EAGAIN || errno == EINTR)) return 0;
        if (k <= 0) { mq_close(m, k == 0 ? "the broker closed the connection" : strerror(errno)); return -1; }
    }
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
#ifdef HK_TLS
    if (c->tls && mq_tls_open(m, c) < 0) return -1;              /* everything after this goes through TLS */
#else
    if (c->tls) { mq_close(m, "this program was built without TLS (HK_TLS)"); return -1; }
#endif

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
#ifdef HK_TLS
    if (m->fd >= 0 && m->tls.on) mbedtls_ssl_close_notify(&m->tls.ssl);    /* one try, no wait */
#endif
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
