/*
 * hk_recipe.h - recipes: sets of values kept on the panel and sent to the PLC together.
 *
 *   static const HkRcpItem ITEMS[] = {
 *       { "TEMP",  "°C", { 'D', 102 }, 1, 0, 1500, 600 },     label, unit, address, decimals, min, max, first value
 *       { "WATER", "L",  { 'D', 511 }, 1, 0, 5000, 1000 },
 *   };
 *   recipe_start(ITEMS, 2, 5, 510);      in setup(): 5 recipes; D510 tells the PLC which one it has
 *   recipe_get(r, i); recipe_set(r, i, v); recipe_save();      r and i count from 0
 *   recipe_send(r);                      starts; HkRcpState s; recipe_state(&s) tells how it went
 *   recipe_health()                      not RCP_KEPT: tell the operator before anything is sent
 *
 * Sending: the number register (D510 above) is set to 0, then all values are written, addresses in
 * a row as one block (FC16), then everything is read back and compared, and only when all of it
 * is right does the register get the recipe's number, 1 for the first. The PLC's program must start
 * a batch only while that register is not 0: a cut in the middle of sending leaves old and new
 * values side by side, and the 0 is how it can tell.
 *
 * Every address, the number register too, must also be in the app's plc_watch() list, so that the
 * screen can show what the PLC holds. Values are 16-bit words (signed) and bits.
 *
 * On the flash the recipes are a CSV text (hk_store.h). The same text goes to a USB stick and comes
 * back, edited in Excel (recipe_csv and recipe_read_csv with hk_usb.h). Columns are found by their
 * label, so a new version of the program with one item more keeps the old recipes.
 */
#ifndef HK_RECIPE_H
#define HK_RECIPE_H
#include "hk_plc.h"
#include "hk_store.h"
#include <stdarg.h>

#define RCP_MAXITEM 64
#define RCP_MAX     100
#define RCP_NAME    64             /* bytes; a Thai letter is 3 */
#define RCP_SEND_MS 4000           /* give up sending after this */

typedef struct {
    const char *label, *unit;      /* the label is also the CSV heading: no comma in it */
    Addr a;
    int dec, min, max, first;      /* min, max and first as the PLC holds them: 600 is 60.0 with dec = 1 */
} HkRcpItem;

enum { RCP_IDLE, RCP_SENDING, RCP_SENT, RCP_FAILED };
enum { RCP_OK, RCP_NO_ANSWER, RCP_REFUSED, RCP_DIFFERENT };
typedef struct {
    int state, recipe;             /* which recipe the state is about */
    int error;                     /* RCP_FAILED: RCP_NO_ANSWER, RCP_REFUSED (a wrong address), RCP_DIFFERENT (read back another value) */
    int item;                      /* ... and the item it happened at, -1 = the number register */
    int mixed;                     /* ... 1 = the PLC may hold part of the new recipe, 0 = no value was changed */
} HkRcpState;

/* How the recipes on the screen stand to those on the flash: recipe_health(). */
enum { RCP_KEPT,                   /* the same; or a first start, with nothing on the flash yet */
       RCP_OLDER,                  /* the file was damaged: these are from before the last save */
       RCP_LOST,                   /* both copies were damaged or do not fit this program: these are the FIRST VALUES */
       RCP_UNSAVED };              /* the last save failed: what was changed is gone when the panel restarts */

/* Why a CSV was refused, for words in the operator's language: recipe_why(). The log has it in English. */
enum { WHY_FILE = 1,               /* not a text file, or far too long */
       WHY_UTF8, WHY_QUOTES, WHY_COLUMNS, WHY_NAME, WHY_MANY, WHY_NUMBER, WHY_RANGE, WHY_EMPTY };
typedef struct { int code, line, item; char text[24]; } HkRcpWhy;    /* line from 1; item and text: NUMBER and RANGE */

HK pthread_mutex_t rcp_mx = PTHREAD_MUTEX_INITIALIZER;
HK const HkRcpItem *rcp_it;
HK int rcp_ni, rcp_nr, rcp_numreg = -1, rcp_health;
HK int (*rcp_val)[RCP_MAXITEM];
HK char (*rcp_nm)[RCP_NAME];
HK HkRcpState rcp_st;
HK int rcp_out[RCP_MAXITEM];       /* what is being sent: a later edit does not touch it */
HK HkRcpWhy rcp_why;               /* the last CSV, under rcp_mx */

