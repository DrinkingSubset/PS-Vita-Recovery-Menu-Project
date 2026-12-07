/*
 * sysinfo.c — System Information Screen
 *
 * Called every frame from menu_run(). scroll_y shifts all content upward.
 * Scroll is managed by menu.c (Up/Down d-pad), clamped to SYSINFO_MAX_SCROLL.
 */

#include <psp2/power.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/appmgr.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/io/stat.h>
#include <psp2/io/dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "sysinfo.h"
#include "compat.h"
#include "fs_policy.h"
#include "draw.h"
#include "menu.h"

/* ── Content area ────────────────────────────────────────────────────── */
#define CONTENT_TOP  (TITLE_H + 8)
#define CONTENT_BOT  FOOTER_Y          /* 514 */
#define CONTENT_H    (CONTENT_BOT - CONTENT_TOP)   /* 460px */
#define SCROLL_STEP  LINE_H            /* 24px per d-pad press */

/* ── Layout macros (all use local `y` which is pre-offset) ───────────── */

#define ROW(label, val, col) do { \
    if (y >= CONTENT_TOP && y < CONTENT_BOT) { \
        draw_text(MENU_X, y, COLOR_DIM, label); \
        draw_text(VAL_X,  y, col,       val);   \
    } \
    y += LINE_H; \
} while(0)

#define ROWF(label, col, ...) do { \
    char _rb[128]; \
    snprintf(_rb, sizeof(_rb), __VA_ARGS__); \
    ROW(label, _rb, col); \
} while(0)

#define ROWTEXT(text, col) do { \
    if (y >= CONTENT_TOP && y < CONTENT_BOT) \
        draw_text(MENU_X, y, col, text); \
    y += LINE_H; \
} while(0)

#define ROWTEXTINDENT(text, col) do { \
    if (y >= CONTENT_TOP && y < CONTENT_BOT) \
        draw_text(MENU_X + 16, y, col, text); \
    y += LINE_H; \
} while(0)

#define DIVIDER() do { \
    y += 4; \
    if (y >= CONTENT_TOP && y < CONTENT_BOT) \
        display_hline(MENU_X, y, SCREEN_W - MENU_X * 2, RGBA8(60,60,60,255)); \
    y += 8; \
} while(0)

#define SECTION(label) do { \
    if (y >= CONTENT_TOP && y < CONTENT_BOT) \
        draw_text(MENU_X, y, COLOR_DIM, label); \
    y += LINE_H; \
} while(0)

/* bytes -> tenths of a MB, rounded (v1.2.6) */
#define MB10(x) ((unsigned int)(((unsigned long long)(x) * 10 + 524288) / 1048576))

/* ── Battery lifetime formatter ──────────────────────────────────────── */
static void fmt_lifetime(char *out, int out_sz) {
    int mins = scePowerGetBatteryLifeTime();
    if (mins < 0) { snprintf(out, out_sz, "--:--"); return; }
    snprintf(out, out_sz, "%02dh %02dm", mins / 60, mins % 60);
}

