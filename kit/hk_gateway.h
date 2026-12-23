/*
 * hk_gateway.h - the panel as a gateway between the PLC and MQTT.
 *
 * Every kit program can be one, with no code: hk_main() looks for gateway.json beside the program.
 * That file says what goes where: the broker, the topics, and the PLC address behind every value
 * of a payload (docs/mqtt.md). Put it there, change it or take it away, and the gateway follows
 * within some seconds, with no build and no restart. A file with a mistake in it is refused,
 * naming the line, and the old settings go on working.
 *
 * The screens stay free: they read the PLC with get_bit() / get_word() as ever. For a program
 * that wants more to do with it:
 *   tag_get("recipe", &v)                values named "@recipe" in the settings file, which live
 *   tag_set("recipe", v)                 on the panel and not in the PLC
 *   gateway_state(&g)                    the link to the broker, counters, the last command
 *   gateway_field(i, &f)                 every value in the settings file, for a page that shows
 *                                        whatever is configured
 *
 * What protects the PLC from the network:
 *   - only the addresses listed under "subscribe" can be written, M and D only, never a Y;
 *   - a message is checked as a whole, and one wrong value refuses all of it;
 *   - a retained message is ignored (unless "acceptRetained") and the session is clean, so an old
 *     command does not run when the panel starts or the link comes back;
 *   - a command that arrives while the PLC does not answer is refused, not kept.
 */
#ifndef HK_GATEWAY_H
#define HK_GATEWAY_H
#include "hk_plc.h"
#include "hk_json.h"
#include "hk_mqtt.h"
#include <ctype.h>
#include <stdarg.h>
#include <sys/stat.h>

#define GW_NODES 512               /* values in the settings file */
#define GW_TOPICS 16               /* topics out, and as many in */
#define GW_TAGS 64
#define GW_BODY 15360              /* the longest payload sent; it must fit MQ_BUF with its topic */
#define GW_CHANGE_MS 100           /* "onChange" sends no faster than this */

/* ---- values that live on the panel */
typedef struct { char name[32]; double v; int known; } HkTag;
HK pthread_mutex_t gw_mx = PTHREAD_MUTEX_INITIALIZER;
HK HkTag gw_tag[GW_TAGS];
HK int gw_ntag;

HK HkTag *gw_tag_slot(const char *name)            /* with gw_mx held; NULL = the table is full */
{
    for (int i = 0; i < gw_ntag; i++) if (!strcmp(gw_tag[i].name, name)) return &gw_tag[i];
    if (gw_ntag >= GW_TAGS) return NULL;
    snprintf(gw_tag[gw_ntag].name, sizeof gw_tag[0].name, "%s", name);
    return &gw_tag[gw_ntag++];
}
/* 1 and the value, or 0 while nobody has set it. */
HK int tag_get(const char *name, double *v)
{
    pthread_mutex_lock(&gw_mx);
    HkTag *t = gw_tag_slot(name);
    int ok = t && t->known;
    if (ok) *v = t->v;
    pthread_mutex_unlock(&gw_mx);
    return ok;
}
HK void tag_set(const char *name, double v)
{
    pthread_mutex_lock(&gw_mx);
    HkTag *t = gw_tag_slot(name);
    if (t) { t->v = v; t->known = 1; }
    pthread_mutex_unlock(&gw_mx);
}

/* ---- the settings */
enum { GW_TEXT, GW_TIME, GW_PLC, GW_CLIENT, GW_BIT, GW_INT16, GW_UINT16, GW_INT32, GW_FLOAT, GW_TAG };
typedef struct {                   /* what one "D100/10" in a payload means */
    int kind, dec;                 /* dec: decimals, from /10 /100 /1000 */
    Addr a;
    double lo, hi;                 /* incoming: what is allowed, in the payload's terms */
    const char *s;                 /* GW_TEXT, GW_TAG */
} GwBind;
typedef struct { char topic[128]; int node, every, onchange, qos, retain; } GwPub;
typedef struct { char topic[128]; int node, qos, retained; } GwSub;
typedef struct {
    char *text;                    /* the file; names and texts point into it */
    HkJson n[GW_NODES];
    GwBind b[GW_NODES];            /* for each string in a payload */
    HkMqttConf mq;
    GwPub pub[GW_TOPICS];
    GwSub sub[GW_TOPICS];
    HkBlock blk[PLC_MAXEXTRA];
    int npub, nsub, nblk;
} GwConf;

typedef struct {
    int link;                      /* 2 connected, 1 connecting, 0 no connection, -1 no usable settings, -2 no settings file */
    char broker[112];              /* host:port */
    char error[96];                /* why there is no connection */
    char file_error[160];          /* what is wrong in the settings file; with link >= 0 the old settings are in use */
    unsigned long sent, received, refused;
    char last[160];                /* the last command: what was written, or why it was refused */
    int last_ok;
    long long last_at;             /* now_ms() of it; 0 = none yet */
    int version;                   /* goes up with every new settings file taken */
} HkGateway;

HK GwConf *gw_conf;                                /* swapped with gw_mx held */
HK HkGateway gw_st = { .link = -2 };
HK char gw_path[160];
HK HkMqtt gw_mq = { .fd = -1 };