HK int recipe_count(void) { return rcp_nr; }
HK int recipe_health(void) { return __atomic_load_n(&rcp_health, __ATOMIC_RELAXED); }       /* a save that works makes it RCP_KEPT */
HK int recipe_get(int r, int i)
{
    pthread_mutex_lock(&rcp_mx);
    int v = r >= 0 && r < rcp_nr && i >= 0 && i < rcp_ni ? rcp_val[r][i] : 0;
    pthread_mutex_unlock(&rcp_mx);
    return v;
}

/* -1 = outside the item's limits; nothing is changed then. Not on the flash before recipe_save(). */
HK int recipe_set(int r, int i, int v)
{
    if (r < 0 || r >= rcp_nr || i < 0 || i >= rcp_ni || v < rcp_it[i].min || v > rcp_it[i].max) return -1;
    pthread_mutex_lock(&rcp_mx);
    rcp_val[r][i] = v;
    pthread_mutex_unlock(&rcp_mx);
    return 0;
}

HK void recipe_name(int r, char *s, size_t n)
{
    pthread_mutex_lock(&rcp_mx);
    snprintf(s, n, "%s", r >= 0 && r < rcp_nr ? rcp_nm[r] : "");
    pthread_mutex_unlock(&rcp_mx);
}

/* 1 = fine as a name or label in the CSV: whole UTF-8 letters, no comma, quote or line end. */
HK int rcp_clean(const char *s)
{
    for (; *s; s++) {
        uint8_t c = (uint8_t)*s;
        if (c < 0x20 || c == ',' || c == '"') return 0;
        if (c < 0x80) continue;
        int more = c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : -1;
        if (more < 0) return 0;
        while (more--) if (((uint8_t)*++s & 0xC0) != 0x80) return 0;
    }
    return 1;
}

HK int recipe_rename(int r, const char *name)
{
    if (r < 0 || r >= rcp_nr || !*name || strlen(name) >= RCP_NAME || !rcp_clean(name)) return -1;
    pthread_mutex_lock(&rcp_mx);
    snprintf(rcp_nm[r], RCP_NAME, "%s", name);
    pthread_mutex_unlock(&rcp_mx);
    return 0;
}

/* 600 with dec = 1 -> "60.0"; and back, -1 when it is not a number or has too many decimals. */
HK const char *rcp_fmt(char *s, size_t n, int v, int dec)
{
    int p = 1;
    for (int k = 0; k < dec; k++) p *= 10;
    if (dec) snprintf(s, n, "%s%d.%0*d", v < 0 ? "-" : "", abs(v) / p, dec, abs(v) % p);
    else snprintf(s, n, "%d", v);
    return s;
}
HK int rcp_num(const char *s, int dec, int *v)
{
    long long x = 0;
    int neg = 0, any = 0, after = -1;
    while (*s == ' ') s++;
    if (*s == '-') { neg = 1; s++; }
    for (; *s && *s != ' '; s++) {
        if (*s == '.' && after < 0) { after = 0; continue; }
        if (*s < '0' || *s > '9') return -1;
        any = 1;
        if (after >= 0 && after == dec) { if (*s != '0') return -1; continue; }     /* 60.00 for 60.0 is fine */
        x = x * 10 + (*s - '0');
        if (after >= 0) after++;
        if (x > 1000000000) return -1;
    }
    while (*s == ' ') s++;
    if (!any || *s) return -1;
    for (int k = after < 0 ? 0 : after; k < dec; k++) x *= 10;
    if (x > 1000000000) return -1;
    *v = (int)(neg ? -x : x);
    return 0;
}

/* ---- CSV: one line of labels, one line a recipe. */
HK size_t rcp_text(char *s, size_t n)
{
    size_t k = 0;
    char t[24];
    pthread_mutex_lock(&rcp_mx);
    k += (size_t)snprintf(s + k, n - k, "NAME");
    for (int i = 0; i < rcp_ni && k < n; i++) k += (size_t)snprintf(s + k, n - k, ",%s", rcp_it[i].label);
    for (int r = 0; r < rcp_nr && k < n; r++) {
        k += (size_t)snprintf(s + k, n - k, "\r\n%s", rcp_nm[r]);
        for (int i = 0; i < rcp_ni && k < n; i++) k += (size_t)snprintf(s + k, n - k, ",%s", rcp_fmt(t, sizeof t, rcp_val[r][i], rcp_it[i].dec));
    }
    if (k < n) k += (size_t)snprintf(s + k, n - k, "\r\n");
    pthread_mutex_unlock(&rcp_mx);
    return k < n ? k : 0;
}

