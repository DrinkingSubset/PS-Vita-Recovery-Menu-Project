/*
 * boot_recovery.c - Kernel plugin
 * Checks buttons at boot and writes a flag file only.
 * Never attempts to launch anything from kernel space.
 *
 * v1.1.6: also carries out "Rebuild Database" requested from the app.
 * The app is a safe homebrew and cannot see ur0:shell, so it only writes
 * ur0:tai/rebuild_db_trigger. At the next boot, before the home screen
 * starts, this plugin deletes ur0:shell/db/app.db so the system rebuilds
 * it, and writes the result to ur0:tai/rebuild_db_result.txt.
 * v1.1.7: app.db is renamed to app.db.bak (kept) instead of deleted.
 * v1.2.0: also swaps in a restored home screen layout (app.db.new) that
 *         the app staged, keeping the old database as app.db.prelayout.
 * v1.2.4: Auto Safe Mode. Every early boot adds 1 to ur0:tai/boot_fail_count;
 *         boot_trigger.suprx deletes it once the home screen has been up for
 *         30 seconds. When 3 boots in a row never got that far, this plugin
 *         turns off the non-essential plugins in the config taiHEN uses
 *         (backup: <config>.before_safemode) and asks taiHEN to reload it, so
 *         this boot already starts the home screen without them.
 */

#include <psp2kern/kernel/modulemgr.h>
#include <psp2kern/kernel/threadmgr.h>
#include <psp2kern/ctrl.h>
#include <psp2kern/io/fcntl.h>
#include <psp2kern/io/stat.h>
#include <psp2kern/kernel/threadmgr/misc.h>
#include <psp2kern/kernel/sysmem.h>
#include <taihen.h>

#ifndef TAI_ERROR_BLOCKING
#define TAI_ERROR_BLOCKING 0x9001000D       /* taiHEN error.h */
#endif

#define FLAG_RECOVERY  "ur0:tai/recovery_boot_trigger"
#define FLAG_SAFEMODE  "ur0:tai/safemode_boot_trigger"
#define FLAG_REBUILD   "ur0:tai/rebuild_db_trigger"
#define REBUILD_RESULT "ur0:tai/rebuild_db_result.txt"
#define APP_DB         "ur0:shell/db/app.db"
#define APP_DB_BAK     "ur0:shell/db/app.db.bak"   /* v1.1.7: kept, not deleted */
#define FLAG_LAYOUT    "ur0:tai/layout_restore_trigger"     /* v1.2.0 */
#define LAYOUT_RESULT  "ur0:tai/layout_restore_result.txt"
#define APP_DB_NEW     "ur0:shell/db/app.db.new"
#define APP_DB_PRE     "ur0:shell/db/app.db.prelayout"

#define FAIL_COUNT     "ur0:tai/boot_fail_count"          /* v1.2.4 */
#define AUTOSAFE_OFF   "ur0:tai/autosafe_off"
#define AUTOSAFE_RES   "ur0:tai/autosafe_result.txt"
#define AUTOSAFE_AFTER 3          /* failed boots in a row before Safe Mode */
#define CFG_MAX        (64 * 1024)

static volatile int g_need_reload = 0;   /* set by auto_safe_mode() */

/* Only touch app.db this early after power-on. With Enso, kernel plugins
 * load within a few seconds of boot, before the home screen opens the
 * database. With h-encore they load much later, while the home screen is
 * already using app.db, so the delete is skipped there. */
#define REBUILD_MAX_BOOT_US  (45LL * 1000 * 1000)

static void write_flag(const char *path) {
    SceUID fd = ksceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd >= 0) ksceIoClose(fd);
}

/* Append "<label><8 hex digits>\n" to buf (no libc in this module) */
static int put_hex(char *buf, int pos, const char *label, unsigned int v) {
    static const char hx[] = "0123456789ABCDEF";
    while (*label) buf[pos++] = *label++;
    for (int i = 7; i >= 0; i--) buf[pos++] = hx[(v >> (i * 4)) & 0xF];
    buf[pos++] = '\n';
    return pos;
}