HK void gateway_state(HkGateway *out)
{
    pthread_mutex_lock(&gw_mx);
    *out = gw_st;
    pthread_mutex_unlock(&gw_mx);
}

typedef struct { GwConf *c; char *err; size_t n; const char *path; } GwIn;     /* a file being read, its error text, its path */

HK __attribute__((format(printf, 3, 4))) int gw_bad(GwIn *in, int line, const char *fmt, ...)
{
    va_list ap;
    int k = snprintf(in->err, in->n, "line %d: ", line);
    va_start(ap, fmt);
    vsnprintf(in->err + k, in->n - (size_t)k, fmt, ap);
    va_end(ap);
    return -1;
}

/* A range for an incoming value, "0..9999" or "-10.5..40", into lo and hi. */
HK int gw_range(const char *p, double *lo, double *hi)
{
    const char *dots = strstr(p, "..");
    char a[32], *e;
    if (!dots || dots == p || dots - p >= (int)sizeof a) return -1;
    snprintf(a, sizeof a, "%.*s", (int)(dots - p), p);
    *lo = strtod(a, &e);
    if (*e) return -1;
    *hi = strtod(dots + 2, &e);
    return e == dots + 2 || *e || *lo > *hi ? -1 : 0;
}

/* "D100/10", "D102 0..9999", "M100", "X10", "@recipe", "$plc". A text to send as it is stands in
 * single quotes, 'LINE 1', so that a slip in an address is an error and not sent as a text. */
HK int gw_bind(GwIn *in, const HkJson *v, GwBind *b, int incoming)
{
    static const struct { const char *name; int kind; } TYPE[] = { { "int16", GW_INT16 }, { "uint16", GW_UINT16 }, { "int32", GW_INT32 }, { "float", GW_FLOAT } };
    const char *s = v->str, *p = s;
    size_t len = strlen(s);
    char *e;
    *b = (GwBind){ .kind = GW_TEXT };

    if (*s == '\'') {
        if (incoming) return gw_bad(in, v->line, "%s: a text can only be published", s);
        if (len < 2 || s[len - 1] != '\'') return gw_bad(in, v->line, "%s has no closing quote", s);
        ((char *)s)[len - 1] = 0;
        b->s = s + 1;
        return 0;
    }
    if (*s == '@') {
        if (len < 2 || len > 31 || strpbrk(s, " /:")) return gw_bad(in, v->line, "\"%s\" is not a usable name", s);
        pthread_mutex_lock(&gw_mx);
        int room = gw_tag_slot(s + 1) != NULL;
        pthread_mutex_unlock(&gw_mx);
        if (!room) return gw_bad(in, v->line, "more than %d names with @ since the program started", GW_TAGS);
        *b = (GwBind){ .kind = GW_TAG, .s = s + 1, .lo = -1e12, .hi = 1e12 };
        return 0;
    }
    if (*s == '$') {
        b->kind = !strcmp(s, "$time") ? GW_TIME : !strcmp(s, "$plc") ? GW_PLC : !strcmp(s, "$client") ? GW_CLIENT : -1;
        if (b->kind < 0 || incoming) return gw_bad(in, v->line, "\"%s\": there are $time, $plc and $client, to publish only", s);
        return 0;
    }

    int area = *p++, oct = area == 'X' || area == 'Y';
    if (!area || !strchr("XYMD", area) || !isdigit((unsigned char)*p))
        return gw_bad(in, v->line, "\"%s\" is not an address; a text goes in single quotes, '%s'", s, s);
    long no = strtol(p, &e, oct ? 8 : 10);
    if (isdigit((unsigned char)*e)) return gw_bad(in, v->line, "\"%s\": X and Y are numbered in octal, so without 8 and 9", s);
    p = e;
    b->a = (Addr){ (char)area, (int)no };
    b->kind = area == 'D' ? GW_INT16 : GW_BIT;
    b->hi = 1;
    if (area == 'D') {
        if (*p == ':') {
            int k = 0;
            while (k < 4 && (strncmp(p + 1, TYPE[k].name, strlen(TYPE[k].name)) || isalnum((unsigned char)p[1 + strlen(TYPE[k].name)]))) k++;
            if (k == 4) return gw_bad(in, v->line, "\"%s\": the types are int16, uint16, int32 and float", s);
            b->kind = TYPE[k].kind;
            p += 1 + strlen(TYPE[k].name);
        }
        if (*p == '/') {
            long d = strtol(p + 1, &e, 10);
            b->dec = d == 10 ? 1 : d == 100 ? 2 : d == 1000 ? 3 : 0;
            if (!b->dec || b->kind == GW_FLOAT) return gw_bad(in, v->line, "\"%s\": only whole numbers, divided by 10, 100 or 1000", s);
            p = e;
        }
        b->lo = (b->kind == GW_UINT16 ? 0 : -32768) / pow(10, b->dec);
        b->hi = (b->kind == GW_UINT16 ? 65535 : 32767) / pow(10, b->dec);
        if (*p == ' ' && incoming) {
            double lo, hi;
            if (gw_range(p + 1, &lo, &hi) < 0) return gw_bad(in, v->line, "\"%s\": a range is written 0..9999", s);
            if (lo < b->lo || hi > b->hi) return gw_bad(in, v->line, "\"%s\": the register holds %g..%g", s, b->lo, b->hi);
            b->lo = lo; b->hi = hi;
            p = "";
        }
    }
    int wide = b->kind == GW_INT32 || b->kind == GW_FLOAT;
    if (*p) return gw_bad(in, v->line, "\"%s\": what follows the address is not understood", s);
    if (no + wide >= (oct ? 128 : PLC_NBITS)) return gw_bad(in, v->line, "\"%s\": the number is too high (M and D go to 8191, X and Y to 177)", s);
    if (incoming && oct) return gw_bad(in, v->line, "\"%s\": MQTT may write M and D only", s);
    if (incoming && wide) return gw_bad(in, v->line, "\"%s\": a 32-bit value can only be published", s);
    return 0;
}

