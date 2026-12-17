/*
 * hk_store.h - small files on the panel's flash that survive a power cut.
 *
 *   store_save("recipes", text, len);             0, or -1 (errno)
 *   store_load("recipes", buf, sizeof buf);       the length; -1 = there is none, -2 = it is damaged
 *
 * The files are /user_data/hmikit/<app>.<name>. A save writes a new file, puts it on the flash
 * (fsync) and only then gives it the real name, so after a power cut the old content is there or
 * the new one, never a mix. The content before the last save stays as <name>.bak and is used
 * when the file itself is damaged (it ends in a checksum): store_older is 1 then, and the person at
 * the panel should hear of it, because the last change is gone. The damaged file is kept as
 * <name>.damaged.
 *
 * A save waits for the flash (2 to 3 ms for five recipes on an SK-102QS-G, longer when the flash is
 * busy), so call it for a button, not in every tick().
 */
#ifndef HK_STORE_H
#define HK_STORE_H
#include "hk_base.h"
#include <sys/stat.h>

#ifndef HK_STORE_DIR
#define HK_STORE_DIR "/user_data/hmikit"
#endif

HK uint32_t store_crc(uint32_t c, const void *data, size_t n)      /* CRC-32; start with c = 0 */
{
    const uint8_t *p = data;
    c = ~c;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++) c = c >> 1 ^ (0xEDB88320u & -(c & 1));
    }
    return ~c;
}

HK const char *store_path(const char *name, char *s, size_t n)
{
    snprintf(s, n, HK_STORE_DIR "/%s.%s", hk_name, name);
    return s;
}

/* The folder, and its own entry on the flash: without the second a new name can be lost. */
HK int store_dir(void)
{
    if (mkdir(HK_STORE_DIR, 0755) < 0 && errno != EEXIST) return -1;
    return open(HK_STORE_DIR, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
}

HK int store_write(int fd, const void *data, size_t n)
{
    const char *p = data;
    while (n > 0) {
        ssize_t w = write(fd, p, n);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return -1;
        p += w; n -= (size_t)w;
    }
    return 0;
}

#define STORE_TAIL 16          /* "#crc32=01234567\n" */

HK int store_older;            /* the last store_load() had to take the content before the last save */

HK int store_save(const char *name, const void *data, size_t len)
{
    char path[128], tmp[136], bak[136], old[136], tail[STORE_TAIL + 1];
    int e = 0, dir = store_dir();
    if (dir < 0) { e = errno; goto out; }
    store_path(name, path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    snprintf(bak, sizeof bak, "%s.bak", path);
    snprintf(old, sizeof old, "%s.old", path);
    snprintf(tail, sizeof tail, "#crc32=%08x\n", store_crc(0, data, len));
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) e = errno;
    else {
        if (store_write(fd, data, len) < 0 || store_write(fd, tail, STORE_TAIL) < 0 || fsync(fd) < 0) e = errno;
        if (close(fd) < 0 && !e) e = errno;
        if (!e) {
            unlink(old);                                          /* there is a .bak at every moment */
            if (link(path, old) == 0 ? rename(old, bak) < 0 : errno != ENOENT) printf("store: no backup of %s: %s\n", path, strerror(errno));
            if (rename(tmp, path) < 0) e = errno;
            else if (fsync(dir) < 0) e = errno;
        }
        if (e) unlink(tmp);
    }
    close(dir);
out:
    if (e) { printf("store: %s was not saved: %s\n", name, strerror(e)); errno = e; return -1; }
    return 0;
}

HK int store_read(const char *path, char *buf, size_t size)        /* size includes room for the end and a 0 */
{
    int fd = open(path, O_RDONLY | O_CLOEXEC), n = 0;
    if (fd < 0) return -1;
    for (ssize_t r; n < (int)size - 1 && (r = read(fd, buf + n, size - 1 - (size_t)n)) > 0; ) n += (int)r;
    close(fd);
    unsigned crc;
    buf[n] = 0;
    if (n < STORE_TAIL || sscanf(buf + n - STORE_TAIL, "#crc32=%08x", &crc) != 1 || store_crc(0, buf, (size_t)n - STORE_TAIL) != crc) {
        printf("store: %s is damaged\n", path);
        return -2;
    }
    n -= STORE_TAIL;
    buf[n] = 0;
    return n;
}

HK int store_load(const char *name, char *buf, size_t size)
{
    char path[128], bak[136], dmg[136];
    store_path(name, path, sizeof path);
    store_older = 0;
    int was = store_read(path, buf, size), n;
    if (was >= 0) return was;
    snprintf(bak, sizeof bak, "%s.bak", path);
    snprintf(dmg, sizeof dmg, "%s.damaged", path);
    if (was == -2) rename(path, dmg);                             /* or the next save would put it over the .bak */
    n = store_read(bak, buf, size);
    if (n >= 0) { store_older = 1; printf("store: using the copy before the last save, %s\n", bak); return n; }
    return was == -2 || n == -2 ? -2 : -1;
}

#endif