HK size_t rcp_text_max(void) { return (size_t)(rcp_nr + 1) * ((size_t)rcp_ni * 128 + RCP_NAME + 8) + 64; }

HK int recipe_save(void)
{
    static pthread_mutex_t one = PTHREAD_MUTEX_INITIALIZER;      /* a button and a USB import at the same time */
    size_t n = rcp_text_max();
    char *s = malloc(n);
    if (!s) { __atomic_store_n(&rcp_health, RCP_UNSAVED, __ATOMIC_RELAXED); return -1; }
    long long t0 = now_ms();
    pthread_mutex_lock(&one);
    size_t len = rcp_text(s, n);
    int r = len ? store_save("recipes", s, len) : -1;
    pthread_mutex_unlock(&one);
    free(s);
    __atomic_store_n(&rcp_health, r == 0 ? RCP_KEPT : RCP_UNSAVED, __ATOMIC_RELAXED);
    if (r == 0) printf("recipe: saved in %lld ms\n", now_ms() - t0);
    return r;
}

/* The next field of a line: cut out, spaces around it removed. NULL at the end of the line. */
HK char *rcp_field(char **p)
{
    char *s = *p, *e;
    if (!s) return NULL;
    if ((e = strchr(s, ','))) { *e = 0; *p = e + 1; } else { *p = NULL; e = s + strlen(s); }
    while (*s == ' ') s++;
    while (e > s && e[-1] == ' ') *--e = 0;
    return s;
}

HK void recipe_why(HkRcpWhy *w)
{
    pthread_mutex_lock(&rcp_mx);
    *w = rcp_why;
    pthread_mutex_unlock(&rcp_mx);
}
HK void rcp_refuse(int code, int line, int item, const char *text, const char *fmt, ...)
{
    char s[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s, sizeof s, fmt, ap);
    va_end(ap);
    if (line) printf("recipe: refused, line %d: %s\n", line, s); else printf("recipe: refused, %s\n", s);
    pthread_mutex_lock(&rcp_mx);
    rcp_why = (HkRcpWhy){ .code = code, .line = line, .item = item };
    if (rcp_clean(text)) snprintf(rcp_why.text, sizeof rcp_why.text, "%s", strlen(text) < sizeof rcp_why.text ? text : "...");
    pthread_mutex_unlock(&rcp_mx);
}

/* Takes a whole CSV or nothing of it. The reason it was refused is in recipe_why(). A file with
 * fewer lines changes only the first recipes; a label it lacks keeps that item as it was. */
