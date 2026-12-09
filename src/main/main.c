#include <inkview.h>

#include "ui/inkview/recap_screen.h"

/* Static: the screen holds the session and two reports (a few KB). */
static recap_screen g_screen;

static int recap_handler(int type, int par1, int par2)
{
    if (type == EVT_INIT) {
        recap_screen_init(&g_screen);
        return 1;
    }

    if (type == EVT_SHOW || type == EVT_REPAINT) {
        recap_screen_show(&g_screen);
        return 1;
    }

    /* Not consumed: the firmware may act on them too. */
    if (type == EVT_BACKGROUND) {
        recap_screen_background(&g_screen);
        return 0;
    }

    if (type == EVT_FOREGROUND) {
        recap_screen_foreground(&g_screen);
        return 0;
    }

    /* Dark mode switched on or off: the covers are drawn the other way round. */
    if (type == EVT_SCREEN_INVERSION_MODE_CHANGED) {
        recap_screen_inversion_changed(&g_screen);
        return 0;
    }

    if (type == EVT_POINTERDOWN) {
        return recap_screen_pointer_down(&g_screen, par1, par2);
    }

    if (type == EVT_POINTERUP) {
        return recap_screen_pointer_up(&g_screen, par1, par2);
    }

    if (type == EVT_KEYUP) {
        return recap_screen_key_up(&g_screen, par1);
    }

    if (type == EVT_EXIT) {
        recap_screen_destroy(&g_screen);
        return 1;
    }

    return 0;
}

int main(void)
{
    InkViewMain(recap_handler);
    return 0;
}
