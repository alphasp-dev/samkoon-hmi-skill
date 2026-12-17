/*
 * hk_base.h - includes, colours and the clock shared by every hmikit header.
 *
 * hmikit is header-only C. An app is ONE .c file that includes "hk.h": build.ps1 compiles one
 * source file, statically, with the toolchain SKTool ships. Everything in the kit is `static`,
 * so there is nothing to link, and a function an app does not call costs nothing.
 */
#ifndef HK_BASE_H
#define HK_BASE_H

#ifndef _GNU_SOURCE
#define _GNU_SOURCE        /* posix_openpt, ptsname (the simulated PLC) */
#endif
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/serial.h>

/* Kit functions and globals: file-local, and no warning when an app leaves one unused. */
#define HK static __attribute__((unused))

#define RGB(r, g, b) (0xFF000000u | ((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))

/* The palette: dark steel steps and ONE accent. Teal marks state only (a bit that is ON, the
 * live link, a value past its HIGH mark, flow in a pipe); everything else is steel. These are
 * Factonation's colours; define C_PAGE and the rest before including hk.h to restyle. */
#ifndef C_PAGE
#define C_PAGE  RGB(0x15, 0x16, 0x19)   /* page */
#define C_WELL  RGB(0x0E, 0x0F, 0x11)   /* value wells, pipe bores: darker than the page */
#define C_GHOST RGB(0x20, 0x22, 0x26)   /* unlit 7-segment */
#define C_S50   RGB(0x1B, 0x1C, 0x1F)   /* panel */
#define C_S100  RGB(0x22, 0x23, 0x27)   /* key */
#define C_S200  RGB(0x2D, 0x2E, 0x33)   /* line, pressed */
#define C_S300  RGB(0x48, 0x4A, 0x50)   /* edge */
#define C_S400  RGB(0x7C, 0x7F, 0x88)   /* muted text */
#define C_S500  RGB(0x93, 0x96, 0xA0)
#define C_TEXT  RGB(0xE9, 0xEA, 0xEC)
#define C_T300  RGB(0x5E, 0xEA, 0xD4)
#define C_T400  RGB(0x2D, 0xD4, 0xBF)
#define C_T500  RGB(0x14, 0xB8, 0xA6)
#define C_T900  RGB(0x13, 0x4E, 0x4A)
#define C_T950  RGB(0x04, 0x2F, 0x2E)
#define C_A400  RGB(0xF8, 0x71, 0x71)   /* red is for alarms only: text, */
#define C_A700  RGB(0xB9, 0x1C, 0x1C)   /* ... a button, */
#define C_A900  RGB(0x5F, 0x17, 0x17)   /* ... the band behind it */
#endif

HK const char *hk_name = "hmikit";     /* program name for log lines; hk_main() sets it */

/* Milliseconds since boot (CLOCK_MONOTONIC = the uptime on these units). */
HK long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

HK double clampd(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }

#endif