HK int rcp_parse(char *s)
{
    int col[RCP_MAXITEM + 32], nc = 0, r = 0, line = 1, named = 0, bad = 0;
    char seen[RCP_MAXITEM] = { 0 };
    size_t size = sizeof *rcp_val * (size_t)rcp_nr, nsize = sizeof *rcp_nm * (size_t)rcp_nr;
    int (*val)[RCP_MAXITEM] = malloc(size);
    char (*nm)[RCP_NAME] = malloc(nsize);
#define REFUSE(code, item, text, ...) do { rcp_refuse(code, line, item, text, __VA_ARGS__); bad = 1; goto out; } while (0)
    if (!val || !nm) REFUSE(WHY_FILE, 0, "", "out of memory");
    pthread_mutex_lock(&rcp_mx);
    memcpy(val, rcp_val, size);
    memcpy(nm, rcp_nm, nsize);
    pthread_mutex_unlock(&rcp_mx);
    if (!strncmp(s, "\xEF\xBB\xBF", 3)) s += 3;
    for (char *next; s; s = next, line++) {
        if ((next = strchr(s, '\n'))) *next++ = 0;
        size_t n = strlen(s);
        if (n && s[n - 1] == '\r') s[--n] = 0;
        if (strspn(s, " ,") == n) continue;                              /* an empty line, as Excel leaves them */
        char *p = s, *f;
        if (strchr(s, '"')) REFUSE(WHY_QUOTES, 0, "", "quotes are not allowed");
        if (nc == 0) {
            while ((f = rcp_field(&p))) {
                if (nc == (int)(sizeof col / sizeof col[0])) REFUSE(WHY_FILE, 0, "", "too many columns");
                col[nc] = -1;
                if (!strcasecmp(f, "NAME")) { col[nc] = -2; named = 1; }
                for (int i = 0; i < rcp_ni; i++) if (!strcmp(f, rcp_it[i].label)) {
                    if (seen[i]) REFUSE(WHY_COLUMNS, i, "", "the column \"%s\" is there twice", f);
                    seen[i] = 1; col[nc] = i;
                }
                if (col[nc] == -1 && *f) {
                    if (!rcp_clean(f)) REFUSE(WHY_UTF8, 0, "", "not UTF-8 text. In Excel save as \"CSV UTF-8\"");
                    printf("recipe: the column \"%s\" is not one of this program's, passed over\n", f);
                }
                nc++;
            }
            for (int i = 0; i < rcp_ni; i++) if (!seen[i]) printf("recipe: no column \"%s\", its values stay as they are\n", rcp_it[i].label);
            if (!named && !memchr(seen, 1, sizeof seen)) REFUSE(WHY_COLUMNS, 0, "", "no column of this program's recipes");
            continue;
        }
        if (r == rcp_nr) REFUSE(WHY_MANY, 0, "", "more than %d recipes", rcp_nr);
        for (int c = 0; (f = rcp_field(&p)); c++) {
            int v, i = c < nc ? col[c] : -1;
            if (i == -1) { if (c >= nc && *f) REFUSE(WHY_COLUMNS, 0, "", "more values than headings"); continue; }
            if (i == -2) {
                if (!*f || strlen(f) >= RCP_NAME) REFUSE(WHY_NAME, 0, "", "the name is %s", *f ? "too long" : "empty");
                if (!rcp_clean(f)) REFUSE(WHY_UTF8, 0, "", "the name is not UTF-8 text. In Excel save as \"CSV UTF-8\"");
                snprintf(nm[r], RCP_NAME, "%s", f);
                continue;
            }
            if (rcp_num(f, rcp_it[i].dec, &v) < 0) REFUSE(WHY_NUMBER, i, f, "%s: \"%.20s\" is not a number with at most %d decimals", rcp_it[i].label, rcp_clean(f) ? f : "?", rcp_it[i].dec);
            if (v < rcp_it[i].min || v > rcp_it[i].max) {
                char a[24], b[24];
                REFUSE(WHY_RANGE, i, f, "%s: %.20s is not between %s and %s", rcp_it[i].label, f,
                       rcp_fmt(a, sizeof a, rcp_it[i].min, rcp_it[i].dec), rcp_fmt(b, sizeof b, rcp_it[i].max, rcp_it[i].dec));
            }
            val[r][i] = v;
        }
        r++;
    }
    if (!r) { line = 0; REFUSE(WHY_EMPTY, 0, "", "no recipes in it"); }
    pthread_mutex_lock(&rcp_mx);
    memcpy(rcp_val, val, size);
    memcpy(rcp_nm, nm, nsize);
    pthread_mutex_unlock(&rcp_mx);
out:
#undef REFUSE
    free(val); free(nm);
    return bad ? -1 : r;
}

/* For usb_export("RECIPE", recipe_csv, NULL) and usb_import("RECIPE.csv", recipe_read_csv, NULL).
 * What was read is saved to the flash at once. */
HK int recipe_csv(FILE *f, void *arg)
{
    size_t n = rcp_text_max(), len;
    char *s = malloc(n);
    (void)arg;
    if (!s) return -1;
    len = rcp_text(s, n);
    int bad = !len || fputs("\xEF\xBB\xBF", f) < 0 || fwrite(s, 1, len, f) != len;
    free(s);
    return bad ? -1 : 0;
}
HK int recipe_read_csv(FILE *f, void *arg)
{
    size_t max = rcp_text_max() * 2, n;
    char *s = malloc(max);
    (void)arg;
    if (!s) return -1;
    n = fread(s, 1, max - 1, f);
    s[n] = 0;
    int r;
    if (n == max - 1 || strlen(s) != n) { rcp_refuse(WHY_FILE, 0, 0, "", n == max - 1 ? "the file is too large" : "not a text file"); r = -1; }
    else r = rcp_parse(s);
    free(s);
    return r < 0 || recipe_save() < 0 ? -1 : 0;
}

