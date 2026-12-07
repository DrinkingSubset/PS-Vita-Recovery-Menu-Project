/*
 * danger.c - 60-second confirmation for dangerous actions (v1.2.6)
 */
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <stdio.h>
#include "display.h"
#include "danger.h"

#define MAX_LINES 11

static int pressed(const SceCtrlData *now, const SceCtrlData *old, unsigned int b) {
    return (now->buttons & b) && !(old->buttons & b);
}

int danger_confirm(const char *title, const char *const *lines, int n) {
    if (n > MAX_LINES) n = MAX_LINES;

    SceCtrlData old, now;
    do { sceCtrlPeekBufferPositive(0, &old, 1); } while (old.buttons);

    SceUInt64 start = sceKernelGetProcessTimeWide();
    int armed = 0;              /* X was seen released after the countdown */

    while (1) {
        SceUInt64 el = sceKernelGetProcessTimeWide() - start;
        int left = DANGER_SECONDS - (int)(el / 1000000);
        if (left < 0) left = 0;

        display_start();
        display_clear(COLOR_BG);
        display_rect(0, 0, SCREEN_W, TITLE_LINE, COLOR_TITLE_BG);
        display_app_title(6);
        display_text(MENU_X, 26, COLOR_RED, title);
        display_hline(0, TITLE_LINE, SCREEN_W, COLOR_GREEN);

        /* warning box */
        int y  = TITLE_H + 8;
        int bx = MENU_X - 8, bw = SCREEN_W - bx * 2;
        int bh = LINE_H * (n + 1) + 12;
        display_rect(bx, y, bw, bh, RGBA8(60, 0, 0, 255));
        display_rect(bx, y, bw, 3, RGBA8(200, 0, 0, 255));
        display_text(MENU_X, y + 6, COLOR_YELLOW, "!! DANGER - READ THIS BEFORE YOU CONTINUE !!");
        for (int i = 0; i < n; i++)
            display_text(MENU_X, y + 6 + LINE_H * (i + 1), COLOR_TEXT, lines[i]);
        y += bh + 14;

        /* countdown */
        char buf[64];
        if (left > 0) {
            snprintf(buf, sizeof(buf), "X unlocks in %d second%s.", left, left == 1 ? "" : "s");
            display_text(MENU_X, y, COLOR_YELLOW, buf);
            int barw = SCREEN_W - MENU_X * 2;
            int done = (int)((el > (SceUInt64)DANGER_SECONDS * 1000000)
                             ? barw : (long long)barw * (long long)el / (DANGER_SECONDS * 1000000LL));
            display_rect(MENU_X, y + LINE_H + 4, barw, 10, COLOR_TITLE_BG);
            display_rect(MENU_X, y + LINE_H + 4, done, 10, COLOR_YELLOW);
            display_text(MENU_X, y + LINE_H * 2 + 4, COLOR_DIM,
                         "Take this time to be sure. O cancels at any time.");
        } else {
            display_text(MENU_X, y, COLOR_GREEN, "[X] I understand - go ahead");
            display_text(MENU_X, y + LINE_H, COLOR_RED, "[O] Cancel");
        }

        display_rect(0, FOOTER_Y, SCREEN_W, SCREEN_H - FOOTER_Y, COLOR_TITLE_BG);
        display_hline(0, FOOTER_LINE, SCREEN_W, COLOR_GREEN);
        display_text(MENU_X, FOOTER_Y + 7, COLOR_DIM,
                     left > 0 ? "[X] Locked (countdown)    [O] Cancel"
                              : "[X] Confirm    [O] Cancel");
        display_end();

        sceCtrlPeekBufferPositive(0, &now, 1);
        if (pressed(&now, &old, SCE_CTRL_CIRCLE)) {
            do { sceCtrlPeekBufferPositive(0, &old, 1); } while (old.buttons);
            return 0;
        }
        if (left == 0) {
            if (!(now.buttons & SCE_CTRL_CROSS)) armed = 1;
            else if (armed && pressed(&now, &old, SCE_CTRL_CROSS)) {
                do { sceCtrlPeekBufferPositive(0, &old, 1); } while (old.buttons);
                return 1;
            }
        }
        old = now;
    }
}
