/*
 * autosafe.c - Plugin Fix Mode > Auto Safe Mode (v1.2.5)
 *
 * Before v1.2.5 this was a plain ON/OFF row in Settings. Now it opens a
 * screen that says what Auto Safe Mode does before the user changes it.
 */

#include <psp2/ctrl.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include "display.h"
#include "recovery_installer.h"
#include "autosafe.h"

#define AUTOSAFE_OFF_FLAG "ur0:tai/autosafe_off"

int autosafe_is_on(void) {
    SceIoStat st;
    return sceIoGetstat(AUTOSAFE_OFF_FLAG, &st) < 0;
}

void autosafe_set(int on) {
    if (on) {
        sceIoRemove(AUTOSAFE_OFF_FLAG);
    } else {
        SceUID fd = sceIoOpen(AUTOSAFE_OFF_FLAG, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
        if (fd >= 0) sceIoClose(fd);
    }
}

static int pressed(SceCtrlData *now, SceCtrlData *old, unsigned int b) {
    return (now->buttons & b) && !(old->buttons & b);
}

/* Each row fits the 55-character screen width */
static const char *const ABOUT[] = {
    "What it does:",
    "If 3 boots in a row never reach the home screen",
    "(a crash, a freeze or a reboot loop), the next boot",
    "turns your plugins off so the Vita can start again.",
    "",
    "It keeps HENkaku, your storage plugin (SD2Vita)",
    "and this app's boot plugins on, and first saves",
    "your config as config.txt.before_safemode.",
    "",
    "Undo: Plugin Fix Mode > Undo Safe Mode.",
};
#define ABOUT_N ((int)(sizeof(ABOUT) / sizeof(ABOUT[0])))

void autosafe_screen_run(void) {
    int installed = recovery_installer_is_installed();
    SceCtrlData old, now;
    sceCtrlPeekBufferPositive(0, &old, 1);       /* held buttons are not presses */

    while (1) {
        int on = autosafe_is_on();

        display_start();
        display_clear(COLOR_BG);
        display_rect(0, 0, SCREEN_W, TITLE_LINE, COLOR_TITLE_BG);
        display_app_title(6);
        display_text(MENU_X, 26, COLOR_DIM, "Plugin Fix Mode > Auto Safe Mode");
        display_hline(0, TITLE_LINE, SCREEN_W, COLOR_GREEN);

        int y = TITLE_H + 10;
        display_text(MENU_X, y, on ? COLOR_GREEN : COLOR_YELLOW,
                     on ? "Auto Safe Mode is ON" : "Auto Safe Mode is OFF");
        y += LINE_H + 12;

        for (int i = 0; i < ABOUT_N; i++, y += LINE_H)
            display_text(MENU_X, y, i == 0 ? COLOR_TEXT : COLOR_DIM, ABOUT[i]);

        y += 12;
        if (!installed) {
            display_text(MENU_X, y, COLOR_YELLOW, "Boot Recovery is not installed, so it cannot");
            display_text(MENU_X, y + LINE_H, COLOR_YELLOW, "run yet: Advanced > Boot Recovery > Install.");
        }

        display_rect(0, FOOTER_Y, SCREEN_W, SCREEN_H - FOOTER_Y, COLOR_TITLE_BG);
        display_hline(0, FOOTER_LINE, SCREEN_W, COLOR_GREEN);
        display_text(MENU_X, FOOTER_Y + 7, COLOR_DIM,
                     on ? "[X] Turn OFF   [O] Back" : "[X] Turn ON   [O] Back");
        display_end();

        sceCtrlPeekBufferPositive(0, &now, 1);
        if (pressed(&now, &old, SCE_CTRL_CROSS)) autosafe_set(!on);
        if (pressed(&now, &old, SCE_CTRL_CIRCLE)) break;
        old = now;
    }
}
