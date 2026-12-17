/*
 * hk_usb.h - a USB stick: is one in, and write a file to it without freezing the screen.
 *
 *   usb_start();                                  in setup()
 *   HkUsb u; usb_state(&u);                       in tick(): what to show
 *   usb_export("LOG", my_writer, arg);            from a button: starts, returns at once
 *   usb_import("RECIPE.csv", my_reader, arg);     the other way: reads that file from the stick
 *
 * The unit's own hotplug script mounts a FAT32 stick at /tmp/udisk when it goes in and removes
 * the folder when it comes out (exFAT and NTFS sticks are not mounted). Everything here runs on
 * one thread of its own, because a write to a stick can take seconds.
 *
 * The stick is kept READ-ONLY except while a file is being written, so it can be pulled at any
 * moment but that one.
 *
 * A file is written under a temporary name and gets its real one only when it is complete and
 * on the stick: a name ending in .part is an export that was cut short. An existing file is
 * never replaced; the new one gets _2, _3 ...
 */
#ifndef HK_USB_H
#define HK_USB_H
#include "hk_base.h"
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

#ifndef USB_DIR
#define USB_DIR "/tmp/udisk"
#endif

enum { USB_NONE, USB_READY, USB_BUSY, USB_DONE, USB_FAILED };
typedef struct {
    int state;                      /* USB_NONE ... USB_FAILED; DONE and FAILED stay until the next export or until the stick is pulled */
    long long free_mb;              /* free space when the stick went in, and after each export */
    char file[64];                  /* DONE: the file's name on the stick */
    long long bytes;                /* DONE: its size */
    int error;                      /* FAILED: an errno; ENODEV = the stick was pulled; an import:
                                     * ENOENT = no such file, EINVAL = the reader refused it */
    int import;                     /* BUSY, DONE, FAILED: 1 = of an import, 0 = of an export */
} HkUsb;

/* Writes the whole file to f. Return 0; or -1 to give up (the file is removed). */
typedef int (*HkUsbWriter)(FILE *f, void *arg);
/* Reads the whole file. Return 0; or -1 to refuse it, having changed nothing. */
typedef int (*HkUsbReader)(FILE *f, void *arg);

HK pthread_mutex_t usb_mx = PTHREAD_MUTEX_INITIALIZER;
HK HkUsb usb_st;
HK struct { int due, import; char name[40]; HkUsbWriter fn; void *arg; } usb_job;

HK void usb_state(HkUsb *out)
{
    pthread_mutex_lock(&usb_mx);
    *out = usb_st;
    pthread_mutex_unlock(&usb_mx);
}

/* Starts an export to NAME_20261217_134500.csv (the unit's clock). 0 = started; -1 = no stick,
 * or an export is already running. fn runs on the USB thread: what it reads needs a lock. */
HK int usb_ask(const char *name, HkUsbWriter fn, void *arg, int import)
{
    int r = -1;
    pthread_mutex_lock(&usb_mx);
    if (usb_st.state != USB_NONE && usb_st.state != USB_BUSY) {
        snprintf(usb_job.name, sizeof usb_job.name, "%s", name);
        usb_job.fn = fn; usb_job.arg = arg; usb_job.due = 1;
        usb_job.import = usb_st.import = import;
        usb_st.state = USB_BUSY;
        r = 0;
    }
    pthread_mutex_unlock(&usb_mx);
    return r;
}

HK int usb_export(const char *name, HkUsbWriter fn, void *arg) { return usb_ask(name, fn, arg, 0); }

/* Reads a file in the stick's top folder, by its exact name. The stick stays read-only. */
HK int usb_import(const char *file, HkUsbReader fn, void *arg) { return usb_ask(file, fn, arg, 1); }

/* The folder alone proves nothing: without a stick a write there would fill the unit's RAM. */
HK int usb_mounted(void)
{
    char s[512];
    int yes = 0;
    FILE *f = fopen("/proc/mounts", "r");
    if (!f) return 0;
    while (!yes && fgets(s, sizeof s, f)) yes = strstr(s, " " USB_DIR " ") != NULL;
    fclose(f);
    return yes;
}

HK int usb_remount(int rw)
{
    return mount(NULL, USB_DIR, NULL, MS_REMOUNT | MS_RELATIME | (rw ? 0 : MS_RDONLY), NULL);
}

HK void usb_set(int state, int error)
{
    struct statvfs v;
    long long mb = statvfs(USB_DIR, &v) == 0 ? (long long)v.f_bavail * v.f_frsize / 1048576 : 0;
    pthread_mutex_lock(&usb_mx);
    usb_st.state = state;
    usb_st.error = error;
    usb_st.free_mb = state == USB_NONE ? 0 : mb;
    pthread_mutex_unlock(&usb_mx);
}