HK int gw_bind_all(GwIn *in, int node, int incoming)
{
    const HkJson *v = &in->c->n[node];
    if (v->type == J_STRING) return gw_bind(in, v, &in->c->b[node], incoming);
    if (v->type == J_OBJECT || (v->type == J_ARRAY && !incoming)) {
        for (int i = v->child; i >= 0; i = in->c->n[i].next) if (gw_bind_all(in, i, incoming) < 0) return -1;
        return 0;
    }
    return incoming ? gw_bad(in, v->line, "%s: an address in quotes was expected", v->key ? v->key : "payload") : 0;
}

/* obj must be { } and hold no other names than these: a misspelt one must not pass in silence. */
HK int gw_known(GwIn *in, int obj, const char *names)
{
    const HkJson *n = in->c->n;
    char k[64];
    if (n[obj].type != J_OBJECT) return gw_bad(in, n[obj].line, "{ } was expected");
    for (int i = n[obj].child; i >= 0; i = n[i].next) {
        snprintf(k, sizeof k, " %s ", n[i].key);
        if (!strstr(names, k)) return gw_bad(in, n[i].line, "\"%s\" is not a setting here", n[i].key);
    }
    return 0;
}
HK int gw_text(GwIn *in, int obj, const char *key, char *out, size_t max)
{
    const HkJson *n = in->c->n;
    int i = json_get(n, obj, key);
    if (i < 0) return 0;
    if (n[i].type != J_STRING) return gw_bad(in, n[i].line, "%s: a text in quotes was expected", key);
    if (strlen(n[i].str) >= max) return gw_bad(in, n[i].line, "%s is too long", key);
    strcpy(out, n[i].str);
    return 0;
}
HK int gw_number(GwIn *in, int obj, const char *key, int lo, int hi, int *out)
{
    const HkJson *n = in->c->n;
    int i = json_get(n, obj, key);
    if (i < 0) return 0;
    if ((n[i].type != J_NUMBER && n[i].type != J_BOOL) || n[i].num < lo || n[i].num > hi || n[i].num != floor(n[i].num))
        return gw_bad(in, n[i].line, hi == 1 ? "%s: true or false" : "%s: a whole number from %d to %d", key, lo, hi);
    *out = (int)n[i].num;
    return 0;
}
HK int gw_topic(GwIn *in, int obj, const char *key, char *out, size_t max)   /* "$client" in it becomes the client id */
{
    char s[192];
    if (gw_text(in, obj, key, out, max) < 0) return -1;
    char *p = strstr(out, "$client");
    if (!p) return 0;
    int k = snprintf(s, sizeof s, "%.*s%s%s", (int)(p - out), out, in->c->mq.client, p + 7);
    if ((size_t)k >= max) return gw_bad(in, in->c->n[obj].line, "%s is too long", key);
    strcpy(out, s);
    return 0;
}

/* One entry of "publish" or "subscribe". */
HK int gw_entry(GwIn *in, int i, int incoming)
{
    GwConf *c = in->c;
    int line = c->n[i].line, node;
    if (gw_known(in, i, incoming ? " topic qos acceptRetained payload " : " topic everyMs onChange qos retain payload ") < 0) return -1;
    if ((incoming ? c->nsub : c->npub) >= GW_TOPICS) return gw_bad(in, line, "more than %d topics", GW_TOPICS);
    if ((node = json_get(c->n, i, "payload")) < 0) return gw_bad(in, line, "there is no payload");
    if (incoming) {
        GwSub *s = &c->sub[c->nsub++];
        s->node = node;
        if (gw_topic(in, i, "topic", s->topic, sizeof s->topic) < 0 || gw_number(in, i, "qos", 0, 1, &s->qos) < 0
            || gw_number(in, i, "acceptRetained", 0, 1, &s->retained) < 0) return -1;
        if (!s->topic[0]) return gw_bad(in, line, "there is no topic");
    } else {
        GwPub *p = &c->pub[c->npub++];
        p->node = node;
        if (gw_topic(in, i, "topic", p->topic, sizeof p->topic) < 0 || gw_number(in, i, "everyMs", 100, 86400000, &p->every) < 0
            || gw_number(in, i, "onChange", 0, 1, &p->onchange) < 0 || gw_number(in, i, "qos", 0, 1, &p->qos) < 0
            || gw_number(in, i, "retain", 0, 1, &p->retain) < 0) return -1;
        if (!p->topic[0] || strpbrk(p->topic, "+#")) return gw_bad(in, line, "a topic to publish on is needed, without + and #");
        if (!p->every && !p->onchange) p->every = 1000;
    }
    return gw_bind_all(in, node, incoming);
}