static void handle_rebuild_db(void) {
    SceIoStat st;
    if (ksceIoGetstat(FLAG_REBUILD, &st) < 0) return;   /* not requested */

    /* Consume the request FIRST so a problem can never repeat every boot */
    ksceIoRemove(FLAG_REBUILD);

    char out[128];
    int pos = 0;
    SceInt64 t = ksceKernelGetSystemTimeWide();
    if (t > REBUILD_MAX_BOOT_US) {
        /* Not early boot (h-encore / plugins reloaded): do nothing */
        /* t >> 20 is roughly seconds; avoids 64-bit division (no libgcc) */
        pos = put_hex(out, pos, "skipped=", (unsigned int)(t >> 20));
    } else {
        /* v1.1.7: RENAME instead of delete, so the old database is kept
         * as app.db.bak (same partition, no extra space, instant). The
         * system still sees no app.db and rebuilds it. One previous
         * backup is kept; an older one is replaced. */
        ksceIoRemove(APP_DB_BAK);
        int r = ksceIoRename(APP_DB, APP_DB_BAK);
        int bak = (r >= 0);
        if (r < 0)
            r = ksceIoRemove(APP_DB);   /* rename refused: plain delete */
        pos = put_hex(out, pos, "appdb=", (unsigned int)(r < 0 ? r : 0));
        pos = put_hex(out, pos, "bak=", (unsigned int)bak);
        /* Leftover SQLite side files; missing files are fine */
        ksceIoRemove(APP_DB "-journal");
        ksceIoRemove(APP_DB "-wal");
        ksceIoRemove(APP_DB "-shm");
    }

    SceUID fd = ksceIoOpen(REBUILD_RESULT, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd >= 0) {
        ksceIoWrite(fd, out, pos);
        ksceIoClose(fd);
    }
}

/* v1.2.0: Home Screen Layout restore. The app stages the finished database
 * as app.db.new and writes FLAG_LAYOUT, then restarts right away. Here,
 * before the home screen opens app.db, the files are swapped:
 *     app.db      -> app.db.prelayout   (kept)
 *     app.db.new  -> app.db
 * If anything fails, the original app.db is put back. */
static void write_result(const char *path, const char *buf, int len) {
    SceUID fd = ksceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd >= 0) {
        ksceIoWrite(fd, buf, len);
        ksceIoClose(fd);
    }
}

static void handle_layout_restore(void) {
    SceIoStat st;
    if (ksceIoGetstat(FLAG_LAYOUT, &st) < 0) return;   /* not requested */

    /* Consume the request FIRST so a problem can never repeat every boot */
    ksceIoRemove(FLAG_LAYOUT);

    char out[128];
    int pos = 0;
    SceInt64 t = ksceKernelGetSystemTimeWide();

    if (ksceIoGetstat(FLAG_REBUILD, &st) >= 0) {
        /* A rebuild is also requested: the staged layout was made from the
         * database that is about to be thrown away. The rebuild wins. */
        ksceIoRemove(APP_DB_NEW);
        pos = put_hex(out, pos, "conflict=", 1);
    } else if (t > REBUILD_MAX_BOOT_US) {
        /* Not early boot: the home screen may already use app.db */
        ksceIoRemove(APP_DB_NEW);
        pos = put_hex(out, pos, "skipped=", (unsigned int)(t >> 20));
    } else {
        int r = ksceIoGetstat(APP_DB_NEW, &st);
        if (r >= 0) {
            ksceIoRemove(APP_DB_PRE);
            ksceIoRemove(APP_DB_PRE "-journal");
            /* A leftover journal belongs to the OLD database: keep it with
             * it, or SQLite would apply it to the new file. */
            if (ksceIoGetstat(APP_DB "-journal", &st) >= 0)
                ksceIoRename(APP_DB "-journal", APP_DB_PRE "-journal");
            r = ksceIoRename(APP_DB, APP_DB_PRE);
            if (r >= 0) {
                r = ksceIoRename(APP_DB_NEW, APP_DB);
                if (r < 0) {
                    /* put everything back as it was */
                    ksceIoRename(APP_DB_PRE, APP_DB);
                    if (ksceIoGetstat(APP_DB_PRE "-journal", &st) >= 0)
                        ksceIoRename(APP_DB_PRE "-journal", APP_DB "-journal");
                }
            } else if (ksceIoGetstat(APP_DB_PRE "-journal", &st) >= 0) {
                ksceIoRename(APP_DB_PRE "-journal", APP_DB "-journal");
            }
        }
        ksceIoRemove(APP_DB_NEW);   /* never left behind */
        pos = put_hex(out, pos, "layout=", (unsigned int)(r < 0 ? r : 0));
    }
    write_result(LAYOUT_RESULT, out, pos);
}