/* ── Main draw ───────────────────────────────────────────────────────── */
void sysinfo_draw(void *font, int scroll_y) {
    draw_init(font);
    display_clear(COLOR_BG);

    /* ── Title bar (never scrolls) ── */
    display_rect(0, 0, SCREEN_W, TITLE_LINE, COLOR_TITLE_BG);
    display_app_title(6);
    draw_text(MENU_X, 26, COLOR_DIM,  "System Information");
    display_hline(0, TITLE_LINE, SCREEN_W, COLOR_GREEN);

    /* ── Clip region: mask above content top and below footer ── */
    /* We achieve clipping by only drawing rows whose y is within bounds.
     * The ROW/SECTION/DIVIDER macros all guard on (y >= CONTENT_TOP). */

    /* y starts at content top minus scroll offset */
    int y = CONTENT_TOP - scroll_y;

    /* ── SYSTEM ────────────────────────────────────────────────────── */

    ROW("Model:", compat_model_name(), COLOR_TEXT);

    /* Firmware — real version from os0 when readable, flag any mismatch */
    {
        char fwbuf[64];
        uint32_t fcol = COLOR_TEXT;
        if (g_compat.fw_from_os0) {
            if (g_compat.fw_reported[0] &&
                strcmp(g_compat.fw_reported, g_compat.fw_display) != 0) {
                snprintf(fwbuf, sizeof(fwbuf), "%s  (system reports %s)",
                         g_compat.fw_display, g_compat.fw_reported);
                fcol = COLOR_YELLOW;
            } else {
                snprintf(fwbuf, sizeof(fwbuf), "%s", g_compat.fw_display);
            }
        } else {
            snprintf(fwbuf, sizeof(fwbuf), "%s  (may be spoofed)",
                     g_compat.fw_display);
            fcol = COLOR_YELLOW;
        }
        ROW("Firmware:", fwbuf, fcol);
    }

    /* Exploit */
    {
        uint32_t col = COLOR_GREEN;
        if (!g_compat.has_enso &&
            (g_compat.fw_tier == FW_367_HENCORE  ||
             g_compat.fw_tier == FW_368_HENCORE  ||
             g_compat.fw_tier == FW_373_HENCORE2 ||
             g_compat.fw_tier == FW_374_HENCORE2))
            col = COLOR_YELLOW;
        if (!g_compat.has_enso && g_compat.fw_tier == FW_UNKNOWN)
            col = COLOR_RED;
        ROW("Exploit:", compat_exploit_name(), col);
    }

    /* Ensō */
    {
        const char *s;  uint32_t col;
        if (g_compat.has_enso) {
            s = "INSTALLED";               col = COLOR_GREEN;
        } else if (g_compat.enso_capable) {
            s = "Not installed";           col = COLOR_YELLOW;
        } else {
            s = "Not supported on this FW"; col = COLOR_DIM;
        }
        ROW("Enso:", s, col);
    }

    /* Motherboard */
    ROW("Motherboard:", g_compat.motherboard, COLOR_TEXT);

    DIVIDER();

    /* ── TAI CONFIG ────────────────────────────────────────────────── */

    ROWTEXT("Active tai config:", COLOR_DIM);
    ROWTEXTINDENT(g_compat.active_tai_config, COLOR_GREEN);

    if (g_compat.tai_config_count > 1) {
        ROWTEXT("WARNING: multiple tai configs detected:", COLOR_YELLOW);
        for (int i = 1; i < g_compat.tai_config_count; i++) {
            char line[80];
            snprintf(line, sizeof(line), "  %s", g_compat.tai_configs[i]);
            ROWTEXT(line, COLOR_DIM);
        }
    }

    if (g_compat.has_imc0)
        ROWTEXT("Note: imc0:tai/ loads before ur0:tai/ on 2000/PSTV",
                COLOR_YELLOW);

    DIVIDER();

    /* ── CLOCKS (live) ─────────────────────────────────────────────── */

    SECTION("-- Clocks --");
    ROWF("ARM CPU:", COLOR_TEXT, "%d MHz", scePowerGetArmClockFrequency());
    ROWF("Bus:",     COLOR_TEXT, "%d MHz", scePowerGetBusClockFrequency());
    {
        int gpu = scePowerGetGpuClockFrequency();
        if (gpu <= 0) gpu = scePowerGetGpuXbarClockFrequency();
        ROWF("GPU:", COLOR_TEXT, "%d MHz", gpu);
    }

    DIVIDER();

    /* ── BATTERY (live) ────────────────────────────────────────────── */

    SECTION("-- Battery --");
    {
        int pct  = scePowerGetBatteryLifePercent();
        int chg  = scePowerIsBatteryCharging();
        int mv   = scePowerGetBatteryVolt();
        /* v1.2.4: the value is degrees C x 100 (was divided by 10, so
         * 31.5 C showed as 315C) */
        int t100 = scePowerGetBatteryTemp();
        int neg  = t100 < 0;
        int ta   = neg ? -t100 : t100;
        ROWF("Battery:", pct > 20 ? COLOR_GREEN : COLOR_RED,
             "%d%%%s  %dmV  %s%d.%dC", pct, chg ? " [CHG]" : "", mv,
             neg ? "-" : "", ta / 100, (ta % 100) / 10);
    }
    {
        char lt[16]; fmt_lifetime(lt, sizeof(lt));
        ROWF("Lifetime:", COLOR_TEXT, "%s remaining", lt);
    }
    ROWF("Cycle count:", COLOR_TEXT, "%d", scePowerGetBatteryCycleCount());
    {
        int soh = scePowerGetBatterySOH();
        uint32_t col = soh >= 80 ? COLOR_GREEN :
                       soh >= 50 ? COLOR_YELLOW : COLOR_RED;
        ROWF("Health:", col, "%d%%", soh);
    }

    DIVIDER();

    /* ── MEMORY (live) ─────────────────────────────────────────────── */

    SECTION("-- Memory --");
    {
        /* v1.2.6: RAM used / available. Free sizes always come from
         * sceKernelGetFreeMemorySize. The totals (needed for "used") come
         * from the app's memory budget (system apps only), or else Sony's
         * fixed default budget for apps. */
        SceKernelFreeMemorySizeInfo mem;
        memset(&mem, 0, sizeof(mem));
        mem.size = sizeof(mem);
        sceKernelGetFreeMemorySize(&mem);

        SceAppMgrBudgetInfo b;
        memset(&b, 0, sizeof(b));
        b.size = sizeof(b);
        int have_budget = sceAppMgrGetBudgetInfo(&b) >= 0 && b.total_user_rw_mem > 0;

        unsigned int ram_free  = (unsigned int)mem.size_user;
        unsigned int vram_free = (unsigned int)mem.size_cdram;
        unsigned int ram_total = 0, vram_total = 0;
        if (have_budget) {
            ram_total  = b.total_user_rw_mem;
            vram_total = b.total_cdram_mem;
            if (b.extra_mem_allowed) ram_total += b.total_extra_mem;
            ram_free  = b.free_user_rw + (b.extra_mem_allowed ? b.free_extra_mem : 0);
            vram_free = b.free_cdram_mem;
        } else {
            /* Normal apps can't read their budget, so use Sony's fixed
             * default: 256 MiB main RAM (365 MiB in extended mode, which
             * this app does not ask for) and 112 MiB CDRAM. */
            ram_total  = (ram_free > (256u << 20)) ? (365u << 20) : (256u << 20);
            vram_total = 112u << 20;
        }

        if (ram_total > ram_free) {
            unsigned int used = ram_total - ram_free;
            int pct = (int)((unsigned long long)used * 100 / ram_total);
            ROWF("RAM used:", pct >= 90 ? COLOR_RED : pct >= 75 ? COLOR_YELLOW : COLOR_TEXT,
                 "%u.%u MB of %u.%u MB (%d%%)", MB10(used) / 10, MB10(used) % 10,
                 MB10(ram_total) / 10, MB10(ram_total) % 10, pct);
        } else {
            ROW("RAM used:", "unknown", COLOR_DIM);
        }
        ROWF("RAM available:", COLOR_GREEN, "%u.%u MB", MB10(ram_free) / 10, MB10(ram_free) % 10);

        if (vram_total > vram_free) {
            unsigned int used = vram_total - vram_free;
            int pct = (int)((unsigned long long)used * 100 / vram_total);
            ROWF("Video RAM used:", COLOR_TEXT, "%u.%u MB of %u.%u MB (%d%%)",
                 MB10(used) / 10, MB10(used) % 10,
                 MB10(vram_total) / 10, MB10(vram_total) % 10, pct);
        }
        ROWF("Video RAM avail:", COLOR_GREEN, "%u.%u MB", MB10(vram_free) / 10, MB10(vram_free) % 10);
    }

    DIVIDER();

    /* ── DETECTION DEBUG — raw values behind the model/board/firmware ── */
    SECTION("-- Detection debug --");
    ROWF("Model src:", COLOR_DIM, "reg=%d cdlg=%d imc0=%d",
         g_compat.dbg_imc0_stat, g_compat.dbg_wwan, g_compat.dbg_imc0_dopen);
    ROWF("Board src:", COLOR_DIM, "hwinfo ret=0x%08X  %02X %02X %02X %02X",
         (unsigned int)g_compat.dbg_hw_ret,
         g_compat.dbg_hwinfo[0], g_compat.dbg_hwinfo[1],
         g_compat.dbg_hwinfo[2], g_compat.dbg_hwinfo[3]);
    ROWF("FW src:", COLOR_DIM, "raw=%d mod=%s vsh=%s sys=%s",
         g_compat.dbg_os0_ret, g_compat.dbg_fw_self, g_compat.dbg_fw_vsh,
         g_compat.fw_reported[0] ? g_compat.fw_reported : "?");

    DIVIDER();

    /* ── DRIVE ACCESS (v1.1.9 unsafe build) ─────────────────────────────
     * What this app can see, and whether File Manager / FTP may write.
     * RW = user storage, RO = protected system drive (fs_policy.c). */
    SECTION("-- Drive access --");
    {
        /* Probed once and cached: this screen redraws every frame */
        static const char *const DRV[] = {
            "ux0:", "ur0:", "uma0:", "imc0:", "xmc0:", "grw0:",
            "os0:", "vs0:", "sa0:", "pd0:", "tm0:", "ud0:", "vd0:",
        };
        enum { NDRV = sizeof(DRV) / sizeof(DRV[0]) };
        static int probed = 0, seen[NDRV], appdb = 0;
        if (!probed) {
            for (int i = 0; i < NDRV; i++) {
                SceIoStat st;
                seen[i] = sceIoGetstat(DRV[i], &st) >= 0;
                if (!seen[i]) {
                    SceUID d = sceIoDopen(DRV[i]);
                    if (d >= 0) { seen[i] = 1; sceIoDclose(d); }
                }
            }
            SceIoStat st;
            appdb = sceIoGetstat("ur0:shell/db/app.db", &st);
            probed = 1;
        }
        char line[96] = "";
        int n = 0;
        for (int i = 0; i < NDRV; i++) {
            char item[16];
            snprintf(item, sizeof(item), "%s%s  ", DRV[i],
                     !seen[i] ? "--" : (fs_path_writable(DRV[i]) ? "RW" : "RO"));
            strncat(line, item, sizeof(line) - strlen(line) - 1);
            if (++n == 5) { ROWTEXT(line, COLOR_DIM); line[0] = '\0'; n = 0; }
        }
        if (line[0]) ROWTEXT(line, COLOR_DIM);
        if (appdb >= 0) ROW("app.db:", "readable (unsafe access OK)", COLOR_GREEN);
        else ROWF("app.db:", COLOR_YELLOW, "not visible 0x%08X", (unsigned int)appdb);
    }

    /* No-Ensō warning box */
    if (!g_compat.has_enso &&
        (g_compat.fw_tier == FW_367_HENCORE  ||
         g_compat.fw_tier == FW_368_HENCORE  ||
         g_compat.fw_tier == FW_373_HENCORE2 ||
         g_compat.fw_tier == FW_374_HENCORE2)) {
        if (y >= CONTENT_TOP && y < CONTENT_BOT) {
            y += 4;
            display_rect(MENU_X - 6, y - 2,
                         SCREEN_W - (MENU_X - 6) * 2, LINE_H + 4,
                         RGBA8(60, 30, 0, 255));
            draw_text(MENU_X, y, COLOR_YELLOW,
                      "Re-run exploit after every reboot (no Enso).");
        }
    }

    /* ── Scroll bar ────────────────────────────────────────────────── */
    if (scroll_y > 0 || scroll_y < SYSINFO_MAX_SCROLL) {
        int total_h = CONTENT_H + SYSINFO_MAX_SCROLL;
        int bar_h   = CONTENT_H * CONTENT_H / total_h;
        if (bar_h < 16) bar_h = 16;
        int bar_y = CONTENT_TOP +
                    (scroll_y * (CONTENT_H - bar_h)) / SYSINFO_MAX_SCROLL;
        display_rect(SCREEN_W - 5, CONTENT_TOP, 3, CONTENT_H,
                     RGBA8(30, 30, 30, 255));
        display_rect(SCREEN_W - 5, bar_y, 3, bar_h, COLOR_GREEN);
    }

#undef ROW
#undef ROWF
#undef ROWTEXT
#undef ROWTEXTINDENT
#undef DIVIDER
#undef SECTION

    /* ── Footer (never scrolls) ── */
    display_rect(0, FOOTER_Y, SCREEN_W, SCREEN_H - FOOTER_Y, COLOR_TITLE_BG);
    display_hline(0, FOOTER_LINE, SCREEN_W, COLOR_GREEN);
    draw_text(MENU_X, FOOTER_Y + 7, COLOR_DIM,
              "[Up/Down] Scroll   [O] Back");
}