HK int gw_by_addr(const void *a, const void *b)
{
    const HkBlock *x = a, *y = b;
    return x->area != y->area ? x->area - y->area : x->start - y->start;
}
/* The PLC addresses of the settings in as few reads as is sensible: neighbours share one. */
HK int gw_blocks(GwConf *c, int cnt)
{
    static HkBlock all[GW_NODES];
    int n = 0;
    for (int i = 0; i < cnt; i++)
        if (c->b[i].kind >= GW_BIT && c->b[i].kind <= GW_FLOAT) all[n++] = (HkBlock){ c->b[i].a.area, c->b[i].a.n, c->b[i].kind >= GW_INT32 ? 2 : 1 };
    qsort(all, (size_t)n, sizeof all[0], gw_by_addr);
    for (int i = 0; i < n; i++) {
        HkBlock *l = c->nblk ? &c->blk[c->nblk - 1] : NULL;
        int end = all[i].start + all[i].cnt, gap = all[i].area == 'D' ? 16 : 128, most = all[i].area == 'D' ? 100 : 800;
        if (l && l->area == all[i].area && all[i].start <= l->start + l->cnt + gap && end - l->start <= most) {
            if (end > l->start + l->cnt) l->cnt = end - l->start;
        } else if (c->nblk < PLC_MAXEXTRA) c->blk[c->nblk++] = all[i];
        else return -1;
    }
    return 0;
}

HK void gw_render(const GwConf *c, int node, const char *now, char *out, size_t *at);

HK void gw_free(GwConf *c) { if (c) { free(c->text); free(c); } }

HK char *gw_file(const char *path)
{
    struct stat st;
    char *s = NULL;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return NULL;
    if (fstat(fd, &st) == 0 && st.st_size < 65536 && (s = calloc(1, (size_t)st.st_size + 1)) && read(fd, s, (size_t)st.st_size) != st.st_size) { free(s); s = NULL; }
    close(fd);
    return s;
}

/* A client id that is the same at every start and different on every unit. */
HK void gw_default_client(char *out, size_t n)
{
    char mac[24] = "panel";
    FILE *f = fopen("/sys/class/net/eth0/address", "r");
    if (f) { if (!fgets(mac, sizeof mac, f)) strcpy(mac, "panel"); fclose(f); }
    char *w = mac;
    for (char *p = mac; *p; p++) if (isalnum((unsigned char)*p)) *w++ = *p;
    *w = 0;
    snprintf(out, n, "hmi-%s", mac);
}

/* "tls" and "ca" in "broker". A CA file named without a folder lies beside the settings file. */
HK int gw_tls(GwIn *in, int br)
{
    GwConf *c = in->c;
#ifndef HK_TLS
    if (c->mq.tls) return gw_bad(in, c->n[json_get(c->n, br, "tls")].line, "tls: this program was built without TLS; put #define HK_TLS before #include \"hk.h\" and build it again");
#endif
    int ci = json_get(c->n, br, "ca");
    if (ci < 0) return 0;
    if (!c->mq.tls) return gw_bad(in, c->n[ci].line, "ca: only used with \"tls\": true");
    char ca[sizeof c->mq.ca];
    if (gw_text(in, br, "ca", ca, sizeof ca) < 0) return -1;
    if (!ca[0]) return 0;
    const char *slash = strrchr(in->path, '/');
    if (ca[0] == '/' || !slash) snprintf(c->mq.ca, sizeof c->mq.ca, "%s", ca);
    else if ((size_t)(slash - in->path) + 1 + strlen(ca) >= sizeof c->mq.ca) return gw_bad(in, c->n[ci].line, "ca: the path is too long");
    else snprintf(c->mq.ca, sizeof c->mq.ca, "%.*s/%s", (int)(slash - in->path), in->path, ca);
    if (access(c->mq.ca, R_OK) != 0) return gw_bad(in, c->n[ci].line, "ca: %s cannot be read", c->mq.ca);
    return 0;
}

