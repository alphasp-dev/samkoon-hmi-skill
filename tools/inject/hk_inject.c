/*
 * hk_inject.c - write a tap or a drag into the touch device, for tests.
 *
 *   hk_inject --tap X Y
 *   hk_inject --drag X1 Y1 X2 Y2
 *
 * Every kit app does the same with its own --tap / --drag. This one exists so that
 * tools/Test-HmiApp.ps1 can tap whatever is on the screen, including a program that is not
 * a kit app or is broken. It takes screen pixels, runs the unit's /etc/pointercal backwards
 * and writes raw events into /dev/input/event0; it never opens the screen when a calibration
 * file exists.
 *
 *   build:  .\build.ps1 tools\inject\hk_inject.c
 */
#include "../../kit/hk.h"

int main(int argc, char **argv)
{
    hk_name = "hk_inject";
    load_calibration();
    if (argc > 1 && (!strcmp(argv[1], "--tap") || !strcmp(argv[1], "--drag"))) return touch_inject(argc, argv);
    fprintf(stderr, "usage: hk_inject --tap X Y | --drag X1 Y1 X2 Y2\n");
    return 2;
}