/* ── Auto Safe Mode (v1.2.4) ──────────────────────────────────────────────
 * No libc here: small helpers below. */
static int k_strlen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static char k_lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

/* case-insensitive: does line[0..len) contain needle? */
static int k_has(const char *line, int len, const char *needle) {
    int nl = k_strlen(needle);
    for (int i = 0; i + nl <= len; i++) {
        int k = 0;
        while (k < nl && k_lower(line[i + k]) == k_lower(needle[k])) k++;
        if (k == nl) return 1;
    }
    return 0;
}

/* file name of a plugin line, e.g. "ur0:tai/henkaku.suprx" -> "henkaku.suprx" */
static int k_basename(const char *line, int len, const char **out) {
    int b = 0;
    for (int i = 0; i < len; i++)
        if (line[i] == '/' || line[i] == ':') b = i + 1;
    *out = line + b;
    return len - b;
}

static int k_name_is(const char *n, int nl, const char *want) {
    int wl = k_strlen(want);
    if (nl != wl) return 0;
    for (int i = 0; i < nl; i++) if (k_lower(n[i]) != k_lower(want[i])) return 0;
    return 1;
}

/* Plugins Safe Mode keeps: what HENkaku needs, what gives the Vita its ux0:
 * (storage plugins), and this app's own boot plugins. */
static int keep_in_safe_mode(const char *line, int len) {
    const char *n;
    int nl = k_basename(line, len, &n);
    while (nl > 0 && (n[nl - 1] == ' ' || n[nl - 1] == '\t' || n[nl - 1] == '\r')) nl--;
    return k_name_is(n, nl, "henkaku.suprx")    || k_name_is(n, nl, "henkaku.skprx") ||
           k_name_is(n, nl, "storagemgr.skprx") || k_name_is(n, nl, "gamesd.skprx")  ||
           k_name_is(n, nl, "usbmc.skprx")      ||
           (nl >= 4 && k_lower(n[0]) == 'y' && k_lower(n[1]) == 'a' &&
                       k_lower(n[2]) == 'm' && k_lower(n[3]) == 't')  ||   /* yamt*.skprx */
           k_name_is(n, nl, "boot_recovery.skprx") || k_name_is(n, nl, "boot_trigger.suprx");
}

static int k_read(const char *path, char *buf, int max) {
    SceUID fd = ksceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0) return fd;
    int len = 0, r;
    while (len < max && (r = ksceIoRead(fd, buf + len, max - len)) > 0) len += r;
    if (len == max) {                      /* too big for us: leave it alone */
        char probe;
        if (ksceIoRead(fd, &probe, 1) > 0) len = -1;
    }
    ksceIoClose(fd);
    return len;
}

static int k_write(const char *path, const char *buf, int len) {
    SceUID fd = ksceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd < 0) return fd;
    int done = 0, w;
    while (done < len && (w = ksceIoWrite(fd, buf + done, len - done)) > 0) done += w;
    ksceIoClose(fd);
    return done == len ? 0 : -1;
}

static int read_count(void) {
    char c = '0';
    SceUID fd = ksceIoOpen(FAIL_COUNT, SCE_O_RDONLY, 0);
    if (fd < 0) return 0;
    ksceIoRead(fd, &c, 1);
    ksceIoClose(fd);
    return (c >= '0' && c <= '9') ? c - '0' : 0;
}