/* ---- sending */
HK void recipe_state(HkRcpState *s)
{
    pthread_mutex_lock(&rcp_mx);
    *s = rcp_st;
    pthread_mutex_unlock(&rcp_mx);
}
HK void rcp_done(int error, int item, int mixed, long long t0)
{
    pthread_mutex_lock(&rcp_mx);
    rcp_st.state = error ? RCP_FAILED : RCP_SENT;
    rcp_st.error = error; rcp_st.item = item; rcp_st.mixed = mixed;
    int r = rcp_st.recipe;
    pthread_mutex_unlock(&rcp_mx);
    static const char *const E[] = { "", "the PLC does not answer", "the PLC refused the address", "the PLC holds another value" };
    if (!error) printf("recipe: %d sent and read back, %d values in %lld ms\n", r + 1, rcp_ni, now_ms() - t0);
    else printf("recipe: %d NOT sent, %s (%s)%s\n", r + 1, E[error], item < 0 ? "the number register" : rcp_it[item].label,
                mixed ? "; the PLC may hold a mix" : "; no value was changed");
}

/* How many items from i on are words at addresses in a row: one block. */
HK int rcp_run(int i)
{
    int n = 1;
    if (rcp_it[i].a.area != 'D') return 1;
    while (i + n < rcp_ni && n < MB_MAXWORDS && rcp_it[i + n].a.area == 'D' && rcp_it[i + n].a.n == rcp_it[i].a.n + n) n++;
    return n;
}

/* Again and again until the PLC answers or the time is up. >0 = done, else an MB_ code. */
#define RCP_TRY(call) ({ int e_; while ((e_ = (call)) <= 0 && e_ > MB_EXC(0) && now_ms() < until) if (e_ == MB_NOLINK) usleep(50000); e_; })
#define RCP_ERR(e) ((e) <= MB_EXC(0) ? RCP_REFUSED : RCP_NO_ANSWER)

HK void rcp_task(int fd)
{
    long long t0 = now_ms(), until = t0 + RCP_SEND_MS;
    static int one_by_one;                               /* this PLC does not know FC16 */
    int e, num = rcp_numreg;
    if (num >= 0 && (e = RCP_TRY(mb_write(fd, (HkWrite){ { 'D', num }, 0, 0 }, 1))) <= 0) { rcp_done(RCP_ERR(e), -1, 0, t0); return; }
    for (int i = 0, n; i < rcp_ni; i += n) {
        uint16_t w[MB_MAXWORDS];
        n = rcp_run(i);
        for (int k = 0; k < n; k++) w[k] = (uint16_t)rcp_out[i + k];
        if (n > 1 && !one_by_one) {
            e = RCP_TRY(mb_write_words(fd, rcp_it[i].a.n, n, w));
            if (e > 0) continue;
            if (e != MB_EXC(1)) { rcp_done(RCP_ERR(e), i, 1, t0); return; }
            one_by_one = 1;
            printf("recipe: the PLC does not take blocks (FC16), the values go one by one\n");
        }
        for (int k = 0; k < n; k++)
            if ((e = RCP_TRY(mb_write(fd, (HkWrite){ rcp_it[i + k].a, rcp_out[i + k], 0 }, 1))) <= 0) { rcp_done(RCP_ERR(e), i + k, 1, t0); return; }
    }
    for (int i = 0, n; i < rcp_ni; i += n) {
        n = rcp_run(i);
        if ((e = RCP_TRY(mb_read(fd, rcp_it[i].a.area, rcp_it[i].a.n, n))) <= 0) { rcp_done(RCP_ERR(e), i, 1, t0); return; }
        for (int k = 0; k < n; k++) {
            int v = 0;
            if (rcp_it[i].a.area == 'D') get_word(rcp_it[i + k].a.n, &v, 1); else get_bit(rcp_it[i].a, &v);
            if (v != rcp_out[i + k]) {
                printf("recipe: %s is %d in the PLC, not %d\n", rcp_it[i + k].label, v, rcp_out[i + k]);
                rcp_done(RCP_DIFFERENT, i + k, 1, t0);
                return;
            }
        }
    }
    if (num >= 0 && (e = RCP_TRY(mb_write(fd, (HkWrite){ { 'D', num }, rcp_st.recipe + 1, 0 }, 1))) <= 0) { rcp_done(RCP_ERR(e), -1, 1, t0); return; }
    if (num >= 0) mb_read(fd, 'D', num, 1);
    rcp_done(RCP_OK, 0, 0, t0);
}

