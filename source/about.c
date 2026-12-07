/*
 * about.c - Settings > About & Credits (v1.2.6)
 *
 * What the app does, and who made the plugins and databases the Cheat
 * Manager installs (their work, not this app's). One long page: Up / Down
 * scroll (hold to keep going), Left / Right a page at a time, O goes back.
 *
 * Line kinds (first character): '#' heading, '>' link / dim, ' ' or text
 * normal, "" blank. Keep lines at 56 characters or less (16 px font).
 */
#include <psp2/ctrl.h>
#include <stdio.h>
#include <string.h>
#include "display.h"
#include "nav.h"
#include "version.h"
#include "about.h"

static const char *const L[] = {
    "#PS Vita Recovery Menu",
    "Made by DrinkingSubset.",
    "A recovery and repair tool for hacked PS Vitas",
    "(HENkaku / h-encore / Enso), in the spirit of the PSP's",
    "M33 recovery menu. Hold R at power-on to open it even",
    "when the home screen won't start (Boot Recovery).",
    ">github.com/DrinkingSubset/PS-Vita-Recovery-Menu-Project",
    "",
    "#What it does",
    "- Plugins: turn taiHEN plugins on / off, with backups.",
    "- Plugin Fix Mode: Safe Mode, Undo, Auto Safe Mode",
    "  (gets the Vita out of a plugin boot loop by itself).",
    "- Restore / Unbrick: config and database repairs.",
    "- Sony Recovery: the Vita's own recovery tools, with",
    "  a 60-second countdown before anything dangerous.",
    "- Boot Diagnostics: finds boot problems, saves a report.",
    "- System Info: model, firmware, battery, storage, RAM.",
    "- Home Screen Layout: back up and restore your icons.",
    "- Storage Manager: SD2Vita / memory card setup.",
    "- File Manager and FTP Server.",
    "- CPU Speed, Themes, Check for Updates.",
    "- Cheat Manager: Vita and PSP cheats, GTA LCS / VCS.",
    "",
    "#Cheat Manager credits",
    "The Cheat Manager only installs and switches on other",
    "people's work. All credit for these goes to them:",
    "",
    "VitaCheat plugin: the FinalCheat team (PSVitaCheat)",
    "Vita cheat database: r0ah (maintainer), ShumnoT's",
    "  VitaCheatDatabase and dozens of code authors",
    ">  github.com/r0ah/vitacheat",
    "TempAR 1.6.4: raing3 (based on MKUltra / NitePR)",
    ">  github.com/raing3/tempar",
    "CWCheat 0.2.3: weltall. 6.20 / 6.60 build: Takka",
    ">  archive.org/details/cwcheat_23_620hen",
    "CWCheat-Database-Plus: Saramagrean and contributors",
    ">  github.com/Saramagrean/CWCheat-Database-Plus-",
    "CheatDevice Remastered: Freakler, with danssmnt,",
    "  NABN00B, Parik27 and other contributors",
    ">  github.com/Freakler/CheatDeviceRemastered",
    "CheatDevice UserScripts: Freakler and the community",
    ">  github.com/Freakler/CheatDeviceRemastered-UserScripts",
    "Remastered Controls (GTA): TheOfficialFloW (TheFloW)",
    ">  github.com/TheOfficialFloW/RemasteredControls",
    "GTA Native Resolution: TheOfficialFloW (TheFloW),",
    "  thanks to Kabuto_Kun for prior research",
    ">  github.com/TheOfficialFloW/GTANativeRes",
    "camera_patch_lite: Freakler",
    ">  github.com/Freakler/psp-camera_patch_lite",
    "",
    "#Built on",
    "HENkaku, taiHEN and Enso: Team Molecule (yifanlu,",
    "  Davee, Proxima, xyz). taiHEN updates: cuevavirus.",
    "Adrenaline and VitaShell: TheOfficialFloW.",
    "VitaSDK: the VitaSDK team and contributors.",
    "Mbed TLS: the Mbed TLS contributors (Apache 2.0).",
    "zlib: Jean-loup Gailly and Mark Adler.",
    "Retro font: the pspsdk developers (BSD licence).",
    "",
    "#Thanks",
    "Everyone in the PSP and Vita homebrew scenes, the",
    "testers who reported problems, and the guides at",
    "vita.hacks.guide. Full list: README on GitHub.",
    "Licences: THIRD_PARTY_NOTICES.txt in the download.",
};
#define NL ((int)(sizeof(L) / sizeof(L[0])))

static int pressed(const SceCtrlData *n, const SceCtrlData *o, unsigned int b) {
    return (n->buttons & b) && !(o->buttons & b);
}

void about_screen_run(void) {
    const int top_y = TITLE_H + 10;
    const int vis = (FOOTER_Y - 6 - top_y) / LINE_H;
    const int max_top = NL > vis ? NL - vis : 0;
    int top = 0;
    SceCtrlData old, now;
    do { sceCtrlPeekBufferPositive(0, &old, 1); } while (old.buttons);
    while (1) {
        display_start();
        display_clear(COLOR_BG);
        display_rect(0, 0, SCREEN_W, TITLE_LINE, COLOR_TITLE_BG);
        display_app_title(6);
        display_text(MENU_X, 26, COLOR_DIM, "Settings > About & Credits");
        display_hline(0, TITLE_LINE, SCREEN_W, COLOR_GREEN);

        for (int i = 0; i < vis && top + i < NL; i++) {
            const char *s = L[top + i];
            int y = top_y + i * LINE_H;
            if (s[0] == '#') {
                char t[80];
                if (top + i == 0) snprintf(t, sizeof(t), "%s v%s", s + 1, APP_VERSION);
                else              snprintf(t, sizeof(t), "%s", s + 1);
                display_text(MENU_X, y, COLOR_YELLOW, t);
            } else if (s[0] == '>') {
                display_text(MENU_X, y, COLOR_DIM, s + 1);
            } else if (s[0]) {
                display_text(MENU_X, y, COLOR_TEXT, s);
            }
        }
        /* where you are in the page */
        if (max_top > 0) {
            int h = FOOTER_Y - 6 - top_y;
            int bar = h * vis / NL;
            int pos = (h - bar) * top / max_top;
            display_rect(SCREEN_W - 10, top_y, 4, h, COLOR_TITLE_BG);
            display_rect(SCREEN_W - 10, top_y + pos, 4, bar, COLOR_GREEN);
        }

        display_rect(0, FOOTER_Y, SCREEN_W, SCREEN_H - FOOTER_Y, COLOR_TITLE_BG);
        display_hline(0, FOOTER_LINE, SCREEN_W, COLOR_GREEN);
        display_text(MENU_X, FOOTER_Y + 7, COLOR_DIM, "[Up/Down] Scroll  [Left/Right] Page  [O] Back");
        display_end();

        sceCtrlPeekBufferPositive(0, &now, 1);
        if (nav_repeat(&now, &old, SCE_CTRL_DOWN)  && top < max_top) top++;
        if (nav_repeat(&now, &old, SCE_CTRL_UP)    && top > 0)       top--;
        if (nav_repeat(&now, &old, SCE_CTRL_RIGHT)) { top += vis - 1; if (top > max_top) top = max_top; }
        if (nav_repeat(&now, &old, SCE_CTRL_LEFT))  { top -= vis - 1; if (top < 0) top = 0; }
        if (pressed(&now, &old, SCE_CTRL_CIRCLE) || pressed(&now, &old, SCE_CTRL_CROSS)) break;
        old = now;
    }
    do { sceCtrlPeekBufferPositive(0, &old, 1); } while (old.buttons);
}