HK int gw_read_conf(GwIn *in)
{
    GwConf *c = in->c;
    static const char *const LIST[] = { "publish", "subscribe" };
    int root = json_parse(c->text, c->n, GW_NODES, in->err, in->n), br, cnt = 0;
    if (root < 0 || gw_known(in, root, " broker status publish subscribe ") < 0) return -1;
    while (cnt < GW_NODES && c->n[cnt].line) cnt++;

    if ((br = json_get(c->n, root, "broker")) < 0) return gw_bad(in, 1, "there is no \"broker\"");
    c->mq.port = 1883;
    c->mq.keepalive = 20;
    if (gw_known(in, br, " host port clientId username password keepAliveSec tls ca ") < 0 || gw_number(in, br, "tls", 0, 1, &c->mq.tls) < 0) return -1;
    if (c->mq.tls) c->mq.port = 8883;                            /* MQTT over TLS, unless "port" says otherwise */
    if (gw_text(in, br, "host", c->mq.host, sizeof c->mq.host) < 0 || gw_number(in, br, "port", 1, 65535, &c->mq.port) < 0
        || gw_text(in, br, "clientId", c->mq.client, sizeof c->mq.client) < 0 || gw_text(in, br, "username", c->mq.user, sizeof c->mq.user) < 0
        || gw_text(in, br, "password", c->mq.pass, sizeof c->mq.pass) < 0 || gw_number(in, br, "keepAliveSec", 5, 3600, &c->mq.keepalive) < 0) return -1;
    if (!c->mq.host[0]) return gw_bad(in, c->n[br].line, "the broker has no host");
    if (gw_tls(in, br) < 0) return -1;
    if (!c->mq.client[0]) gw_default_client(c->mq.client, sizeof c->mq.client);
    if (gw_topic(in, root, "status", c->mq.will, sizeof c->mq.will) < 0) return -1;

    for (int k = 0; k < 2; k++) {
        int arr = json_get(c->n, root, LIST[k]);
        if (arr < 0) continue;
        if (c->n[arr].type != J_ARRAY) return gw_bad(in, c->n[arr].line, "%s: [ ] was expected", LIST[k]);
        for (int i = c->n[arr].child; i >= 0; i = c->n[i].next) if (gw_entry(in, i, k) < 0) return -1;
    }
    for (int i = 0; i < c->npub; i++) {                     /* "null" is the shortest a value gets; real ones take up to 3 times the room */
        static char body[GW_BODY];
        size_t at = 0;
        gw_render(c, c->pub[i].node, "", body, &at);
        if (at > GW_BODY / 3) return gw_bad(in, c->n[c->pub[i].node].line, "the payload of %s is too long: more than %d KB", c->pub[i].topic, GW_BODY / 3072);
    }
    if (gw_blocks(c, cnt) < 0) return gw_bad(in, 1, "the PLC addresses lie too far apart: more than %d separate reads", PLC_MAXEXTRA);
    return 0;
}

HK GwConf *gw_load(const char *path, char *err, size_t nerr)
{
    GwConf *c = calloc(1, sizeof *c);
    GwIn in = { c, err, nerr, path };
    if (!c || !(c->text = gw_file(path))) snprintf(err, nerr, "the file cannot be read");
    else if (gw_read_conf(&in) == 0) return c;
    gw_free(c);
    return NULL;
}

/* ---- values out */
HK void gw_put(char *out, size_t *at, const char *s)
{
    size_t n = strlen(s);
    if (*at + n >= GW_BODY) n = GW_BODY - 1 - *at;
    memcpy(out + *at, s, n);
    *at += n;
    out[*at] = 0;
}

HK int gw_plc_answers(void)
{
    char addr[80];
    const char *state;
    int lvl;
    plc_link(addr, sizeof addr, 1, &state, &lvl);
    return lvl == 2 || lvl < 0;
}

/* One value as JSON: null while the PLC does not answer, or nobody has set it. */
HK void gw_value(const GwConf *c, const GwBind *b, const char *now, char *out, size_t *at)
{
    char s[48] = "null";
    int v = 0;
    double d;
    uint32_t w;
    float f;
    switch (b->kind) {
    case GW_TEXT: json_put(out, GW_BODY, at, b->s); return;
    case GW_TIME: json_put(out, GW_BODY, at, now); return;
    case GW_CLIENT: json_put(out, GW_BODY, at, c->mq.client); return;
    case GW_PLC: strcpy(s, gw_plc_answers() ? "true" : "false"); break;
    case GW_BIT: if (get_bit(b->a, &v)) strcpy(s, v ? "true" : "false"); break;
    case GW_INT16: case GW_UINT16: if (get_word(b->a.n, &v, b->kind == GW_INT16)) snprintf(s, sizeof s, "%.*f", b->dec, v / pow(10, b->dec)); break;
    case GW_INT32: if (get_dword(b->a.n, &w)) snprintf(s, sizeof s, "%.*f", b->dec, (int32_t)w / pow(10, b->dec)); break;
    case GW_FLOAT: if (get_dword(b->a.n, &w)) { memcpy(&f, &w, 4); if (isfinite(f)) snprintf(s, sizeof s, "%.7g", f); } break;
    case GW_TAG: if (tag_get(b->s, &d)) snprintf(s, sizeof s, "%.10g", d); break;
    }
    gw_put(out, at, s);
}

HK void gw_render(const GwConf *c, int node, const char *now, char *out, size_t *at)
{
    const HkJson *v = &c->n[node];
    char s[40];
    switch (v->type) {
    case J_NULL: gw_put(out, at, "null"); return;
    case J_BOOL: gw_put(out, at, v->num ? "true" : "false"); return;
    case J_NUMBER: snprintf(s, sizeof s, "%.15g", v->num); gw_put(out, at, s); return;
    case J_STRING: gw_value(c, &c->b[node], now, out, at); return;
    }
    gw_put(out, at, v->type == J_OBJECT ? "{" : "[");
    for (int i = v->child; i >= 0; i = c->n[i].next) {
        if (v->type == J_OBJECT) { json_put(out, GW_BODY, at, c->n[i].key); gw_put(out, at, ":"); }
        gw_render(c, i, now, out, at);
        if (c->n[i].next >= 0) gw_put(out, at, ",");
    }
    gw_put(out, at, v->type == J_OBJECT ? "}" : "]");
}