HK int usb_write(const char *name, HkUsbWriter fn, void *arg, char *done, size_t ndone, long long *bytes)
{
    char base[64], part[128], full[128];
    time_t now = time(NULL);
    struct tm tm;
    struct stat st;
    gmtime_r(&now, &tm);              /* the unit keeps local time in its clock (units/<model>.md) */
    int n = snprintf(base, sizeof base, "%s_", name);
    strftime(base + n, sizeof base - (size_t)n, "%Y%m%d_%H%M%S", &tm);
    snprintf(done, ndone, "%s.csv", base);
    snprintf(full, sizeof full, USB_DIR "/%s", done);
    for (int k = 2; stat(full, &st) == 0 && k < 100; k++) {
        snprintf(done, ndone, "%s_%d.csv", base, k);
        snprintf(full, sizeof full, USB_DIR "/%s", done);
    }
    snprintf(part, sizeof part, "%s.part", full);

    if (usb_remount(1) < 0) return errno;
    int e = 0, fd = open(part, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    FILE *f = fd < 0 ? NULL : fdopen(fd, "w");
    if (!f) { e = errno; if (fd >= 0) close(fd); }
    else {
        errno = 0;
        if (fn(f, arg) < 0) e = errno ? errno : EIO;
        if (!e && (fflush(f) != 0 || fsync(fd) < 0)) e = errno;     /* until here it may be in RAM only */
        *bytes = ftell(f);
        if (fclose(f) != 0 && !e) e = errno;
        if (!e && rename(part, full) < 0) e = errno;
        if (e) unlink(part);
    }
    sync();
    if (usb_remount(0) < 0 && !e) e = errno;          /* on the stick now, and safe to pull */
    if (!usb_mounted()) e = ENODEV;
    return e;
}

HK int usb_read(const char *name, HkUsbReader fn, void *arg, char *done, size_t ndone, long long *bytes)
{
    char full[128];
    snprintf(done, ndone, "%s", name);
    snprintf(full, sizeof full, USB_DIR "/%s", name);
    FILE *f = fopen(full, "rb");
    if (!f) return errno;
    int e = fn(f, arg) < 0 ? EINVAL : 0;
    if (ferror(f)) e = EIO;
    *bytes = ftell(f);
    fclose(f);
    return usb_mounted() ? e : ENODEV;
}

HK void *usb_thread(void *arg)
{
    int in = 0;
    (void)arg;
    for (;;) {
        int now = usb_mounted();
        if (now != in) {
            in = now;
            if (in && usb_remount(0) < 0) printf("usb: cannot make the stick read-only: %s\n", strerror(errno));
            usb_set(in ? USB_READY : USB_NONE, 0);
            printf("usb: stick %s\n", in ? "in" : "out");
        }
        pthread_mutex_lock(&usb_mx);
        int due = usb_job.due;
        usb_job.due = 0;
        pthread_mutex_unlock(&usb_mx);
        if (due) {
            char file[64] = "";
            long long bytes = 0, t0 = now_ms();
            int im = usb_job.import;
            int e = !in ? ENODEV : im ? usb_read(usb_job.name, usb_job.fn, usb_job.arg, file, sizeof file, &bytes)
                                      : usb_write(usb_job.name, usb_job.fn, usb_job.arg, file, sizeof file, &bytes);
            pthread_mutex_lock(&usb_mx);
            snprintf(usb_st.file, sizeof usb_st.file, "%s", file);
            usb_st.bytes = bytes;
            pthread_mutex_unlock(&usb_mx);
            usb_set(e ? USB_FAILED : USB_DONE, e);
            if (e) printf("usb: %s failed: %s\n", im ? "import" : "export", e == ENODEV ? "the stick was pulled" :
                          im && e == EINVAL ? "the file was refused" : strerror(e));
            else printf("usb: %s %s, %lld bytes in %lld ms\n", im ? "read" : "wrote", file, bytes, now_ms() - t0);
            in = usb_mounted();                       /* pulled meanwhile: keep the message, see a new stick */
        }
        usleep(300000);
    }
    return NULL;
}

HK int usb_start(void)
{
    pthread_t t;
    if (pthread_create(&t, NULL, usb_thread, NULL) != 0) { fprintf(stderr, "usb: no thread\n"); return -1; }
    pthread_detach(t);
    return 0;
}

#endif