static void write_count(int n) {
    char c = (char)('0' + (n > 9 ? 9 : n));
    k_write(FAIL_COUNT, &c, 1);
}

/* Is a line a plugin that is switched on? (not blank, not # comment,
 * not a *SECTION, and names a .skprx / .suprx) */
static int is_active_plugin(const char *l, int len) {
    int i = 0;
    while (i < len && (l[i] == ' ' || l[i] == '\t')) i++;
    if (i >= len || l[i] == '#' || l[i] == '*') return 0;
    return k_has(l + i, len - i, ".skprx") || k_has(l + i, len - i, ".suprx");
}

static void auto_safe_mode(void) {
    SceIoStat st;
    if (ksceIoGetstat(AUTOSAFE_OFF, &st) >= 0) {       /* turned off in Settings */
        ksceIoRemove(FAIL_COUNT);
        return;
    }

    /* The config taiHEN reads: ux0:tai first, then ur0:tai (plugin.c) */
    const char *cfg = "ux0:tai/config.txt";
    if (ksceIoGetstat(cfg, &st) < 0) cfg = "ur0:tai/config.txt";

    SceUID blk = ksceKernelAllocMemBlock("vr_autosafe", SCE_KERNEL_MEMBLOCK_TYPE_KERNEL_RW,
                                         CFG_MAX * 3, NULL);
    if (blk < 0) return;
    char *in = NULL;
    ksceKernelGetMemBlockBase(blk, (void **)&in);
    char *out = in + CFG_MAX;                     /* out can grow by 1 per line */

    int len = in ? k_read(cfg, in, CFG_MAX) : -1;
    if (len <= 0) { ksceKernelFreeMemBlock(blk); return; }

    /* Only count boots while boot_trigger.suprx is switched on: it is the
     * part that clears the count once the home screen is up. Without it,
     * every boot would look like a failed one. */
    int have_trigger = 0;
    for (int i = 0; i < len; ) {
        int e = i; while (e < len && in[e] != '\n') e++;
        if (is_active_plugin(in + i, e - i) && k_has(in + i, e - i, "boot_trigger.suprx")) {
            /* ...and the file it names is really there */
            char path[128];
            int a = i, b = e, pl = 0;
            while (a < b && (in[a] == ' ' || in[a] == '\t')) a++;
            while (b > a && (in[b - 1] == ' ' || in[b - 1] == '\t' || in[b - 1] == '\r')) b--;
            while (a < b && pl < (int)sizeof(path) - 1) path[pl++] = in[a++];
            path[pl] = '\0';
            if (ksceIoGetstat(path, &st) >= 0) have_trigger = 1;
        }
        i = e + 1;
    }
    if (!have_trigger) {
        ksceIoRemove(FAIL_COUNT);
        ksceKernelFreeMemBlock(blk);
        return;
    }

    int n = read_count() + 1;
    if (n <= AUTOSAFE_AFTER) {                    /* not yet: just count */
        write_count(n);
        ksceKernelFreeMemBlock(blk);
        return;
    }
    ksceIoRemove(FAIL_COUNT);                     /* start over either way */

    /* Build the Safe Mode config: "#" in front of every plugin to turn off */
    int o = 0, off = 0;
    for (int i = 0; i < len; ) {
        int e = i; while (e < len && in[e] != '\n') e++;
        int ll = e - i;
        if (is_active_plugin(in + i, ll) && !keep_in_safe_mode(in + i, ll)) {
            out[o++] = '#';
            off++;
        }
        for (int k = 0; k < ll; k++) out[o++] = in[i + k];
        if (e < len) out[o++] = '\n';
        i = e + 1;
    }

    char res[128];
    int pos = 0;
    if (off == 0) {
        pos = put_hex(res, pos, "nothing=", 0);   /* already minimal */
    } else {
        /* Backup first, the same name the app's Undo Safe Mode looks for */
        char bak[64];
        int bl = 0;
        for (const char *p = cfg; *p; p++) bak[bl++] = *p;
        const char *suf = ".before_safemode";
        for (const char *p = suf; *p; p++) bak[bl++] = *p;
        bak[bl] = '\0';
        int r = k_write(bak, in, len);
        if (r == 0) r = k_write(cfg, out, o);
        if (r < 0) {
            k_write(cfg, in, len);                /* put the original back */
            pos = put_hex(res, pos, "error=", (unsigned int)r);
        } else {
            pos = put_hex(res, pos, "disabled=", (unsigned int)off);
            /* recovery_thread asks taiHEN to reload the config, so the home
             * screen starts with the Safe Mode list this boot already.
             * NOT from here: module_start runs while taiHEN is still going
             * through the config, and its lock is recursive, so a reload on
             * this thread would free the config taiHEN is reading. */
            g_need_reload = 1;
        }
    }
    /* which config was changed, for the app's notice */
    const char *lbl = "cfg=";
    while (*lbl) res[pos++] = *lbl++;
    for (const char *p = cfg; *p && pos < (int)sizeof(res) - 2; p++) res[pos++] = *p;
    res[pos++] = '\n';
    write_result(AUTOSAFE_RES, res, pos);
    ksceKernelFreeMemBlock(blk);
}