/* ---- values in. First with go = 0: is every value allowed? Then with go = 1: carry it out. */
typedef struct { const HkJson *m; int go, plc, tags; char *say; size_t n; } GwTake;

HK int gw_take(const GwConf *c, int want, const char *name, int got, GwTake *t)
{
    const GwBind *b = &c->b[want];
    const HkJson *g = &t->m[got];
    if (c->n[want].type == J_OBJECT) {
        if (g->type != J_OBJECT) { snprintf(t->say, t->n, "%s: { } was expected", name); return -1; }
        for (int i = c->n[want].child; i >= 0; i = c->n[i].next) {
            int k = json_get(t->m, got, c->n[i].key);           /* a name that is not in the message is left alone */
            if (k >= 0 && gw_take(c, i, c->n[i].key, k, t) < 0) return -1;
        }
        return 0;
    }
    int number = g->type == J_NUMBER || g->type == J_BOOL;
    double v = g->num;
    if (b->kind == GW_BIT && !(number && (v == 0 || v == 1))) { snprintf(t->say, t->n, "%s: true or false was expected", name); return -1; }
    if (!number) { snprintf(t->say, t->n, "%s: a number was expected", name); return -1; }
    if (v < b->lo || v > b->hi) { snprintf(t->say, t->n, "%s: %.10g is outside %.10g..%.10g", name, v, b->lo, b->hi); return -1; }
    if (b->kind == GW_TAG) t->tags++; else t->plc++;
    if (!t->go) return 0;

    size_t at = strlen(t->say);
    const char *comma = at ? ", " : "";
    if (b->kind == GW_TAG) { tag_set(b->s, v); snprintf(t->say + at, t->n - at, "%s@%s = %.10g", comma, b->s, v); return 0; }
    int raw = (int)lround(v * pow(10, b->dec));
    put_value(b->a, raw);
    snprintf(t->say + at, t->n - at, "%s%c%d = %d", comma, b->a.area, b->a.n, raw);
    return 0;
}

HK void gw_message(HkMqtt *q, const char *topic, char *body, int len, int retained)
{
    static HkJson m[256];
    const GwConf *c = gw_conf;
    const GwSub *s = NULL;
    char say[128] = "";
    GwTake t = { .m = m, .say = say, .n = sizeof say };
    int ok = 0;
    (void)q;
    if (!len) return;                                          /* how a retained message is cleared; not a command */
    for (int i = 0; i < c->nsub && !s; i++) if (mq_match(c->sub[i].topic, topic)) s = &c->sub[i];
    if (!s) return;
    if (retained && !s->retained) snprintf(say, sizeof say, "a retained message, sent some time ago");
    else if (json_parse(body, m, 256, say, sizeof say) < 0 || gw_take(c, s->node, "the payload", 0, &t) < 0) { }
    else if (!t.plc && !t.tags) snprintf(say, sizeof say, "it has none of the names in the settings");
    else if (t.plc && !gw_plc_answers()) snprintf(say, sizeof say, "the PLC does not answer");
    else if (t.plc > plc_wq_room()) snprintf(say, sizeof say, "the PLC is still busy with earlier commands");
    else { t.go = ok = 1; gw_take(c, s->node, "", 0, &t); }
    printf("mqtt: %s: %s%s\n", topic, ok ? "" : "refused: ", say);
    pthread_mutex_lock(&gw_mx);
    gw_st.received++;
    if (!ok) gw_st.refused++;
    snprintf(gw_st.last, sizeof gw_st.last, "%s", say);
    gw_st.last_ok = ok;
    gw_st.last_at = now_ms();
    pthread_mutex_unlock(&gw_mx);
}

/* ---- for a page that lists whatever is configured */
typedef struct { char name[64], addr[40], value[48]; int out; } HkGwField;     /* out: 1 = to MQTT, 0 = from MQTT */

