#include <psp2/kernel/processmgr.h>
#include <psp2/ctrl.h>
#include <psp2/power.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/registrymgr.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "display.h"
#include "menu.h"
#include "compat.h"
#include "plugins.h"
#include "cpu.h"
#include "theme.h"

#define FLAG_RECOVERY  "ur0:tai/recovery_boot_trigger"
#define FLAG_SAFEMODE  "ur0:tai/safemode_boot_trigger"

static int flag_exists(const char *path) {
    SceIoStat st;
    return sceIoGetstat(path, &st) >= 0;
}

int main(int argc, char *argv[]) {
    display_init();
    theme_load();          /* v1.2.2: Classic or Retro theme */
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
    compat_init();
    cpu_load_and_apply();   /* restore saved clock settings */

    if (g_compat.fw_tier == FW_367_HENCORE ||
        g_compat.fw_tier == FW_368_HENCORE) {
        sceIoMkdir("ur0:tai", 0777);
    }

    /* ── Check for boot trigger flags ──────────────────────────────────────
     *
     * recovery_boot_trigger: set by boot plugin when R or L was held.
     *   Just a marker — the menu opens normally.
     *
     * safemode_boot_trigger: set by boot plugin when L was held.
     *   Auto-apply Safe Mode (disable non-essential plugins) before
     *   opening the menu, then show a banner confirming it.
     */
    /* v1.1.7: the app started, so the boot plugin's launch worked.
     * Clear its loop-breaker counter. */
    sceIoRemove("ur0:tai/recovery_launch_pending");

    int booted_via_recovery = flag_exists(FLAG_RECOVERY);
    int booted_via_safemode = flag_exists(FLAG_SAFEMODE);

    /* Consume both flags immediately so they don't persist */
    if (booted_via_recovery) sceIoRemove(FLAG_RECOVERY);
    if (booted_via_safemode) sceIoRemove(FLAG_SAFEMODE);

    /* v1.1.6: result of a Rebuild Database request, written by the boot
     * plugin during this boot. Show it once on the main menu, then delete. */
    {
        SceUID fd = sceIoOpen("ur0:tai/rebuild_db_result.txt", SCE_O_RDONLY, 0);
        if (fd >= 0) {
            char rb[64] = {0};
            sceIoRead(fd, rb, sizeof(rb) - 1);
            sceIoClose(fd);
            sceIoRemove("ur0:tai/rebuild_db_result.txt");
            unsigned int code = 0;
            if (sscanf(rb, "appdb=%x", &code) == 1) {
                if (code == 0)
                    snprintf(g_boot_notice, sizeof(g_boot_notice),
                             strstr(rb, "bak=00000001")
                             ? "Database rebuilt. Old one kept as app.db.bak."
                             : "Database rebuilt at boot. Layout was reset.");
                else
                    snprintf(g_boot_notice, sizeof(g_boot_notice),
                             "Rebuild failed at boot: 0x%08X. Nothing changed.", code);
            } else if (strncmp(rb, "skipped=", 8) == 0) {
                snprintf(g_boot_notice, sizeof(g_boot_notice),
                         "Rebuild skipped: plugin loaded late (needs Enso).");
            }
        }
    }

    /* v1.2.0: result of a Home Screen Layout restore, written by the boot
     * plugin during this boot. Shown once (wins over the rebuild notice). */
    {
        SceUID fd = sceIoOpen("ur0:tai/layout_restore_result.txt", SCE_O_RDONLY, 0);
        if (fd >= 0) {
            char rb[96] = {0};
            sceIoRead(fd, rb, sizeof(rb) - 1);
            sceIoClose(fd);
            sceIoRemove("ur0:tai/layout_restore_result.txt");
            unsigned int code = 0;
            if (sscanf(rb, "layout=%x", &code) == 1) {
                if (code == 0)
                    snprintf(g_boot_notice, sizeof(g_boot_notice),
                             "Home screen layout restored.");
                else
                    snprintf(g_boot_notice, sizeof(g_boot_notice),
                             "Layout restore failed: 0x%08X. Nothing changed.", code);
            } else if (strncmp(rb, "skipped=", 8) == 0) {
                snprintf(g_boot_notice, sizeof(g_boot_notice),
                         "Layout restore skipped: plugin loaded late.");
            } else if (strncmp(rb, "conflict=", 9) == 0) {
                snprintf(g_boot_notice, sizeof(g_boot_notice),
                         "Layout restore dropped: database rebuild ran.");
            }
        }
    }

    /* v1.2.4: Auto Safe Mode ran at boot (3 boots in a row never reached
     * the home screen). Most important notice, so it wins over the others. */
    {
        SceUID fd = sceIoOpen("ur0:tai/autosafe_result.txt", SCE_O_RDONLY, 0);
        if (fd >= 0) {
            char rb[160] = {0};
            sceIoRead(fd, rb, sizeof(rb) - 1);
            sceIoClose(fd);
            sceIoRemove("ur0:tai/autosafe_result.txt");
            unsigned int v = 0;
            if (sscanf(rb, "disabled=%x", &v) == 1)
                snprintf(g_boot_notice, sizeof(g_boot_notice),
                         "Auto Safe Mode: %u plugin%s off. Undo: Plugin Fix Mode",
                         v, v == 1 ? "" : "s");
            else if (strncmp(rb, "nothing=", 8) == 0)
                snprintf(g_boot_notice, sizeof(g_boot_notice),
                         "Auto Safe Mode: 3 failed boots, nothing to turn off");
            else if (sscanf(rb, "error=%x", &v) == 1)
                snprintf(g_boot_notice, sizeof(g_boot_notice),
                         "Auto Safe Mode could not save the config: 0x%08X", v);
        }
    }

    if (booted_via_safemode) {
        /* Auto-apply Safe Mode: load config and disable non-essential plugins */
        plugins_load();
        int disabled = plugins_apply_safe_mode();
        if (disabled >= 0) g_safemode_applied = 1;
    }

    menu_run();

    sceKernelExitProcess(0);
    return 0;
}