static int recovery_thread(SceSize args, void *argp) {
    unsigned int buttons = 0;
    int i;

    /* v1.2.4: Auto Safe Mode changed the config: reload it once taiHEN has
     * finished loading the kernel plugins (it holds the config lock until
     * then and answers TAI_ERROR_BLOCKING). Gives up after 10 seconds; the
     * new config is then used from the next boot. */
    if (g_need_reload) {
        for (i = 0; i < 200; i++) {
            if (taiReloadConfigForKernel(0, 0) != (int)TAI_ERROR_BLOCKING) break;
            ksceKernelDelayThread(50000);    /* 50 ms */
        }
    }

    /* Do the database jobs first, before the home screen opens app.db.
     * Layout first: it checks for a pending rebuild itself. */
    handle_layout_restore();
    handle_rebuild_db();

    /* v1.1.7: clear flags left over from an earlier boot (for example the
     * app never started), so only a button held THIS boot triggers recovery.
     * The user plugin in SceShell reads these flags later in boot. */
    ksceIoRemove(FLAG_RECOVERY);
    ksceIoRemove(FLAG_SAFEMODE);

    /* Poll up to 5 seconds for ctrl to be ready */
    for (i = 0; i < 500; i++) {
        SceCtrlData pad;
        pad.buttons = 0;
        if (ksceCtrlPeekBufferPositive(0, &pad, 1) >= 0) {
            buttons = pad.buttons;
            if (buttons & (SCE_CTRL_RTRIGGER | SCE_CTRL_LTRIGGER))
                break;
        }
        ksceKernelDelayThread(10000); /* 10ms */
    }

    /* Write flag files only — never launch from kernel */
    if (buttons & (SCE_CTRL_RTRIGGER | SCE_CTRL_LTRIGGER)) {
        write_flag(FLAG_RECOVERY);
        if (buttons & SCE_CTRL_LTRIGGER)
            write_flag(FLAG_SAFEMODE);
    }

    return ksceKernelExitDeleteThread(0);
}

void _start() __attribute__((weak, alias("module_start")));

int module_start(SceSize argc, const void *args) {
    (void)argc; (void)args;

    /* v1.2.4: Auto Safe Mode runs here, inside module_start, so the config
     * reload it may ask for happens before the home screen loads plugins.
     * Only on an early boot (Enso), not when plugins load late (h-encore). */
    if (ksceKernelGetSystemTimeWide() <= REBUILD_MAX_BOOT_US)
        auto_safe_mode();

    SceUID thid = ksceKernelCreateThread(
        "recovery_check",
        (SceKernelThreadEntry)recovery_thread,
        0x3C, 0x1000, 0, 0, NULL
    );
    if (thid >= 0)
        ksceKernelStartThread(thid, 0, NULL);

    return SCE_KERNEL_START_SUCCESS;
}

int module_stop(SceSize argc, const void *args) {
    (void)argc; (void)args;
    return SCE_KERNEL_STOP_SUCCESS;
}