HK int gw_find(const GwConf *c, int node, const char *name, int *left, char *path, size_t n)
{
    if (c->n[node].type == J_STRING) {
        if (c->b[node].kind < GW_BIT || (*left)--) return -1;
        snprintf(path, n, "%s", name);
        return node;
    }
    for (int i = c->n[node].child, k = 0; i >= 0; i = c->n[i].next, k++) {
        char p[64];
        int hit;
        if (c->n[i].key) snprintf(p, sizeof p, "%s%s%s", name, *name ? "." : "", c->n[i].key);
        else snprintf(p, sizeof p, "%s[%d]", name, k);
        if ((hit = gw_find(c, i, p, left, path, n)) >= 0) return hit;
    }
    return -1;
}
/* The i-th value of the settings, from 0. 1 = here it is, 0 = there are no more. */
HK int gateway_field(int i, HkGwField *f)
{
    int hit = -1, left = i;
    char v[GW_BODY] = "";
    size_t at = 0;
    pthread_mutex_lock(&gw_mx);
    const GwConf *c = gw_conf;                                /* stays valid for at least 2 s after a swap */
    pthread_mutex_unlock(&gw_mx);
    for (int k = 0; c && k < c->npub + c->nsub && hit < 0; k++) {
        f->out = k < c->npub;
        const char *topic = f->out ? c->pub[k].topic : c->sub[k - c->npub].topic;
        int node = f->out ? c->pub[k].node : c->sub[k - c->npub].node;
        const char *tail = topic + strlen(topic);              /* a payload without names goes by the end of its topic */
        for (int cut = 0; tail > topic && (tail[-1] != '/' || ++cut < 2); ) tail--;
        hit = gw_find(c, node, c->n[node].type == J_STRING ? tail : "", &left, f->name, sizeof f->name);
    }
    if (hit < 0) return 0;
    gw_value(c, &c->b[hit], "", v, &at);
    snprintf(f->addr, sizeof f->addr, "%.*s", (int)strcspn(c->n[hit].str, " :/"), c->n[hit].str);
    snprintf(f->value, sizeof f->value, "%.47s", v);
    return 1;
}

/* ---- the gateway's thread */
HK void gw_link(int link, const char *error)
{
    pthread_mutex_lock(&gw_mx);
    gw_st.link = link;
    snprintf(gw_st.error, sizeof gw_st.error, "%s", error);
    pthread_mutex_unlock(&gw_mx);
}

/* Takes a new settings file. The one it replaces is freed at the next one: the screen may be
 * reading it at this moment. */
HK GwConf *gw_old;
HK int gw_reload(void)
{
    char err[128] = "";
    const char *file = strrchr(gw_path, '/') ? strrchr(gw_path, '/') + 1 : gw_path;
    GwConf *c = gw_load(gw_path, err, sizeof err), *gone = gw_old;
    if (!c) {
        printf("gateway: %s: %s%s\n", file, err, gw_conf ? "; the old settings stay" : "");
        pthread_mutex_lock(&gw_mx);
        if (!gw_conf) { gw_st.link = -1; gw_st.version++; }
        snprintf(gw_st.file_error, sizeof gw_st.file_error, "%s", err);
        pthread_mutex_unlock(&gw_mx);
        return -1;
    }
    plc_watch_extra(c->blk, c->nblk);
    pthread_mutex_lock(&gw_mx);
    gw_old = gw_conf;
    gw_conf = c;
    gw_st.link = 1;
    gw_st.error[0] = gw_st.file_error[0] = 0;
    gw_st.version++;
    snprintf(gw_st.broker, sizeof gw_st.broker, "%s:%d", c->mq.host, c->mq.port);
    pthread_mutex_unlock(&gw_mx);
    gw_free(gone);
    printf("gateway: %s: %d topics out, %d in, %d reads from the PLC\n", file, c->npub, c->nsub, c->nblk);
    return 0;
}

/* The settings file is gone: so is the gateway. */
HK void gw_stop(void)
{
    plc_watch_extra(NULL, 0);
    pthread_mutex_lock(&gw_mx);
    gw_free(gw_old);
    gw_old = gw_conf;
    gw_conf = NULL;
    gw_st = (HkGateway){ .link = -2, .version = gw_st.version + 1 };
    pthread_mutex_unlock(&gw_mx);
    printf("gateway: the settings file is gone; stopped\n");
}

typedef struct {
    long long due, sent, ack_by;   /* the next regular one; the last one; when its PUBACK is overdue */
    int ack;                       /* the packet id waited for, 0 = none */
    char was[GW_BODY];             /* what was sent last, without the time */
} GwOut;
HK GwOut gw_out[GW_TOPICS];

HK void gw_publish(HkMqtt *q, const GwConf *c, int i)
{
    static char body[GW_BODY], same[GW_BODY];
    const GwPub *p = &c->pub[i];
    GwOut *o = &gw_out[i];
    long long t = now_ms();
    size_t at = 0;
    if (o->ack && q->acked == o->ack) o->ack = 0;
    if (o->ack) { if (t > o->ack_by) mq_close(q, "the broker did not confirm a message"); return; }
    int regular = p->every && t >= o->due;
    if (!regular && !(p->onchange && t - o->sent >= GW_CHANGE_MS)) return;
    gw_render(c, p->node, "", same, &at);
    if (!regular && !strcmp(same, o->was)) return;

    char stamp[32];
    time_t wall = time(NULL);
    struct tm tm;
    gmtime_r(&wall, &tm);
    strftime(stamp, sizeof stamp, "%Y-%m-%dT%H:%M:%S", &tm);
    at = 0;
    gw_render(c, p->node, stamp, body, &at);
    int id = mq_publish(q, p->topic, body, (int)at, p->qos, p->retain);
    if (id < 0) return;
    if (p->qos) { o->ack = id; o->ack_by = t + 10000; }
    strcpy(o->was, same);
    o->sent = t;
    if (regular) o->due = t - o->due > p->every ? t + p->every : o->due + p->every;
    pthread_mutex_lock(&gw_mx);
    gw_st.sent++;
    pthread_mutex_unlock(&gw_mx);
}