/* 0 = started. -1 = one is still being sent. */
HK int recipe_send(int r)
{
    if (r < 0 || r >= rcp_nr) return -1;
    pthread_mutex_lock(&rcp_mx);
    int busy = rcp_st.state == RCP_SENDING;
    if (!busy) {
        rcp_st = (HkRcpState){ .state = RCP_SENDING, .recipe = r };
        memcpy(rcp_out, rcp_val[r], sizeof rcp_out);
    }
    pthread_mutex_unlock(&rcp_mx);
    if (busy) return -1;
    printf("recipe: sending %d\n", r + 1);
    if (plc_local) {                                     /* no PLC: into the panel's own memory */
        for (int i = 0; i < rcp_ni; i++) put_value(rcp_it[i].a, rcp_out[i]);
        if (rcp_numreg >= 0) put_value((Addr){ 'D', rcp_numreg }, r + 1);
        rcp_done(RCP_OK, 0, 0, now_ms());
    } else while (plc_run(rcp_task) < 0) usleep(1000);   /* another task is just ending */
    return 0;
}

/* What the PLC holds now, as the last poll read it. Which recipe: 1 and up, 0 = none or half of
 * one, -1 = not known (no answer). And does it hold exactly the values of recipe r: 1, 0, -1. */
HK int recipe_loaded(void)
{
    int v;
    return rcp_numreg >= 0 && get_word(rcp_numreg, &v, 1) ? v : -1;
}
HK int recipe_plc_value(int i, int *v) { return rcp_it[i].a.area == 'D' ? get_word(rcp_it[i].a.n, v, 1) : get_bit(rcp_it[i].a, v); }
HK int recipe_in_plc(int r)
{
    int same = 1;
    for (int i = 0, v; i < rcp_ni; i++) {
        if (!recipe_plc_value(i, &v)) return -1;
        if (v != recipe_get(r, i)) same = 0;
    }
    return same;
}

/* Takes the PLC's values into recipe r. -1 = a value is not known or outside its limits, and
 * nothing was changed. Save it afterwards. */
HK int recipe_take(int r)
{
    int v[RCP_MAXITEM];
    if (r < 0 || r >= rcp_nr) return -1;
    for (int i = 0; i < rcp_ni; i++)
        if (!recipe_plc_value(i, &v[i]) || v[i] < rcp_it[i].min || v[i] > rcp_it[i].max) return -1;
    for (int i = 0; i < rcp_ni; i++) recipe_set(r, i, v[i]);
    return 0;
}

/* In setup(). number_register: a D register, or -1 for none. Reads the recipes from the flash;
 * without any, every recipe starts with the items' first values and the names 1, 2, 3 ...
 * recipe_health() then says whether there were none or they could not be read. */
HK int recipe_start(const HkRcpItem *items, int n, int recipes, int number_register)
{
    if (n < 1 || n > RCP_MAXITEM || recipes < 1 || recipes > RCP_MAX) { fprintf(stderr, "recipe: 1 to %d items, 1 to %d recipes\n", RCP_MAXITEM, RCP_MAX); return -1; }
    for (int i = 0; i < n; i++)
        if (!rcp_clean(items[i].label) || items[i].first < items[i].min || items[i].first > items[i].max ||
            (items[i].a.area != 'D' && (items[i].a.area != 'M' || items[i].min < 0 || items[i].max > 1)) ||
            items[i].min < -32768 || items[i].max > 32767) { fprintf(stderr, "recipe: item %d (%s) is not valid\n", i + 1, items[i].label); return -1; }
    rcp_it = items; rcp_ni = n; rcp_nr = recipes; rcp_numreg = number_register;
    rcp_val = calloc((size_t)recipes, sizeof *rcp_val);
    rcp_nm = calloc((size_t)recipes, sizeof *rcp_nm);
    size_t max = rcp_text_max() * 2;
    char *s = malloc(max);
    if (!rcp_val || !rcp_nm || !s) { fprintf(stderr, "recipe: out of memory\n"); return -1; }
    for (int r = 0; r < recipes; r++) {
        snprintf(rcp_nm[r], RCP_NAME, "%d", r + 1);
        for (int i = 0; i < n; i++) rcp_val[r][i] = items[i].first;
    }
    int len = store_load("recipes", s, max), got = len < 0 ? -1 : rcp_parse(s);
    rcp_health = len == -1 ? RCP_KEPT : got < 0 ? RCP_LOST : store_older ? RCP_OLDER : RCP_KEPT;
    if (got >= 0) printf("recipe: %d recipes of %d values from the flash\n", got, n);
    else printf("recipe: %s, %d recipes with the first values\n", len == -1 ? "none on the flash" : "those on the flash cannot be read", recipes);
    free(s);
    return 0;
}

#endif