HK void *gw_thread(void *arg)
{
    static const int WAIT_S[] = { 1, 2, 5, 10 };
    long long look = 0, retry = 0, since = 0, go = 0;
    int fails = 0, gone = 0;
    struct timespec seen = { 0 };
    struct stat st;
    HkMqtt *q = &gw_mq;
    (void)arg;
    q->message = gw_message;
    for (;;) {
        long long t = now_ms();
        if (t >= look) {                                         /* is there a new settings file, or none any more? */
            const char *will = gw_conf ? gw_conf->mq.will : "";  /* still there after a change: gw_old */
            look = t + 2000;
            if (stat(gw_path, &st) < 0) {
                if (++gone == 2 && gw_conf) { gw_stop(); mq_bye(q, will); }       /* twice: an editor may write a new file in its place */
                seen.tv_sec = 0;
            } else if (gone = 0, st.st_mtim.tv_sec != seen.tv_sec || st.st_mtim.tv_nsec != seen.tv_nsec) {
                seen = st.st_mtim;
                if (gw_reload() == 0) { mq_bye(q, will); retry = fails = 0; }
            }
        }
        const GwConf *c = gw_conf;
        if (!c) { usleep(200000); continue; }

        if (q->fd < 0) {
            if (t < retry) { usleep(100000); continue; }
            if (mq_open(q, &c->mq) < 0) {
                if (fails % 60 == 0) printf("[up %.1f s] mqtt: %s:%d: %s\n", now_ms() / 1000.0, c->mq.host, c->mq.port, q->why);
                gw_link(0, q->why);
                retry = now_ms() + WAIT_S[fails < 3 ? fails : 3] * 1000;
                fails++;
                continue;
            }
            printf("[up %.1f s] mqtt: connected to %s:%d as %s%s\n", now_ms() / 1000.0, c->mq.host, c->mq.port, c->mq.client, c->mq.tls ? " over TLS" : "");
            for (int i = 0; i < c->nsub; i++) mq_subscribe(q, c->sub[i].topic, c->sub[i].qos);
            if (c->mq.will[0]) mq_publish(q, c->mq.will, "online", 6, 0, 1);
            since = now_ms();
            go = since + 300;                                    /* time for one read of the PLC */
            for (int i = 0; i < GW_TOPICS; i++) { gw_out[i].due = go; gw_out[i].sent = gw_out[i].ack = 0; gw_out[i].was[0] = 0; }
            if (q->fd >= 0) gw_link(2, "");
        }

        if (now_ms() >= go) for (int i = 0; i < c->npub && q->fd >= 0; i++) gw_publish(q, c, i);
        mq_keepalive(q);
        mq_read(q, 50);
        if (q->fd < 0) {
            if (now_ms() - since > 60000) fails = 0;             /* a broker that takes us and drops us at once is not asked every second */
            printf("[up %.1f s] mqtt: connection lost: %s\n", now_ms() / 1000.0, q->why);
            gw_link(0, q->why);
            retry = now_ms() + WAIT_S[fails < 3 ? fails : 3] * 1000;
            fails++;
        }
    }
    return NULL;
}

/* hk_main() calls this. Never a reason not to start the program: the screens must work without
 * MQTT. gateway_state() says what is wrong. */
HK void gateway_start(const char *path)
{
    pthread_t t;
    pthread_attr_t *at = NULL;
    snprintf(gw_path, sizeof gw_path, "%s", path);
#ifdef HK_TLS
    pthread_attr_t a;                                            /* the handshake's arithmetic: more stack than musl's default */
    if (pthread_attr_init(&a) == 0 && pthread_attr_setstacksize(&a, 256 * 1024) == 0) at = &a;
#endif
    int r = pthread_create(&t, at, gw_thread, NULL);
    if (at) pthread_attr_destroy(at);
    if (r != 0) { perror("gateway"); return; }
    pthread_detach(t);
}

/* "--check FILE": reads a settings file, says what is wrong or what it does; the exit code. */
HK int gateway_check(const char *path)
{
    char err[128];
    HkGwField f;
    if (!(gw_conf = gw_load(path, err, sizeof err))) { printf("%s: %s\n", path, err); return 1; }
    const GwConf *c = gw_conf;
    printf("broker     %s:%d as %s%s\n", c->mq.host, c->mq.port, c->mq.client, c->mq.user[0] ? ", with a username" : "");
    if (c->mq.tls) printf("tls        on; trusts %s\n", c->mq.ca[0] ? c->mq.ca : "Let's Encrypt's roots (built in)");
    if (c->mq.will[0]) printf("status     %s\n", c->mq.will);
    for (int i = 0; i < c->npub; i++) {
        char every[40] = "";
        if (c->pub[i].every) snprintf(every, sizeof every, " every %d ms", c->pub[i].every);
        printf("publish    %s%s%s\n", c->pub[i].topic, every, c->pub[i].onchange ? " when something changes" : "");
    }
    for (int i = 0; i < c->nsub; i++) printf("subscribe  %s\n", c->sub[i].topic);
    for (int i = 0; gateway_field(i, &f); i++) printf("  %-24s %s %s\n", f.name, f.out ? "<-" : "->", f.addr);
    printf("%s: good\n", path);
    return 0;
}

#endif
