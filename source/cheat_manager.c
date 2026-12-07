/*
 * cheat_manager.c - Cheat Manager (rebuilt in v1.2.6). See cheat_manager.h.
 *
 *   Cheat Manager
 *     Vita Games (VitaCheat)        installed games first, by name
 *       <game>                       cheats with [ON] / [OFF], X toggles
 *     PSP Games (CWCheat)           games in cheat.db, yours first, L/R jump
 *       <game>                       cheats with [ON] / [OFF], X toggles
 *     Download / Update Cheats      from GitHub (needs WiFi)
 *     Plugin Setup                  checks the plugins, adds the config lines
 *     GTA LCS / VCS                 CheatDevice Remastered and 3 more plugins
 *                                    from their GitHub releases (v1.2.6)
 */

#include <psp2/ctrl.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/io/dirent.h>
#include <psp2/net/netctl.h>

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <stdint.h>

#include "cheat_manager.h"
#include "draw.h"
#include "menu.h"
#include "nav.h"
#include "plugins.h"
#include "https.h"
#include "ftp_server.h"     /* net_ensure_init() */
#include "compat.h"
#include "zipx.h"
#include "update.h"     /* update_sha256_hex() */

/* ── Paths and sources ─────────────────────────────────────────────────── */
#define VC_DIR       "ux0:vitacheat"
#define VC_DB_DIR    "ux0:vitacheat/db"
#define VC_SUPRX     "ux0:vitacheat/vitacheat.suprx"
#define VC_FONT      "ux0:vitacheat/font/font.dat"
static const char *const VC_SKPRX[] = {
    "ur0:tai/vitacheat.skprx", "ur0:vitacheat/vitacheat.skprx", "ux0:tai/vitacheat.skprx",
};
#define VC_SKPRX_N   3

#define CW_DIR       "ux0:pspemu/seplugins/cwcheat"
#define CW_PRX       "ux0:pspemu/seplugins/cwcheat/cwcheat.prx"
/* where cwcheat.prx is looked for, and the matching game.txt line */
static const char *const CW_PRX_AT[][2] = {
    { "ux0:pspemu/seplugins/cwcheat/cwcheat.prx", "ms0:/seplugins/cwcheat/cwcheat.prx" },
    { "ux0:pspemu/seplugins/cwcheat.prx",         "ms0:/seplugins/cwcheat.prx" },
    { "ux0:pspemu/seplugins/cwcheat/CWCHEAT.PRX", "ms0:/seplugins/cwcheat/CWCHEAT.PRX" },
    { "ux0:pspemu/PSP/PLUGINS/cwcheat/cwcheat.prx","ms0:/PSP/PLUGINS/cwcheat/cwcheat.prx" },
};
#define CW_PRX_N 4

/* TempAR 1.6.4 (raing3) is built into the app (app0:tempar/). It reads
 * cheat.db (CWCheat format) from its own folder, and saves per-game
 * changes made in its menu to cheats/<GAME ID>.db, which then win. */
#define TP_DIR        "ux0:pspemu/seplugins/TempAR"
#define TP_PRX        "ux0:pspemu/seplugins/TempAR/tempar.prx"
#define TP_LITE       "ux0:pspemu/seplugins/TempAR/tempar_lite.prx"
#define TP_DB         "ux0:pspemu/seplugins/TempAR/cheat.db"
#define TP_GAME_DB    "ux0:pspemu/seplugins/TempAR/cheats/%s.db"
#define TP_LINE       "ms0:/seplugins/TempAR/tempar.prx"
#define TP_APP_PRX    "app0:tempar/tempar.prx"
#define TP_APP_LITE   "app0:tempar/tempar_lite.prx"
#define TP_APP_LICENSE "app0:tempar/LICENSE.txt"
#define TP_PRX_SIZE   122450
#define TP_PRX_SHA    "d9198da9ad4edf3555616037578a633a0a5aa49e1820b911d1c0355fabdac3f0"
#define TP_LITE_SIZE  122690
#define TP_LITE_SHA   "977f759782332da89a3e0d69d8c52b7b83cac736f6d4bf251f0fafd3ed37f83e"

/* TempAR's settings file (config.bin): 53 bytes, packed, little-endian,
 * version 7 (TempAR 1.6.4 src/include/config.h). The app writes three
 * settings so TempAR works in Adrenaline:
 *   menu key   L + R + SELECT  (the default R + HOME needs the PS button,
 *                               which Adrenaline also uses: the menu only
 *                               flashed and closed)
 *   pause game ON              (the game cannot draw over the menu)
 *   cheats ON at start         (without it TempAR loads _C1 cheats but
 *                               does not run them until switched on)
 * Every other setting is kept from an existing config.bin. */
#define TP_CFG        "ux0:pspemu/seplugins/TempAR/config.bin"
#define TP_CFG_LEN    53
#define TP_CFG_VER    7
#define PSPK_SELECT   0x000001u
#define PSPK_LTRIG    0x000100u
#define PSPK_RTRIG    0x000200u
#define PSPK_VOLDOWN  0x200000u
#define PSPK_NOTE     0x800000u
#define TP_MENU_KEY   (PSPK_SELECT | PSPK_LTRIG | PSPK_RTRIG)

enum { PSP_NONE = 0, PSP_TEMPAR = 1, PSP_CWCHEAT = 2 };
#define CW_DB        "ux0:pspemu/seplugins/cwcheat/cheat.db"
#define CW_GAMETXT   "ux0:pspemu/seplugins/game.txt"
#define GT_BAK       "ux0:pspemu/seplugins/game.txt.before_cheats"   /* your original */
#define CW_INI       "ux0:pspemu/seplugins/cwcheat/CWCHEAT.INI"

#define URL_VC_PSV   "https://raw.githubusercontent.com/r0ah/vitacheat/master/db/%s.psv"
#define URL_VC_LIST  "https://api.github.com/repos/r0ah/vitacheat/contents/db"
/* VitaCheat plugin builds in the same repo: z06 for 3.65 and newer
 * (the build says "3.65+ only"), z04 for 3.60. */
#define URL_VC_Z06   "https://raw.githubusercontent.com/r0ah/vitacheat/master/plugin/v365-z06beta/FINALCHEAT-PSVITACHEAT-V365-Z06BETA.zip"
#define URL_VC_Z04   "https://raw.githubusercontent.com/r0ah/vitacheat/master/plugin/v360-z04beta/FINALCHEAT-PSVITACHEAT-V360-Z04BETA.zip"
#define VC_SKPRX_UR0 "ur0:tai/vitacheat.skprx"
#define VC_Z06_SIZE  13947      /* vitacheat.skprx sizes, to tell the builds apart */
#define VC_Z04_SIZE  11642
/* CWCheat is no longer developed (0.2.3, 2009) and is not on GitHub. The
 * Internet Archive keeps Takka's 0.2.3 build for 6.20 TN / 6.60 ME, the one
 * that fits Adrenaline (6.61). The file is checked against this SHA-256
 * before it is installed. */
#define URL_CW_PRX   "https://archive.org/download/cwcheat_23_620hen/cwcheat_23_620hen.zip"
#define CW_PRX_SHA   "a63a30df244f761e9bbb89df0b95d5bf754144393e1b21eb5c17258103684799"
#define CW_PRX_SIZE  128886
#define URL_CW_DB    "https://raw.githubusercontent.com/Saramagrean/CWCheat-Database-Plus-/master/cheat.db"

#define MAX_VGAMES   1024
#define MAX_PGAMES   6000
#define MAX_CHEATS   1024
#define NAME_LEN     56

/* ── Small helpers ─────────────────────────────────────────────────────── */
static int pressed(SceCtrlData *n, SceCtrlData *o, unsigned int b) {
    return (n->buttons & b) && !(o->buttons & b);
}
static void drain(SceCtrlData *old) {
    do { sceCtrlPeekBufferPositive(0, old, 1); } while (old->buttons);
}
static int file_exists(const char *p) {
    SceIoStat s; return sceIoGetstat(p, &s) >= 0;
}
static long file_size(const char *p) {
    SceIoStat s; return sceIoGetstat(p, &s) >= 0 ? (long)s.st_size : -1;
}

/* Whole file into the heap (+1 for a 0 at the end). NULL on failure. */
static char *read_all(const char *path, int *len, int max) {
    SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0) return NULL;
    int sz = (int)sceIoLseek(fd, 0, SCE_SEEK_END);
    sceIoLseek(fd, 0, SCE_SEEK_SET);
    if (sz < 0 || sz > max) { sceIoClose(fd); return NULL; }
    char *b = malloc((size_t)sz + 1);
    if (!b) { sceIoClose(fd); return NULL; }
    int got = 0;
    while (got < sz) {
        int r = sceIoRead(fd, b + got, (SceSize)(sz - got));
        if (r <= 0) break;
        got += r;
    }
    sceIoClose(fd);
    if (got != sz) { free(b); return NULL; }
    b[sz] = '\0';
    if (len) *len = sz;
    return b;
}

/* Write a whole file safely: <path>.tmp, check its size, then swap it in.
 * keep_bak: the old file is kept as <path>.bak instead of deleted. */
static int safe_write(const char *path, const char *data, int len, int keep_bak) {
    char tmp[160], old[160];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    snprintf(old, sizeof(old), "%s.%s", path, keep_bak ? "bak" : "old");
    sceIoRemove(tmp);
    SceUID fd = sceIoOpen(tmp, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (fd < 0) return fd;
    int done = 0;
    while (done < len) {
        int w = sceIoWrite(fd, data + done, (SceSize)(len - done));
        if (w <= 0) { sceIoClose(fd); sceIoRemove(tmp); return w < 0 ? w : -1; }
        done += w;
    }
    sceIoClose(fd);
    if (file_size(tmp) != len) { sceIoRemove(tmp); return -2; }
    if (file_exists(path)) {
        sceIoRemove(old);
        int r = sceIoRename(path, old);
        if (r < 0) { sceIoRemove(tmp); return r; }
    }
    int r = sceIoRename(tmp, path);
    if (r < 0) { sceIoRename(old, path); return r; }
    if (!keep_bak) sceIoRemove(old);
    return 0;
}

/* Change one character in a file (the 0/1 of _V0 / _C1). Nothing else in
 * the file is touched, so even the 9 MB cheat.db saves instantly. */
static int write_byte_at(const char *path, long off, char c) {
    SceUID fd = sceIoOpen(path, SCE_O_WRONLY, 0);
    if (fd < 0) return fd;
    long r = sceIoLseek(fd, off, SCE_SEEK_SET);
    int w = (r == off) ? sceIoWrite(fd, &c, 1) : -1;
    sceIoClose(fd);
    return w == 1 ? 0 : (w < 0 ? w : -1);
}

/* Copy one line of a name into plain ASCII the font can draw: each UTF-8
 * character becomes '?', tabs become spaces, trailing spaces dropped. */
static void clean_name(char *dst, int dsz, const char *src) {
    int n = 0;
    for (const unsigned char *s = (const unsigned char *)src;
         *s && *s != '\n' && *s != '\r' && n < dsz - 1; s++) {
        if (*s == '\t') dst[n++] = ' ';
        else if (*s < 0x20) continue;
        else if (*s < 0x80) dst[n++] = (char)*s;
        else if (*s >= 0xC0) dst[n++] = '?';      /* start of a UTF-8 char */
    }
    while (n > 0 && dst[n - 1] == ' ') n--;
    dst[n] = '\0';
}

/* case-insensitive "does hay contain needle" */
static int ci_has(const char *hay, const char *needle) {
    int n = (int)strlen(needle);
    for (; *hay; hay++) if (!strncasecmp(hay, needle, (size_t)n)) return 1;
    return 0;
}

static const char *skip_sp(const char *p) {
    while (*p == ' ' || *p == '\t') p++;
    return p;
}

/* Value of a key in a PARAM.SFO held in memory. */
static int sfo_get(const unsigned char *sfo, int len, const char *key, char *out, int osz) {
    if (len < 20 || memcmp(sfo, "\0PSF", 4) != 0) return -1;
    uint32_t keyt = sfo[8] | sfo[9] << 8 | sfo[10] << 16 | (uint32_t)sfo[11] << 24;
    uint32_t datt = sfo[12] | sfo[13] << 8 | sfo[14] << 16 | (uint32_t)sfo[15] << 24;
    uint32_t cnt  = sfo[16] | sfo[17] << 8 | sfo[18] << 16 | (uint32_t)sfo[19] << 24;
    for (uint32_t i = 0; i < cnt && 20 + i * 16 + 16 <= (uint32_t)len; i++) {
        const unsigned char *e = sfo + 20 + i * 16;
        uint32_t ko = e[0] | e[1] << 8;
        uint32_t dl = e[4] | e[5] << 8 | e[6] << 16 | (uint32_t)e[7] << 24;
        uint32_t doff = e[12] | e[13] << 8 | e[14] << 16 | (uint32_t)e[15] << 24;
        if (keyt + ko >= (uint32_t)len) continue;
        if (strcmp((const char *)sfo + keyt + ko, key) != 0) continue;
        if (datt + doff + dl > (uint32_t)len) return -1;
        char tmp[256];
        int n = dl < sizeof(tmp) - 1 ? (int)dl : (int)sizeof(tmp) - 1;
        memcpy(tmp, sfo + datt + doff, (size_t)n);
        tmp[n] = '\0';
        clean_name(out, osz, tmp);
        return 0;
    }
    return -1;
}

static uint32_t fnv(const char *a, const char *b) {
    uint32_t h = 2166136261u;
    for (; a && *a; a++) { h ^= (unsigned char)*a; h *= 16777619u; }
    h ^= 0xFF; h *= 16777619u;
    for (; b && *b; b++) { h ^= (unsigned char)*b; h *= 16777619u; }
    return h;
}
static int cmp_u32(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

/* ── Drawing ───────────────────────────────────────────────────────────── */
static void title_bar(const char *t) {
    display_rect(0, 0, SCREEN_W, TITLE_LINE, COLOR_TITLE_BG);
    display_app_title(6);
    char sub[48];
    if ((int)strlen(t) > 46) snprintf(sub, sizeof(sub), "%.43s...", t);
    else                     snprintf(sub, sizeof(sub), "%s", t);
    draw_text(MENU_X, 26, COLOR_DIM, sub);
    display_hline(0, TITLE_LINE, SCREEN_W, COLOR_GREEN);
}
static void footer(const char *t) {
    display_rect(0, FOOTER_Y, SCREEN_W, SCREEN_H - FOOTER_Y, COLOR_TITLE_BG);
    display_hline(0, FOOTER_LINE, SCREEN_W, COLOR_GREEN);
    draw_text(MENU_X, FOOTER_Y + 7, COLOR_DIM, t);
}

/* One list row: highlighted when selected, text on the left (cut to fit),
 * an optional tag on the right ([ON] / [OFF] / a count). */
#define ROW_H    LINE_H
#define TAG_X    (SCREEN_W - MENU_X - 16 * 8)     /* room for 8 characters */
static void draw_row(int y, int is_sel, const char *text, uint32_t col,
                     const char *tag, uint32_t tagcol) {
    char cut[64];
    int maxc = ((tag && tag[0]) ? TAG_X - MENU_X - 16 : SCREEN_W - MENU_X * 2) / 16;
    if (maxc > (int)sizeof(cut) - 1) maxc = sizeof(cut) - 1;
    if ((int)strlen(text) > maxc) snprintf(cut, sizeof(cut), "%.*s..", maxc - 2, text);
    else                          snprintf(cut, sizeof(cut), "%s", text);
    if (is_sel) {
        display_rect(0, y - 1, SCREEN_W - 8, ROW_H + 1, COLOR_SEL_BG);
        display_text_transp(MENU_X, y, COLOR_SELECTED, cut);
        if (tag && tag[0]) display_text_transp(TAG_X, y, COLOR_SELECTED, tag);
    } else {
        draw_text(MENU_X, y, col, cut);
        if (tag && tag[0]) draw_text(TAG_X, y, tagcol, tag);
    }
}

/* "Name (ID)" for a list row: when it is too long the NAME is shortened,
 * so the game ID always stays visible. */
static void name_id(char *out, int osz, const char *name, const char *id) {
    int maxc = (TAG_X - MENU_X - 16) / 16;            /* characters that fit */
    int idl = (int)strlen(id) + 3;                    /* " (" + id + ")" */
    int room = maxc - idl;
    if ((int)strlen(name) <= room) snprintf(out, (size_t)osz, "%s (%s)", name, id);
    else snprintf(out, (size_t)osz, "%.*s.. (%s)", room > 2 ? room - 2 : 0, name, id);
}

/* Keep sel inside a window of vis rows starting at *top. */
static void follow(int sel, int *top, int vis, int n) {
    if (sel < *top) *top = sel;
    if (sel >= *top + vis) *top = sel - vis + 1;
    if (*top > n - vis) *top = n - vis;
    if (*top < 0) *top = 0;
}

/* Up/Down with hold-repeat and wrap-around (v1.2.6 nav.c). */
static void move_sel(SceCtrlData *now, SceCtrlData *old, int *sel, int n) {
    if (n <= 0) return;
    if (nav_repeat(now, old, SCE_CTRL_DOWN)) *sel = (*sel + 1) % n;
    if (nav_repeat(now, old, SCE_CTRL_UP))   *sel = (*sel + n - 1) % n;
}

/* Full-screen message, any of X / O closes it. */
static void message(const char *title, const char *const *lines, int n, uint32_t first_col) {
    SceCtrlData old, now;
    drain(&old);
    while (1) {
        display_start(); display_clear(COLOR_BG);
        title_bar(title);
        for (int i = 0; i < n; i++)
            draw_text(MENU_X, TITLE_H + 12 + i * LINE_H,
                      i == 0 ? first_col : COLOR_TEXT, lines[i]);
        footer("[X] / [O] OK");
        display_end();
        sceCtrlPeekBufferPositive(0, &now, 1);
        if (pressed(&now, &old, SCE_CTRL_CROSS) || pressed(&now, &old, SCE_CTRL_CIRCLE)) break;
        old = now;
    }
    drain(&old);
}

static int ask_yes_no(const char *title, const char *const *lines, int n) {
    SceCtrlData old, now;
    drain(&old);
    while (1) {
        display_start(); display_clear(COLOR_BG);
        title_bar(title);
        for (int i = 0; i < n; i++)
            draw_text(MENU_X, TITLE_H + 12 + i * LINE_H, COLOR_TEXT, lines[i]);
        draw_text(MENU_X, TITLE_H + 12 + (n + 1) * LINE_H, COLOR_GREEN, "[X] Yes");
        draw_text(MENU_X + 16 * 12, TITLE_H + 12 + (n + 1) * LINE_H, COLOR_RED, "[O] No");
        footer("[X] Yes    [O] No");
        display_end();
        sceCtrlPeekBufferPositive(0, &now, 1);
        if (pressed(&now, &old, SCE_CTRL_CROSS))  { drain(&old); return 1; }
        if (pressed(&now, &old, SCE_CTRL_CIRCLE)) { drain(&old); return 0; }
        old = now;
    }
}

static void busy(const char *title, const char *line1, const char *line2) {
    display_start(); display_clear(COLOR_BG);
    title_bar(title);
    draw_text(MENU_X, TITLE_H + 12, COLOR_YELLOW, line1);
    if (line2) draw_text(MENU_X, TITLE_H + 12 + LINE_H, COLOR_DIM, line2);
    footer("Please wait");
    display_end();
}

/* ════════════════════════════════════════════════════════════════════════
 * Installed games (for names and "your games first")
 * ════════════════════════════════════════════════════════════════════════ */

/* Name of an installed Vita game from ux0:app/<ID>/sce_sys/param.sfo */
static int vita_installed_name(const char *id, char *out, int osz) {
    char p[96];
    snprintf(p, sizeof(p), "ux0:app/%s/sce_sys/param.sfo", id);
    int len = 0;
    char *b = read_all(p, &len, 64 * 1024);
    if (!b) return -1;
    char t[NAME_LEN];
    int r = sfo_get((unsigned char *)b, len, "STITLE", t, sizeof(t));
    if (r < 0 || !t[0]) r = sfo_get((unsigned char *)b, len, "TITLE", t, sizeof(t));
    free(b);
    if (r < 0 || !t[0]) return -1;
    snprintf(out, (size_t)osz, "%s", t);
    return 0;
}

static int is_vita_id(const char *s) {   /* PCSE00120 */
    if (strlen(s) != 9) return 0;
    for (int i = 0; i < 4; i++) if (s[i] < 'A' || s[i] > 'Z') return 0;
    for (int i = 4; i < 9; i++) if (s[i] < '0' || s[i] > '9') return 0;
    return 1;
}

/* A real Vita game in ux0:app? PCSI... are system/PSM apps (PSM Runtime is
 * PCSI00011), and the game's PARAM.SFO says CATEGORY "gd" for games. */
static int vita_is_game(const char *id) {
    if (!is_vita_id(id) || strncmp(id, "PCS", 3) || !strncmp(id, "PCSI", 4)) return 0;
    char p[96];
    snprintf(p, sizeof(p), "ux0:app/%s/sce_sys/param.sfo", id);
    int len = 0;
    char *b = read_all(p, &len, 64 * 1024);
    if (!b) return 0;
    char cat[8] = "";
    int r = sfo_get((unsigned char *)b, len, "CATEGORY", cat, sizeof(cat));
    free(b);
    return r < 0 || !strncmp(cat, "gd", 2);
}

/* Installed version: the update's (ux0:patch) if there is one, else the
 * game's. "01.03" -> "1.03". Empty if unknown. */
static void vita_installed_version(const char *id, char *out, int osz) {
    out[0] = '\0';
    static const char *const W[2] = { "ux0:patch/%s/sce_sys/param.sfo", "ux0:app/%s/sce_sys/param.sfo" };
    for (int i = 0; i < 2 && !out[0]; i++) {
        char p[96]; snprintf(p, sizeof(p), W[i], id);
        int len = 0;
        char *b = read_all(p, &len, 64 * 1024);
        if (!b) continue;
        char v[16] = "";
        if (sfo_get((unsigned char *)b, len, "APP_VER", v, sizeof(v)) == 0 && v[0])
            snprintf(out, (size_t)osz, "%s", v[0] == '0' && v[1] ? v + 1 : v);
        free(b);
    }
}

/* How the installed copy was made, as far as the card shows it:
 * 1 = retail / NoNpDrm (has a license or work.bin), 2 = decrypted dump
 * (Vitamin / MaiDump: neither), 0 = not installed. */
static int vita_copy_kind(const char *id) {
    char p[128];
    snprintf(p, sizeof(p), "ux0:app/%s", id);
    if (!file_exists(p)) return 0;
    snprintf(p, sizeof(p), "ux0:app/%s/sce_sys/package/work.bin", id);
    if (file_exists(p)) return 1;
    snprintf(p, sizeof(p), "ux0:license/app/%s", id);
    if (file_exists(p)) return 1;
    return 2;
}

/* PSP game IDs found on the memory card: ISOs and PSN games (EBOOT.PBP).
 * IDs are written like the database: "ULUS-10041". Compressed CSO files
 * are not read (they would need a decompressor). */
static char (*g_psp_owned)[12];
static int g_psp_owned_n;

static void psp_owned_add(const char *id9) {
    if (!g_psp_owned || g_psp_owned_n >= 512) return;
    char id[12];
    if (strlen(id9) == 9) snprintf(id, sizeof(id), "%.4s-%.5s", id9, id9 + 4);
    else                  snprintf(id, sizeof(id), "%.10s", id9);
    for (int i = 0; i < g_psp_owned_n; i++) if (!strcmp(g_psp_owned[i], id)) return;
    snprintf(g_psp_owned[g_psp_owned_n++], 12, "%s", id);
}

static void psp_scan_iso_dir(const char *dir, int depth) {
    SceUID d = sceIoDopen(dir);
    if (d < 0) return;
    SceIoDirent e;
    while (sceIoDread(d, &e) > 0) {
        if (e.d_name[0] == '.') continue;
        char p[256];
        snprintf(p, sizeof(p), "%s/%s", dir, e.d_name);
        if (SCE_S_ISDIR(e.d_stat.st_mode)) {
            if (depth < 1) psp_scan_iso_dir(p, depth + 1);
            continue;
        }
        int nl = strlen(e.d_name);
        if (nl < 5 || strcasecmp(e.d_name + nl - 4, ".iso") != 0) continue;
        SceUID fd = sceIoOpen(p, SCE_O_RDONLY, 0);
        if (fd < 0) continue;
        char id[11] = {0};
        /* The game ID ("ULUS-10041") sits in the volume descriptor */
        if (sceIoLseek(fd, 0x8373, SCE_SEEK_SET) == 0x8373 && sceIoRead(fd, id, 10) == 10
            && id[4] == '-') psp_owned_add(id);
        sceIoClose(fd);
    }
    sceIoDclose(d);
}

static void psp_scan_eboots(const char *dir) {
    SceUID d = sceIoDopen(dir);
    if (d < 0) return;
    SceIoDirent e;
    while (sceIoDread(d, &e) > 0) {
        if (e.d_name[0] == '.') continue;
        char p[256];
        snprintf(p, sizeof(p), "%s/%s/EBOOT.PBP", dir, e.d_name);
        SceUID fd = sceIoOpen(p, SCE_O_RDONLY, 0);
        if (fd < 0) continue;
        unsigned char h[16];
        if (sceIoRead(fd, h, 16) == 16 && !memcmp(h, "\0PBP", 4)) {
            uint32_t so = h[8] | h[9] << 8 | h[10] << 16 | (uint32_t)h[11] << 24;
            uint32_t eo = h[12] | h[13] << 8 | h[14] << 16 | (uint32_t)h[15] << 24;
            if (eo > so && eo - so <= 64 * 1024) {
                unsigned char *sfo = malloc(eo - so);
                if (sfo) {
                    char id[16];
                    if (sceIoLseek(fd, so, SCE_SEEK_SET) == (long)so &&
                        sceIoRead(fd, sfo, eo - so) == (int)(eo - so) &&
                        sfo_get(sfo, (int)(eo - so), "DISC_ID", id, sizeof(id)) == 0)
                        psp_owned_add(id);
                    free(sfo);
                }
            }
        }
        sceIoClose(fd);
    }
    sceIoDclose(d);
}

static void psp_scan_owned(void) {
    if (!g_psp_owned) g_psp_owned = malloc(512 * 12);
    g_psp_owned_n = 0;
    psp_scan_iso_dir("ux0:pspemu/ISO", 0);
    psp_scan_eboots("ux0:pspemu/PSP/GAME");
}

static int psp_is_owned(const char *id) {
    for (int i = 0; i < g_psp_owned_n; i++)
        if (!strcasecmp(g_psp_owned[i], id)) return 1;
    return 0;
}

/* ════════════════════════════════════════════════════════════════════════
 * Plugin status and setup
 * ════════════════════════════════════════════════════════════════════════ */

typedef struct {
    /* VitaCheat */
    const char *skprx;      /* found kernel plugin, or NULL */
    int  cfg_state;         /* 1 on in config.txt, 0 switched off (#), -1 not listed */
    int  suprx, font;       /* files found */
    int  vc_build;          /* 6 = z06 (3.65+), 4 = z04 (3.60), 0 unknown */
    int  fw365;             /* firmware is 3.65 or newer */
    int  cfg_ux0;           /* the active config.txt is on ux0: (VitaCheat wants ur0:tai) */
    /* PSP: TempAR (built in) and CWCheat (optional download) */
    int  tp_prx;            /* TempAR installed in seplugins/TempAR/ */
    int  tp_state;          /* game.txt: 1 on, 0 off, -1 missing */
    int  tp_bundled;        /* the copy inside this app is there */
    int  cw_prx;            /* cwcheat.prx found */
    int  cw_at;             /* which CW_PRX_AT entry */
    int  cw_state;          /* game.txt: 1 on, 0 off, -1 missing */
    int  psp_active;        /* PSP_NONE / PSP_TEMPAR / PSP_CWCHEAT */
    int  psp_both;          /* both switched on in game.txt (a problem) */
    long psp_db;            /* size of the active plugin's cheat.db, -1 none */
} PlugStatus;

/* Find a line containing needle (case-insensitive); state 1 = on,
 * 0 = commented out with '#', -1 = none. *line_off = start of that line. */
static int find_cfg_line(const char *buf, const char *needle, int *line_off) {
    int best = -1, nlen = strlen(needle);
    const char *p = buf;
    while (*p) {
        const char *e = p;
        while (*e && *e != '\n') e++;
        for (const char *q = p; q + nlen <= e; q++) {
            if (!strncasecmp(q, needle, (size_t)nlen)) {
                const char *s = skip_sp(p);
                int st = (*s == '#') ? 0 : 1;
                if (st > best) { best = st; if (line_off) *line_off = (int)(p - buf); }
                break;
            }
        }
        p = *e ? e + 1 : e;
    }
    return best;
}

/* State of one plugin's line in game.txt: 1 on, 0 off, -1 missing.
 * want_path (the ms0:/ path of the file that is really there): a line that
 * points somewhere else counts as off, because it would load nothing. */
static int gametxt_state(const char *buf, const char *needle, const char *want_path) {
    int off = 0;
    int st = find_cfg_line(buf, needle, &off);
    if (st != 1) return st;                  /* -1 missing, 0 commented */
    const char *e = buf + off;
    while (*e && *e != '\n' && *e != '\r') e++;
    if (want_path) {
        char line[256];
        int ll = (int)(e - (buf + off));
        if (ll > 255) ll = 255;
        memcpy(line, buf + off, (size_t)ll); line[ll] = '\0';
        if (!ci_has(line, want_path + 4)) return 0;     /* compare without "ms0:" */
    }
    while (e > buf + off && (e[-1] == ' ' || e[-1] == '\t')) e--;
    return (e > buf + off && e[-1] == '1') ? 1 : 0;   /* "... 1" = on */
}

/* Which cheat.db the PSP side uses: the one in the folder of the plugin
 * that is switched on in game.txt. With none on, TempAR's if TempAR has
 * been copied, else CWCheat's. */
static const char *psp_db_path(void) {
    int tp_on = 0, cw_on = 0;
    char *g = read_all(CW_GAMETXT, NULL, 1024 * 1024);
    if (g) {
        tp_on = file_exists(TP_PRX) && gametxt_state(g, "tempar.prx", TP_LINE) == 1;
        if (!tp_on)
            for (int i = 0; i < CW_PRX_N && !cw_on; i++)
                if (file_exists(CW_PRX_AT[i][0]))
                    cw_on = gametxt_state(g, "cwcheat.prx", CW_PRX_AT[i][1]) == 1;
        free(g);
    }
    if (tp_on) return TP_DB;
    if (cw_on) return CW_DB;
    return file_exists(TP_PRX) ? TP_DB : CW_DB;
}

static void plug_status(PlugStatus *s) {
    memset(s, 0, sizeof(*s));
    for (int i = 0; i < VC_SKPRX_N; i++)
        if (file_exists(VC_SKPRX[i])) { s->skprx = VC_SKPRX[i]; break; }
    s->cfg_state = -1;
    const char *cfg = plugins_get_config_path();
    if (cfg && cfg[0] && cfg[0] != '(') {
        char *b = read_all(cfg, NULL, 256 * 1024);
        if (b) { s->cfg_state = find_cfg_line(b, "vitacheat.skprx", NULL); free(b); }
    }
    s->suprx = file_exists(VC_SUPRX);
    s->font  = file_exists(VC_FONT);
    if (s->skprx) {
        long z = file_size(s->skprx);
        s->vc_build = z == VC_Z06_SIZE ? 6 : z == VC_Z04_SIZE ? 4 : 0;
    }
    s->fw365 = g_compat.fw_tier != FW_UNKNOWN && g_compat.fw_tier >= FW_365_HENCORE;
    s->cfg_ux0 = cfg && !strncmp(cfg, "ux0:", 4);

    s->tp_prx = file_exists(TP_PRX);
    s->tp_bundled = file_exists(TP_APP_PRX);
    for (int i = 0; i < CW_PRX_N; i++)
        if (file_exists(CW_PRX_AT[i][0])) { s->cw_prx = 1; s->cw_at = i; break; }
    s->tp_state = s->cw_state = -1;
    char *g = read_all(CW_GAMETXT, NULL, 1024 * 1024);
    if (g) {
        s->tp_state = gametxt_state(g, "tempar.prx", s->tp_prx ? TP_LINE : NULL);
        s->cw_state = gametxt_state(g, "cwcheat.prx", s->cw_prx ? CW_PRX_AT[s->cw_at][1] : NULL);
        free(g);
    }
    int tp_on = s->tp_prx && s->tp_state == 1;
    int cw_on = s->cw_prx && s->cw_state == 1;
    s->psp_both = tp_on && cw_on;
    s->psp_active = tp_on ? PSP_TEMPAR : cw_on ? PSP_CWCHEAT : PSP_NONE;
    s->psp_db = file_size(psp_db_path());
}

/* Add the VitaCheat kernel plugin to *KERNEL of the active config.txt, or
 * switch its line back on. Backup: <config>.before_vitacheat */
static int vitacheat_enable(const char *skprx, int replace_other) {
    const char *cfg = plugins_get_config_path();
    if (!cfg || !cfg[0] || cfg[0] == '(') return -10;
    int len = 0;
    char *b = read_all(cfg, &len, 256 * 1024);
    if (!b) return -11;
    plugins_snapshot("before_vitacheat");
    char *out = malloc((size_t)len + 256);
    if (!out) { free(b); return -12; }
    int off = 0, n = 0;
    int st = find_cfg_line(b, "vitacheat.skprx", &off);
    if (st == 1 && replace_other) {                  /* point the line at skprx */
        const char *e = b + off;
        while (*e && *e != '\n' && *e != '\r') e++;
        memcpy(out, b, (size_t)off); n = off;
        n += snprintf(out + n, 256, "%s", skprx);
        memcpy(out + n, e, (size_t)(len - (int)(e - b))); n += len - (int)(e - b);
    } else if (st == 0) {                                   /* "# ...vitacheat.skprx": uncomment */
        const char *s = b + off;
        while (*s == ' ' || *s == '\t' || *s == '#') s++;
        memcpy(out, b, (size_t)off); n = off;
        int rest = len - (int)(s - b);
        memcpy(out + n, s, (size_t)rest); n += rest;
    } else {
        const char *k = strstr(b, "*KERNEL");
        if (k) {                                     /* after the *KERNEL line */
            const char *nl = strchr(k, '\n');
            int at = nl ? (int)(nl - b) + 1 : len;
            memcpy(out, b, (size_t)at); n = at;
            if (!nl) out[n++] = '\n';
            n += snprintf(out + n, 256, "%s\n", skprx);
            memcpy(out + n, b + at, (size_t)(len - at)); n += len - at;
        } else {                                     /* no *KERNEL section yet */
            n = snprintf(out, 256, "*KERNEL\n%s\n", skprx);
            memcpy(out + n, b, (size_t)len); n += len;
        }
    }
    int r = safe_write(cfg, out, n, 0);
    free(out); free(b);
    plugins_load();
    return r;
}

/* Set one plugin's line in Adrenaline's game.txt to on (1) or off (0).
 * A missing line is added only when turning it on. The file's own line
 * endings are kept. */
static int gametxt_set(const char *needle, const char *line_path, int on) {
    sceIoMkdir("ux0:pspemu", 0777);
    sceIoMkdir("ux0:pspemu/seplugins", 0777);
    int len = 0;
    char *b = read_all(CW_GAMETXT, &len, 1024 * 1024);
    if (!b) {
        /* never replace a game.txt we could not read: other plugins are in it */
        if (file_exists(CW_GAMETXT)) return -13;
        if (!on) return 0;                           /* nothing to turn off */
        b = malloc(1);
        if (!b) return -12;
        b[0] = '\0'; len = 0;
    }
    char *out = malloc((size_t)len + 160);
    if (!out) { free(b); return -12; }
    int crlf = strstr(b, "\r\n") != NULL;
    int off = 0, n = 0;
    int st = find_cfg_line(b, needle, &off);
    if (st >= 0) {                                   /* rewrite that line */
        const char *e = b + off;
        while (*e && *e != '\n') e++;
        int line_crlf = (e > b + off && e[-1] == '\r');
        memcpy(out, b, (size_t)off); n = off;
        n += snprintf(out + n, 160, "%s %d%s", line_path, on ? 1 : 0, line_crlf ? "\r" : "");
        int rest = len - (int)(e - b);
        memcpy(out + n, e, (size_t)rest); n += rest;
    } else if (on) {                                 /* add it at the end */
        memcpy(out, b, (size_t)len); n = len;
        if (n > 0 && out[n - 1] != '\n') { if (crlf) out[n++] = '\r'; out[n++] = '\n'; }
        n += snprintf(out + n, 160, "%s 1%s", line_path, crlf ? "\r\n" : "\n");
    } else {                                         /* off and not listed */
        free(out); free(b);
        return 0;
    }
    /* the very first time this app changes game.txt, keep the original */
    /* (an empty backup = there was no game.txt, putting it back empties it) */
    if (!file_exists(GT_BAK)) safe_write(GT_BAK, b, len, 0);
    int r = safe_write(CW_GAMETXT, out, n, 0);
    free(out); free(b);
    return r;
}

/* Only one PSP cheat plugin should run: switch `use` on, the other off.
 * The cheat.db (with your on/off choices) moves along to the folder of
 * the plugin you switch to, if that plugin has none yet. */
static int psp_use_plugin(int use, const PlugStatus *s) {
    const char *from = (use == PSP_TEMPAR) ? CW_DB : TP_DB;
    const char *to   = (use == PSP_TEMPAR) ? TP_DB : CW_DB;
    int r;
    if (use == PSP_TEMPAR) {
        r = gametxt_set("tempar.prx", TP_LINE, 1);
        if (r == 0) r = gametxt_set("cwcheat.prx", s->cw_prx ? CW_PRX_AT[s->cw_at][1] : CW_PRX_AT[0][1], 0);
    } else if (use == PSP_CWCHEAT) {
        r = gametxt_set("cwcheat.prx", CW_PRX_AT[s->cw_at][1], 1);
        if (r == 0) r = gametxt_set("tempar.prx", TP_LINE, 0);
    } else {
        r = gametxt_set("tempar.prx", TP_LINE, 0);
        if (r == 0) r = gametxt_set("cwcheat.prx", s->cw_prx ? CW_PRX_AT[s->cw_at][1] : CW_PRX_AT[0][1], 0);
        return r;
    }
    if (r == 0 && !file_exists(to) && file_exists(from)) {
        int len = 0;
        char *b = read_all(from, &len, 48 * 1024 * 1024);
        if (b) { safe_write(to, b, len, 0); free(b); }   /* best effort */
    }
    return r;
}

/* Forward: download helpers live further down */
static int wifi_ready(void);
static int fetch_simple(const char *url, int cap, const char *title, const char *line,
                        char **out, int *len);

/* Download the VitaCheat build that matches this firmware from the
 * VitaCheat repo and put its three files where the plugin expects them:
 *   vitacheat.skprx -> ur0:tai/   vitacheat.suprx -> ux0:vitacheat/
 *   font.dat        -> ux0:vitacheat/font/
 * then point config.txt (*KERNEL) at ur0:tai/vitacheat.skprx. */
static int vitacheat_install(int fw365, char *msg, int msz) {
    const char *T = "Cheat Manager > Install VitaCheat";
    if (!wifi_ready()) { snprintf(msg, (size_t)msz, "WiFi is not connected."); return -1; }
    int zlen = 0;
    char *zip = NULL;
    {
        int r = fetch_simple(fw365 ? URL_VC_Z06 : URL_VC_Z04, 16 * 1024 * 1024, T,
                                fw365 ? "Downloading VitaCheat z06 (3.65+), 4 MB"
                                      : "Downloading VitaCheat z04 (3.60)", &zip, &zlen);
        if (r < 0) { snprintf(msg, (size_t)msz, "Download failed (0x%08X).", (unsigned)r); return r; }
    }
    busy(T, "Unpacking...", NULL);
    static const char *const NAMES[3] = { "vitacheat.skprx", "vitacheat.suprx", "font/font.dat" };
    static const char *const DEST[3]  = { VC_SKPRX_UR0, VC_SUPRX, VC_FONT };
    char *f[3] = { NULL, NULL, NULL };
    int fl[3] = { 0, 0, 0 };
    for (int i = 0; i < 3; i++) {
        f[i] = zipx_get(zip, zlen, NAMES[i], &fl[i]);
        if (!f[i]) {
            snprintf(msg, (size_t)msz, "The download has no %s. Nothing changed.", NAMES[i]);
            for (int k = 0; k < 3; k++) free(f[k]);
            free(zip);
            return -2;
        }
    }
    free(zip);
    busy(T, "Copying the plugin files...", NULL);
    sceIoMkdir(VC_DIR, 0777);
    sceIoMkdir(VC_DIR "/font", 0777);
    sceIoMkdir(VC_DB_DIR, 0777);
    int r = 0;
    for (int i = 0; i < 3 && r == 0; i++) r = safe_write(DEST[i], f[i], fl[i], 0);
    for (int k = 0; k < 3; k++) free(f[k]);
    if (r < 0) { snprintf(msg, (size_t)msz, "Could not copy the files (0x%08X).", (unsigned)r); return r; }
    r = vitacheat_enable(VC_SKPRX_UR0, 1);
    if (r < 0) { snprintf(msg, (size_t)msz, "Files copied, config.txt not saved (0x%08X).", (unsigned)r); return r; }
    snprintf(msg, (size_t)msz, "VitaCheat %s installed. REBOOT, then L + Right in game.",
             fw365 ? "z06" : "z04");
    return 0;
}

/* Copy one file from inside the app, checking size and SHA-256 first. */
static int copy_checked(const char *src, const char *dst, int size, const char *sha) {
    int len = 0;
    char *b = read_all(src, &len, 4 * 1024 * 1024);
    if (!b) return -20;
    char hex[65];
    update_sha256_hex(b, (size_t)len, hex);
    if (len != size || strcmp(hex, sha) != 0) { free(b); return -21; }
    int r = safe_write(dst, b, len, 0);
    free(b);
    return r;
}

static void put_le32(unsigned char *p, uint32_t v) {
    p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24);
}
static void put_le16(unsigned char *p, uint16_t v) {
    p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8);
}

/* Write TempAR's config.bin (see TP_CFG above). */
static int tempar_write_config(void) {
    unsigned char c[TP_CFG_LEN];
    int len = 0;
    char *old = read_all(TP_CFG, &len, 4096);
    if (old && len >= TP_CFG_LEN && (unsigned char)old[0] == TP_CFG_VER) {
        memcpy(c, old, TP_CFG_LEN);                  /* keep the user's settings */
    } else {                                         /* TempAR's own defaults */
        memset(c, 0, sizeof(c));
        c[0] = TP_CFG_VER;                           /* ver */
        memset(c + 2, 0xFF, 6);                      /* mac */
        put_le32(c + 12, PSPK_NOTE);                 /* trigger_key */
        put_le32(c + 16, PSPK_SELECT | PSPK_VOLDOWN);/* screen_key */
        put_le32(c + 21, 15000);                     /* cheat_hz */
        put_le32(c + 34, 5000);                      /* max_text_rows */
        put_le16(c + 38, 1024);                      /* max_cheats */
        put_le16(c + 40, 2048);                      /* max_blocks */
        put_le32(c + 43, 0x08800000);                /* address_start */
        put_le32(c + 47, 0x09FFFFFF);                /* address_end */
    }
    free(old);
    put_le32(c + 8, TP_MENU_KEY);                    /* menu_key */
    c[20] = 1;                                       /* cheat_pause */
    c[32] = 1;                                       /* cheat_status */
    return safe_write(TP_CFG, (const char *)c, TP_CFG_LEN, 0);
}

/* TempAR is built into the app: copy it to ux0:pspemu/seplugins/TempAR/
 * and make it the PSP cheat plugin. */
static int tempar_install(const PlugStatus *s, char *msg, int msz) {
    sceIoMkdir("ux0:pspemu", 0777);
    sceIoMkdir("ux0:pspemu/seplugins", 0777);
    sceIoMkdir(TP_DIR, 0777);
    int r = copy_checked(TP_APP_PRX, TP_PRX, TP_PRX_SIZE, TP_PRX_SHA);
    if (r == 0) r = copy_checked(TP_APP_LITE, TP_LITE, TP_LITE_SIZE, TP_LITE_SHA);
    if (r == 0) {
        int ll = 0;
        char *lic = read_all(TP_APP_LICENSE, &ll, 64 * 1024);
        if (lic) { safe_write(TP_DIR "/LICENSE.txt", lic, ll, 0); free(lic); }
    }
    if (r == -20) { snprintf(msg, (size_t)msz, "TempAR is missing from this app. Reinstall the VPK."); return r; }
    if (r == -21) { snprintf(msg, (size_t)msz, "TempAR in this app is damaged. Reinstall the VPK."); return r; }
    if (r < 0)    { snprintf(msg, (size_t)msz, "Could not copy TempAR (0x%08X).", (unsigned)r); return r; }
    r = tempar_write_config();
    if (r < 0)    { snprintf(msg, (size_t)msz, "Could not save TempAR's settings (0x%08X).", (unsigned)r); return r; }
    r = psp_use_plugin(PSP_TEMPAR, s);
    if (r < 0) { snprintf(msg, (size_t)msz, "Copied, game.txt not saved (0x%08X).", (unsigned)r); return r; }
    snprintf(msg, (size_t)msz, "TempAR is on. Restart Adrenaline.");
    return 0;
}

/* Download CWCheat 0.2.3 (Takka's 6.20/6.60 build) from the Internet
 * Archive, check it and copy it to ux0:pspemu/seplugins/cwcheat/. */
static int cwcheat_download(char *msg, int msz) {
    const char *T = "Cheat Manager > Install CWCheat";
    if (!wifi_ready()) { snprintf(msg, (size_t)msz, "WiFi is not connected."); return -1; }
    char *zip = NULL;
    int zlen = 0;
    int r = fetch_simple(URL_CW_PRX, 1024 * 1024, T, "Downloading CWCheat from archive.org", &zip, &zlen);
    if (r < 0) { snprintf(msg, (size_t)msz, "Download failed (0x%08X).", (unsigned)r); return r; }
    int plen = 0;
    char *prx = zipx_get(zip, zlen, "cwcheat.prx", &plen);
    free(zip);
    if (!prx) { snprintf(msg, (size_t)msz, "The download has no cwcheat.prx. Nothing changed."); return -2; }
    char hex[65];
    update_sha256_hex(prx, (size_t)plen, hex);
    if (plen != CW_PRX_SIZE || strcmp(hex, CW_PRX_SHA) != 0) {
        free(prx);
        snprintf(msg, (size_t)msz, "Unexpected file (checksum). Nothing installed.");
        return -3;
    }
    sceIoMkdir("ux0:pspemu", 0777);
    sceIoMkdir("ux0:pspemu/seplugins", 0777);
    sceIoMkdir(CW_DIR, 0777);
    r = safe_write(CW_PRX, prx, plen, 0);
    free(prx);
    if (r < 0) { snprintf(msg, (size_t)msz, "Could not copy cwcheat.prx (0x%08X).", (unsigned)r); return r; }
    return 0;
}

/* CWCheat starts with "Enable cheats" set to No, so cheats turned on here
 * would not run. Set "CHEAT ENABLE = 1" in its CWCHEAT.INI.
 * 1 changed, 0 already on, -1 no CWCHEAT.INI yet (CWCheat makes it). */
static int cwcheat_enable_cheats(void) {
    int len = 0;
    char *b = read_all(CW_INI, &len, 64 * 1024);
    if (!b) return -1;
    const char *k = strstr(b, "CHEAT ENABLE");
    int r = -1;
    if (k) {
        const char *q = strchr(k, '=');
        const char *nl = strchr(k, '\n');
        if (q && (!nl || q < nl)) {
            q++;
            while (*q == ' ' || *q == '\t') q++;
            if (*q == '1') r = 0;
            else if (*q == '0') r = write_byte_at(CW_INI, (long)(q - b), '1') == 0 ? 1 : -1;
        }
    }
    free(b);
    return r;
}

static const char *psp_name(int p) {
    return p == PSP_TEMPAR ? "TempAR" : p == PSP_CWCHEAT ? "CWCheat" : "none";
}

/* Plugin Setup: what is installed, and four things you can do. */
static void plugin_setup_screen(void) {
    static const char *const ACT[5] = {
        "VitaCheat: install / turn on (Vita games)",
        "TempAR: use for PSP games (built in, recommended)",
        "CWCheat: use for PSP games (download, optional)",
        "Turn off the PSP cheat plugin",
        "Put back my original game.txt",
    };
    SceCtrlData old, now;
    PlugStatus s;
    plug_status(&s);
    char msg[80] = "";
    uint32_t msgcol = COLOR_GREEN;
    int sel = 0;
    drain(&old);
    while (1) {
        int wrong_build = s.skprx && s.vc_build && ((s.vc_build == 6) != s.fw365);
        int vc_ok = s.skprx && !wrong_build && s.cfg_state == 1 && s.suprx && s.font;
        display_start(); display_clear(COLOR_BG);
        title_bar("Cheat Manager > Plugin Setup");
        int y = TITLE_H + 6;
        char t[96];

        /* status: Vita */
        draw_text(MENU_X, y, COLOR_YELLOW, "Vita games: VitaCheat"); y += LINE_H;
        if (vc_ok)
            snprintf(t, sizeof(t), "  Ready (%s). Reboot once after setup.", s.vc_build == 6 ? "z06" : s.vc_build == 4 ? "z04" : "installed");
        else if (!s.skprx)       snprintf(t, sizeof(t), "  Not installed.");
        else if (wrong_build)    snprintf(t, sizeof(t), "  WRONG BUILD for %s: reinstall it below.", s.fw365 ? "3.65+" : "3.60");
        else if (!s.suprx || !s.font) snprintf(t, sizeof(t), "  Files missing: reinstall it below.");
        else                     snprintf(t, sizeof(t), "  Installed but not in config.txt.");
        draw_text(MENU_X, y, vc_ok ? COLOR_GREEN : COLOR_RED, t); y += LINE_H;
        if (s.cfg_ux0) { draw_text(MENU_X, y, COLOR_RED, "  Your config is in ux0:tai. VitaCheat needs ur0:tai."); y += LINE_H; }

        /* status: PSP */
        draw_text(MENU_X, y, COLOR_YELLOW, "PSP games in Adrenaline: one cheat plugin"); y += LINE_H;
        if (s.psp_both)
            snprintf(t, sizeof(t), "  TempAR AND CWCheat are both on: pick one below.");
        else if (s.psp_active)
            snprintf(t, sizeof(t), "  Using %s. cheat.db: %s", psp_name(s.psp_active),
                     s.psp_db >= 0 ? "yes" : "none yet (use Download)");
        else
            snprintf(t, sizeof(t), "  None on. TempAR is built in: pick it below.");
        draw_text(MENU_X, y, s.psp_both ? COLOR_RED : s.psp_active ? COLOR_GREEN : COLOR_YELLOW, t); y += LINE_H;
        snprintf(t, sizeof(t), "  TempAR %s   CWCheat %s",
                 s.tp_prx ? (s.tp_state == 1 ? "[on]" : "[off]") : "[not copied]",
                 s.cw_prx ? (s.cw_state == 1 ? "[on]" : "[off]") : "[not installed]");
        draw_text(MENU_X, y, COLOR_DIM, t); y += LINE_H + 8;

        /* actions */
        for (int i = 0; i < 5; i++) {
            draw_row(y, i == sel, ACT[i], COLOR_TEXT, NULL, 0);
            y += LINE_H;
        }
        y += 6;
        if (msg[0]) { draw_text(MENU_X, y, msgcol, msg); y += LINE_H; }
        /* how to open the menus in a game */
        int hy = FOOTER_Y - LINE_H * 2 - 4;
        if (hy > y) {
            draw_text(MENU_X, hy, COLOR_DIM, "In game: VitaCheat L+Right.  TempAR L+R+SELECT.");
            draw_text(MENU_X, hy + LINE_H, COLOR_DIM, "CWCheat: hold SELECT for 3 seconds.");
        }
        footer("[X] Do it   [O] Back");
        display_end();

        sceCtrlPeekBufferPositive(0, &now, 1);
        move_sel(&now, &old, &sel, 5);
        if (pressed(&now, &old, SCE_CTRL_CIRCLE)) break;
        if (pressed(&now, &old, SCE_CTRL_CROSS)) {
            int r = 0;
            msg[0] = '\0';
            if (sel == 0) {                                  /* VitaCheat */
                if (vc_ok) {
                    const char *q[] = { "VitaCheat is already installed and on.", "Download and reinstall it anyway?" };
                    if (ask_yes_no("Cheat Manager > VitaCheat", q, 2))
                        r = vitacheat_install(s.fw365, msg, sizeof(msg));
                } else if (s.skprx && !wrong_build && s.suprx && s.font) {
                    r = vitacheat_enable(s.skprx, 0);
                    snprintf(msg, sizeof(msg), r == 0 ? "VitaCheat added to config.txt. REBOOT to load it."
                                                      : "Could not save config.txt (0x%08X).", (unsigned)r);
                } else {
                    const char *q[] = {
                        s.fw365 ? "Download VitaCheat z06 (for 3.65 and newer)" : "Download VitaCheat z04 (for 3.60)",
                        "from github.com/r0ah/vitacheat and install it?", "",
                        "Files go to ur0:tai/ and ux0:vitacheat/, and",
                        "config.txt gets the *KERNEL line (backup first).",
                    };
                    if (ask_yes_no("Cheat Manager > Install VitaCheat", q, 5))
                        r = vitacheat_install(s.fw365, msg, sizeof(msg));
                }
            } else if (sel == 1) {                           /* TempAR */
                r = tempar_install(&s, msg, sizeof(msg));
            } else if (sel == 2) {                           /* CWCheat */
                if (!s.cw_prx) {
                    const char *q[] = {
                        "Download CWCheat 0.2.3 (Takka's 6.20/6.60 build)",
                        "from archive.org and use it for PSP games?", "",
                        "TempAR (built in) is recommended instead. CWCheat",
                        "is from 2009; use it only if you prefer it.",
                    };
                    if (!ask_yes_no("Cheat Manager > Install CWCheat", q, 5)) { drain(&old); old = now; continue; }
                    r = cwcheat_download(msg, sizeof(msg));
                    plug_status(&s);
                }
                if (r == 0) {
                    r = psp_use_plugin(PSP_CWCHEAT, &s);
                    if (r < 0) snprintf(msg, sizeof(msg), "Could not save game.txt (0x%08X).", (unsigned)r);
                    else if (cwcheat_enable_cheats() < 0)
                        snprintf(msg, sizeof(msg), "CWCheat on. In its menu set Enable cheats [Y].");
                    else
                        snprintf(msg, sizeof(msg), "CWCheat is on. Restart Adrenaline.");
                }
            } else if (sel == 4) {                           /* original game.txt */
                int bl = 0;
                char *bk = read_all(GT_BAK, &bl, 1024 * 1024);
                if (!bk) {
                    snprintf(msg, sizeof(msg), "No backup yet: nothing was changed here.");
                    r = -1;
                } else {
                    const char *q[] = {
                        "Put back game.txt as it was before the Cheat",
                        "Manager first changed it?", "",
                        "Plugins added here since then (TempAR, CWCheat,",
                        "GTA plugins) are switched off again. Their files",
                        "stay, so you can turn them on later.",
                    };
                    if (ask_yes_no("Cheat Manager > Original game.txt", q, 6)) {
                        r = safe_write(CW_GAMETXT, bk, bl, 0);
                        snprintf(msg, sizeof(msg), r == 0 ? "Original game.txt is back. Restart Adrenaline."
                                                          : "Could not save game.txt (0x%08X).", (unsigned)r);
                    }
                    free(bk);
                }
            } else {                                         /* off */
                r = psp_use_plugin(PSP_NONE, &s);
                snprintf(msg, sizeof(msg), r == 0 ? "PSP cheat plugin turned off. Restart Adrenaline."
                                                  : "Could not save game.txt (0x%08X).", (unsigned)r);
            }
            msgcol = r == 0 ? COLOR_GREEN : COLOR_RED;
            plug_status(&s);
            drain(&old);
        }
        old = now;
    }
    drain(&old);
}

/* ════════════════════════════════════════════════════════════════════════
 * Cheat list for one game (shared by Vita and PSP)
 * ════════════════════════════════════════════════════════════════════════ */

typedef struct {
    long off;                 /* file offset of the 0/1 character */
    char name[NAME_LEN];
} Cheat;

/* Collect "_V0/_V1" (Vita) or "_C0/_C1" (PSP) lines from buf[from..to). */
static int collect_cheats(const char *buf, long from, long to, char tag, Cheat *out, int max) {
    int n = 0;
    long i = from;
    while (i < to && n < max) {
        const char *l = buf + i;
        const char *s = skip_sp(l);
        /* _V0/_V1 (VitaCheat), _C0/_C1 (CWCheat) and _C2 (TempAR "always on") */
        if (s[0] == '_' && s[1] == tag && (s[2] == '0' || s[2] == '1' || (tag == 'C' && s[2] == '2'))) {
            out[n].off = (long)(s + 2 - buf);
            clean_name(out[n].name, NAME_LEN, skip_sp(s + 3));
            if (!out[n].name[0]) snprintf(out[n].name, NAME_LEN, "(no name)");
            n++;
        }
        const char *nl = memchr(l, '\n', (size_t)(to - i));
        if (!nl) break;
        i = (long)(nl - buf) + 1;
    }
    return n;
}

/* Returns the number of cheats left on. */
static int cheat_list_screen(const char *title, const char *path, char *buf,
                             Cheat *ch, int n, const char *info, const char *howto) {
    SceCtrlData old, now;
    int sel = 0, top = 0;
    const int list_y = TITLE_H + 8 + LINE_H * 2;
    const int vis = (FOOTER_Y - LINE_H - 8 - list_y) / ROW_H;
    char msg[64] = "";
    drain(&old);
    while (1) {
        int on = 0;
        for (int i = 0; i < n; i++) if (buf[ch[i].off] != '0') on++;

        display_start(); display_clear(COLOR_BG);
        title_bar(title);
        char t[96];
        snprintf(t, sizeof(t), "%d cheat%s, %d on.  %s", n, n == 1 ? "" : "s", on, info ? info : "");
        draw_text(MENU_X, TITLE_H + 8, COLOR_TEXT, t);
        draw_text(MENU_X, TITLE_H + 8 + LINE_H, COLOR_DIM,
                  "ON = turns on by itself when the game starts.");
        follow(sel, &top, vis, n);
        for (int i = top; i < n && i < top + vis; i++) {
            int is_on = buf[ch[i].off] != '0';
            draw_row(list_y + (i - top) * ROW_H, i == sel, ch[i].name, COLOR_TEXT,
                     is_on ? "[ON]" : "[OFF]", is_on ? COLOR_GREEN : COLOR_DIM);
        }
        if (top > 0)          draw_text(SCREEN_W - 24, list_y, COLOR_DIM, "^");
        if (top + vis < n)    draw_text(SCREEN_W - 24, list_y + (vis - 1) * ROW_H, COLOR_DIM, "v");
        draw_text(MENU_X, FOOTER_Y - LINE_H - 2, msg[0] ? COLOR_RED : COLOR_DIM, msg[0] ? msg : howto);
        footer("[X] On/Off  [Sq] All off  [O] Back");
        display_end();

        sceCtrlPeekBufferPositive(0, &now, 1);
        move_sel(&now, &old, &sel, n);
        if (pressed(&now, &old, SCE_CTRL_CIRCLE)) break;
        if (pressed(&now, &old, SCE_CTRL_CROSS) && n > 0) {
            char c = buf[ch[sel].off] != '0' ? '0' : '1';
            int r = write_byte_at(path, ch[sel].off, c);
            if (r == 0) { buf[ch[sel].off] = c; msg[0] = '\0'; }
            else snprintf(msg, sizeof(msg), "Could not save (0x%08X)", (unsigned)r);
        }
        if (pressed(&now, &old, SCE_CTRL_SQUARE)) {
            for (int i = 0; i < n; i++) {
                if (buf[ch[i].off] == '0') continue;
                int r = write_byte_at(path, ch[i].off, '0');
                if (r == 0) buf[ch[i].off] = '0';
                else { snprintf(msg, sizeof(msg), "Could not save (0x%08X)", (unsigned)r); break; }
            }
        }
        old = now;
    }
    drain(&old);
    int on = 0;
    for (int i = 0; i < n; i++) if (buf[ch[i].off] != '0') on++;
    return on;
}

/* ════════════════════════════════════════════════════════════════════════
 * Downloads
 * ════════════════════════════════════════════════════════════════════════ */

typedef struct {
    char *mem; int cap, len;
    int over;                         /* body did not fit */
    const char *title, *line;         /* for the progress screen */
    int cancelled;
} Dl;

static int dl_cb(void *ctx, const uint8_t *d, size_t n, uint64_t total) {
    Dl *dl = (Dl *)ctx;
    if (dl->len + (int)n > dl->cap) { dl->over = 1; return 1; }
    memcpy(dl->mem + dl->len, d, n);
    dl->len += (int)n;
    /* progress + O to cancel, a few times a second is enough */
    static int tick;
    if ((++tick & 15) == 0) {
        char p[64];
        if (total) snprintf(p, sizeof(p), "%d KB of %d KB   [O] Cancel", dl->len / 1024, (int)(total / 1024));
        else       snprintf(p, sizeof(p), "%d KB   [O] Cancel", dl->len / 1024);
        busy(dl->title, dl->line, p);
        SceCtrlData c;
        sceCtrlPeekBufferPositive(0, &c, 1);
        if (c.buttons & SCE_CTRL_CIRCLE) { dl->cancelled = 1; return 1; }
    }
    return 0;
}

/* GET url into a new heap buffer (0-terminated). 0 ok, -404 not found, other <0 error. */
static int fetch(const char *url, int cap, Dl *dl) {
    dl->mem = malloc((size_t)cap + 1);
    if (!dl->mem) return -12;
    dl->cap = cap; dl->len = 0; dl->over = 0; dl->cancelled = 0;
    int r = https_get(url, strstr(url, "api.github.com") ? "application/vnd.github+json" : "*/*",
                      dl_cb, dl);
    if (dl->over) r = -13;
    if (r != 0) { free(dl->mem); dl->mem = NULL; return r; }
    dl->mem[dl->len] = '\0';
    return 0;
}

/* GET into a new buffer for callers that do not need the Dl details. */
static int fetch_simple(const char *url, int cap, const char *title, const char *line,
                        char **out, int *len) {
    Dl dl = { .title = title, .line = line };
    busy(title, line, NULL);
    int r = fetch(url, cap, &dl);
    if (r < 0) return dl.cancelled ? -2 : r;
    *out = dl.mem;
    *len = dl.len;
    return 0;
}

static int wifi_ready(void) {
    net_ensure_init();
    SceNetCtlInfo info;
    return sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_IP_ADDRESS, &info) >= 0;
}

/* New .psv text in mem: turn back on the cheats that were on in the old file
 * (same name), so updating never loses your choices. Returns how many. */
static int keep_vita_choices(const char *oldpath, char *mem, int len) {
    static Cheat oc[MAX_CHEATS], nc[MAX_CHEATS];
    /* Some database files have cheats marked on (_V1). A downloaded file
     * starts with every cheat OFF: only cheats YOU turned on come back on. */
    int nn = collect_cheats(mem, 0, len, 'V', nc, MAX_CHEATS);
    for (int j = 0; j < nn; j++) mem[nc[j].off] = '0';
    char *ob = read_all(oldpath, NULL, 512 * 1024);
    if (!ob) return 0;
    int on = collect_cheats(ob, 0, (long)strlen(ob), 'V', oc, MAX_CHEATS);
    int kept = 0;
    for (int i = 0; i < on; i++) {
        if (ob[oc[i].off] != '1') continue;
        for (int j = 0; j < nn; j++)
            if (!strcmp(oc[i].name, nc[j].name) && mem[nc[j].off] == '0') { mem[nc[j].off] = '1'; kept++; break; }
    }
    free(ob);
    return kept;
}

/* Download db/<id>.psv. 1 = saved, 0 = no cheats for this game, <0 error. */
static int vita_fetch_one(const char *id, const char *title, const char *line) {
    char url[128], path[96];
    snprintf(url, sizeof(url), URL_VC_PSV, id);
    snprintf(path, sizeof(path), VC_DB_DIR "/%s.psv", id);
    Dl dl = { .title = title, .line = line };
    int r = fetch(url, 512 * 1024, &dl);
    if (r == -404) return 0;
    if (dl.cancelled) return -2;
    if (r < 0) return r;
    keep_vita_choices(path, dl.mem, dl.len);
    r = safe_write(path, dl.mem, dl.len, 0);
    free(dl.mem);
    return r < 0 ? r : 1;
}

static void vita_download(int all) {
    const char *T = "Cheat Manager > Download Vita Cheats";
    if (!wifi_ready()) { const char *m[] = { "WiFi is not connected." }; message(T, m, 1, COLOR_RED); return; }
    sceIoMkdir(VC_DIR, 0777);
    sceIoMkdir(VC_DB_DIR, 0777);

    /* the list of game IDs to fetch */
    static char ids[MAX_VGAMES][10];
    int n = 0;
    if (all) {
        Dl dl = { .title = T, .line = "Getting the list of games..." };
        busy(T, dl.line, NULL);
        int r = fetch(URL_VC_LIST, 1024 * 1024, &dl);
        if (r < 0) {
            char e[64]; snprintf(e, sizeof(e), "Could not get the list (0x%08X).", (unsigned)r);
            const char *m[] = { e, https_detail() };
            message(T, m, 2, COLOR_RED); return;
        }
        /* "name": "PCSE00120.psv" */
        for (char *p = dl.mem; (p = strstr(p, "\"name\"")) && n < MAX_VGAMES; p += 6) {
            char *q = strchr(p + 6, '"');
            if (!q) break;
            char nm[32] = {0};
            int k = 0;
            for (q++; *q && *q != '"' && k < 31; q++) nm[k++] = *q;
            if (k == 13 && !strcmp(nm + 9, ".psv")) { nm[9] = '\0'; if (is_vita_id(nm)) snprintf(ids[n++], 10, "%s", nm); }
        }
        free(dl.mem);
    } else {
        SceUID d = sceIoDopen("ux0:app");
        if (d >= 0) {
            SceIoDirent e;
            while (sceIoDread(d, &e) > 0 && n < MAX_VGAMES)
                if (vita_is_game(e.d_name))
                    snprintf(ids[n++], 10, "%s", e.d_name);
            sceIoDclose(d);
        }
    }
    if (n == 0) {
        const char *m[] = { all ? "The list of games was empty." : "No Vita games found in ux0:app." };
        message(T, m, 1, COLOR_YELLOW); return;
    }

    int saved = 0, none = 0, failed = 0, cancelled = 0;
    int last_err = 0;
    for (int i = 0; i < n; i++) {
        char nm[NAME_LEN], line[96];
        if (vita_installed_name(ids[i], nm, sizeof(nm)) < 0) snprintf(nm, sizeof(nm), "%s", ids[i]);
        snprintf(line, sizeof(line), "%d of %d: %.40s", i + 1, n, nm);
        busy(T, line, "[O] Cancel");
        SceCtrlData c; sceCtrlPeekBufferPositive(0, &c, 1);
        if (c.buttons & SCE_CTRL_CIRCLE) { cancelled = 1; break; }
        int r = vita_fetch_one(ids[i], T, line);
        if (r == 1) saved++;
        else if (r == 0) none++;
        else if (r == -2) { cancelled = 1; break; }
        else { failed++; last_err = r; }
    }
    char a[64], b[64], c2[64], d[80];
    snprintf(a, sizeof(a), "%s%d game%s updated.", cancelled ? "Stopped. " : "", saved, saved == 1 ? "" : "s");
    snprintf(b, sizeof(b), "%d game%s no cheats in the database.", none, none == 1 ? " has" : "s have");
    snprintf(c2, sizeof(c2), failed ? "%d failed (last error 0x%08X)." : "No errors.", failed, (unsigned)last_err);
    snprintf(d, sizeof(d), "Cheats you had on are still on.");
    const char *m[] = { a, b, c2, d };
    message(T, m, 4, failed ? COLOR_YELLOW : COLOR_GREEN);
}

/* Set of "<game id> + <cheat name>" that are on in a cheat.db buffer */
static uint32_t *cw_on_set(const char *b, long len, int *count) {
    int cap = 4096, n = 0;
    uint32_t *set = malloc(sizeof(uint32_t) * (size_t)cap);
    if (!set) { *count = 0; return NULL; }
    char id[16] = "";
    long i = 0;
    while (i < len) {
        const char *l = b + i;
        const char *nl = memchr(l, '\n', (size_t)(len - i));
        long next = nl ? (long)(nl - b) + 1 : len;
        if (l[0] == '_' && l[1] == 'S') clean_name(id, sizeof(id), skip_sp(l + 2));
        else if (l[0] == '_' && l[1] == 'C' && l[2] >= '1' && l[2] <= '9') {
            char nm[NAME_LEN]; clean_name(nm, sizeof(nm), skip_sp(l + 3));
            if (n == cap) {
                uint32_t *ns = realloc(set, sizeof(uint32_t) * (size_t)(cap *= 2));
                if (!ns) break;
                set = ns;
            }
            set[n++] = fnv(id, nm);
        }
        i = next;
    }
    qsort(set, (size_t)n, sizeof(uint32_t), cmp_u32);
    *count = n;
    return set;
}

static void psp_download(void) {
    const char *T = "Cheat Manager > Download PSP Cheats";
    if (!wifi_ready()) { const char *m[] = { "WiFi is not connected." }; message(T, m, 1, COLOR_RED); return; }
    Dl dl = { .title = T, .line = "Downloading cheat.db (CWCheat-Database-Plus)" };
    busy(T, dl.line, NULL);
    int r = fetch(URL_CW_DB, 32 * 1024 * 1024, &dl);
    if (r < 0 || dl.len < 1024 || !strstr(dl.mem, "_S ")) {
        char e[64];
        if (dl.cancelled) snprintf(e, sizeof(e), "Download cancelled. Nothing changed.");
        else snprintf(e, sizeof(e), "Download failed (0x%08X). Nothing changed.", (unsigned)r);
        const char *m[] = { e, r < 0 ? https_detail() : "" };
        if (dl.mem) free(dl.mem);
        message(T, m, 2, COLOR_RED); return;
    }
    busy(T, "Keeping the cheats you turned on...", NULL);
    int kept = 0;
    /* every cheat starts off; only the ones you had on come back on */
    for (char *p = dl.mem; (p = strstr(p, "\n_C")); p += 3)
        if (p[3] >= '1' && p[3] <= '9') p[3] = '0';
    const char *dbpath = psp_db_path();
    int olen = 0;
    char *ob = read_all(dbpath, &olen, 48 * 1024 * 1024);
    if (ob) {
        int sn = 0;
        uint32_t *set = cw_on_set(ob, olen, &sn);
        free(ob);
        if (set && sn > 0) {
            char id[16] = "";
            long i = 0, len = dl.len;
            while (i < len) {
                char *l = dl.mem + i;
                char *nl = memchr(l, '\n', (size_t)(len - i));
                long next = nl ? (long)(nl - dl.mem) + 1 : len;
                if (l[0] == '_' && l[1] == 'S') clean_name(id, sizeof(id), skip_sp(l + 2));
                else if (l[0] == '_' && l[1] == 'C' && l[2] >= '0' && l[2] <= '9') {
                    l[2] = '0';                      /* everything starts off */
                    char nm[NAME_LEN]; clean_name(nm, sizeof(nm), skip_sp(l + 3));
                    uint32_t h = fnv(id, nm);
                    if (bsearch(&h, set, (size_t)sn, sizeof(uint32_t), cmp_u32)) { l[2] = '1'; kept++; }
                }
                i = next;
            }
        }
        free(set);
    }
    busy(T, "Saving cheat.db...", NULL);
    sceIoMkdir("ux0:pspemu", 0777);
    sceIoMkdir("ux0:pspemu/seplugins", 0777);
    sceIoMkdir(strcmp(dbpath, TP_DB) ? CW_DIR : TP_DIR, 0777);
    r = safe_write(dbpath, dl.mem, dl.len, 1);
    int games = 0;
    for (char *p = dl.mem; (p = strstr(p, "\n_S ")); p += 4) games++;
    free(dl.mem);
    char a[64], b[64];
    if (r == 0) {
        snprintf(a, sizeof(a), "cheat.db updated: %d games.", games);
        snprintf(b, sizeof(b), "%d cheat%s you had on %s still on.", kept, kept == 1 ? "" : "s", kept == 1 ? "is" : "are");
        const char *m[] = { a, b, "The old file is kept as cheat.db.bak." };
        message(T, m, 3, COLOR_GREEN);
    } else {
        snprintf(a, sizeof(a), "Could not save cheat.db (0x%08X).", (unsigned)r);
        const char *m[] = { a, "Your old cheat.db was not changed." };
        message(T, m, 2, COLOR_RED);
    }
}

static void download_screen(void) {
    static const char *const L[] = {
        "Vita: cheats for my installed games",
        "Vita: every game in the database (slow)",
        "PSP: cheat database (cheat.db, ~9 MB)",
    };
    static const char *const D[] = {
        "One file per game you have in ux0:app.",
        "About 680 games, one download each. O stops.",
        "For TempAR and CWCheat. Thousands of PSP games.",
    };
    SceCtrlData old, now;
    int sel = 0;
    drain(&old);
    while (1) {
        display_start(); display_clear(COLOR_BG);
        title_bar("Cheat Manager > Download / Update");
        draw_text(MENU_X, TITLE_H + 8, COLOR_DIM, "Latest cheats from GitHub. Needs WiFi.");
        draw_text(MENU_X, TITLE_H + 8 + LINE_H, COLOR_DIM, "Cheats you turned on stay on after an update.");
        for (int i = 0; i < 3; i++) {
            int y = TITLE_H + 8 + LINE_H * 3 + i * (LINE_H * 2 + 8);
            if (i == sel) {
                display_rect(0, y - 1, SCREEN_W - 8, LINE_H * 2 + 2, COLOR_SEL_BG);
                display_text_transp(MENU_X, y, COLOR_SELECTED, L[i]);
                display_text_transp(MENU_X, y + LINE_H, COLOR_SELECTED, D[i]);
            } else {
                draw_text(MENU_X, y, COLOR_TEXT, L[i]);
                draw_text(MENU_X, y + LINE_H, COLOR_DIM, D[i]);
            }
        }
        int y = TITLE_H + 8 + LINE_H * 3 + 3 * (LINE_H * 2 + 8) + 8;
        draw_text(MENU_X, y, COLOR_DIM, "Sources: github.com/r0ah/vitacheat");
        draw_text(MENU_X, y + LINE_H, COLOR_DIM, "         github.com/Saramagrean/CWCheat-Database-Plus-");
        footer("[X] Download   [O] Back");
        display_end();
        sceCtrlPeekBufferPositive(0, &now, 1);
        move_sel(&now, &old, &sel, 3);
        if (pressed(&now, &old, SCE_CTRL_CIRCLE)) break;
        if (pressed(&now, &old, SCE_CTRL_CROSS)) {
            if (sel == 0) vita_download(0);
            else if (sel == 1) vita_download(1);
            else psp_download();
            drain(&old);
        }
        old = now;
    }
    drain(&old);
}

/* ════════════════════════════════════════════════════════════════════════
 * Vita games
 * ════════════════════════════════════════════════════════════════════════ */

typedef struct {
    char id[10];
    char name[NAME_LEN];
    short on, total;          /* total -1 = installed, no cheat file yet */
    char installed;
    char region;              /* index into REGION[] */
} VGame;

/* Region of a Vita release, from its game ID. The "# Region:" lines in the
 * cheat files are written by hand and often wrong; the ID is not.
 *   PCSA / PCSE  North America     PCSB / PCSF  Europe / PAL
 *   PCSG / PCSC  Japan             PCSH / PCSD  Asia (HK, TW, KR, CN) */
static const char *const REGION[5] = { "US", "EU", "JP", "Asia", "?" };
static int region_of(const char *id) {
    switch (id[3]) {
        case 'A': case 'E': return 0;
        case 'B': case 'F': return 1;
        case 'G': case 'C': return 2;
        case 'H': case 'D': return 3;
    }
    return 4;
}

static VGame *g_vg;
static int    g_vg_n;

/* Yours first, then by region (US, EU, JP, Asia), then by name. */
static int vg_cmp(const void *a, const void *b) {
    const VGame *x = a, *y = b;
    if (x->installed != y->installed) return y->installed - x->installed;
    if (x->region != y->region) return x->region - y->region;
    int c = strcasecmp(x->name, y->name);
    return c ? c : strcmp(x->id, y->id);
}

static VGame *vg_find(const char *id) {
    for (int i = 0; i < g_vg_n; i++) if (!strcmp(g_vg[i].id, id)) return &g_vg[i];
    return NULL;
}

/* Name from the .psv header: "# Title: X", "Title: X" or "# PCSE00120 X" */
static void psv_title(const char *b, const char *id, char *out, int osz) {
    out[0] = '\0';
    for (const char *p = b; *p && p - b < 4096; ) {
        const char *s = skip_sp(p);
        if (*s == '#') s = skip_sp(s + 1);
        if (!strncasecmp(s, "Title:", 6)) { clean_name(out, osz, skip_sp(s + 6)); if (out[0]) return; }
        const char *nl = strchr(p, '\n');
        if (!nl) break;
        p = nl + 1;
    }
    for (const char *p = b; *p && p - b < 4096; ) {      /* "# PCSE00120 Name" */
        const char *s = skip_sp(p);
        if (*s == '#') {
            s = skip_sp(s + 1);
            if (!strncmp(s, id, 9)) { clean_name(out, osz, skip_sp(s + 9)); if (out[0]) return; }
        }
        const char *nl = strchr(p, '\n');
        if (!nl) break;
        p = nl + 1;
    }
}

static void vita_load_list(void) {
    if (!g_vg) g_vg = malloc(sizeof(VGame) * MAX_VGAMES);
    g_vg_n = 0;
    if (!g_vg) return;
    /* cheat files */
    SceUID d = sceIoDopen(VC_DB_DIR);
    if (d >= 0) {
        SceIoDirent e;
        while (sceIoDread(d, &e) > 0 && g_vg_n < MAX_VGAMES) {
            int nl = strlen(e.d_name);
            if (nl != 13 || strcasecmp(e.d_name + 9, ".psv") != 0) continue;
            char id[10]; snprintf(id, sizeof(id), "%.9s", e.d_name);
            if (!is_vita_id(id)) continue;
            VGame *g = &g_vg[g_vg_n];
            memset(g, 0, sizeof(*g));
            snprintf(g->id, sizeof(g->id), "%s", id);
            char p[96]; snprintf(p, sizeof(p), VC_DB_DIR "/%s", e.d_name);
            char *b = read_all(p, NULL, 512 * 1024);
            if (!b) continue;
            static Cheat tmp[MAX_CHEATS];
            int n = collect_cheats(b, 0, (long)strlen(b), 'V', tmp, MAX_CHEATS);
            g->total = (short)n;
            for (int i = 0; i < n; i++) if (b[tmp[i].off] == '1') g->on++;
            psv_title(b, id, g->name, sizeof(g->name));
            free(b);
            g_vg_n++;
        }
        sceIoDclose(d);
    }
    /* installed games: real names, and games with no cheat file yet */
    d = sceIoDopen("ux0:app");
    if (d >= 0) {
        SceIoDirent e;
        while (sceIoDread(d, &e) > 0) {
            if (!vita_is_game(e.d_name)) continue;
            char nm[NAME_LEN];
            int have_name = vita_installed_name(e.d_name, nm, sizeof(nm)) == 0;
            VGame *g = vg_find(e.d_name);
            if (!g) {
                if (g_vg_n >= MAX_VGAMES) continue;
                g = &g_vg[g_vg_n++];
                memset(g, 0, sizeof(*g));
                snprintf(g->id, sizeof(g->id), "%s", e.d_name);
                g->total = -1;
            }
            g->installed = 1;
            if (have_name) snprintf(g->name, sizeof(g->name), "%s", nm);
        }
        sceIoDclose(d);
    }
    for (int i = 0; i < g_vg_n; i++) {
        if (!g_vg[i].name[0]) snprintf(g_vg[i].name, sizeof(g_vg[i].name), "%s", g_vg[i].id);
        g_vg[i].region = (char)region_of(g_vg[i].id);
    }
    qsort(g_vg, (size_t)g_vg_n, sizeof(VGame), vg_cmp);
}

static void vita_game(VGame *g) {
    char path[96], title[80];
    snprintf(path, sizeof(path), VC_DB_DIR "/%s.psv", g->id);
    snprintf(title, sizeof(title), "Vita > [%s] %s", REGION[(int)g->region], g->name);
    if (g->total < 0) {                       /* installed, no cheat file */
        const char *q[] = { "There is no cheat file for this game yet.",
                            "Download it now from the VitaCheat database?" };
        if (!ask_yes_no(title, q, 2)) return;
        if (!wifi_ready()) { const char *m[] = { "WiFi is not connected." }; message(title, m, 1, COLOR_RED); return; }
        sceIoMkdir(VC_DIR, 0777);
        sceIoMkdir(VC_DB_DIR, 0777);
        int r = vita_fetch_one(g->id, title, "Downloading...");
        if (r == 0) { const char *m[] = { "The database has no cheats for this game.", g->id }; message(title, m, 2, COLOR_YELLOW); return; }
        if (r < 0)  { char e[64]; snprintf(e, sizeof(e), "Download failed (0x%08X).", (unsigned)r);
                      const char *m[] = { e, https_detail() }; message(title, m, 2, COLOR_RED); return; }
    }
    int len = 0;
    char *b = read_all(path, &len, 512 * 1024);
    if (!b) { const char *m[] = { "Could not read the cheat file:", path }; message(title, m, 2, COLOR_RED); return; }
    static Cheat ch[MAX_CHEATS];
    int n = collect_cheats(b, 0, len, 'V', ch, MAX_CHEATS);
    /* game type matters: NoNpDrm / Vitamin / MaiDump cheats differ */
    char info[48] = "", type[24] = "", ver[12] = "";
    for (const char *p = b; *p && p - b < 4096; ) {
        const char *s = skip_sp(p);
        if (*s == '#') s = skip_sp(s + 1);
        if (!strncasecmp(s, "Type:", 5))    clean_name(type, sizeof(type), skip_sp(s + 5));
        if (!strncasecmp(s, "Version:", 8)) clean_name(ver, sizeof(ver), skip_sp(s + 8));
        const char *nl = strchr(p, '\n');
        if (!nl) break;
        p = nl + 1;
    }
    if (type[0] || ver[0]) snprintf(info, sizeof(info), "%s%s%s", type, type[0] && ver[0] ? " v" : "", ver);

    /* Does this cheat file fit YOUR copy? VitaCheat codes are written for one
     * game version and one kind of copy (NoNpDrm / retail, or a decrypted
     * Vitamin / MaiDump dump). The wrong one usually does nothing. */
    char howto[96] = "In game: L + Right opens VitaCheat.";
    int kind = vita_copy_kind(g->id);
    if (kind) {
        char myver[16];
        vita_installed_version(g->id, myver, sizeof(myver));
        int want = 0;                                   /* 1 NoNpDrm/retail, 2 dump */
        if (ci_has(type, "nonpdrm") || ci_has(type, "retail")) want = 1;
        else if (ci_has(type, "vitamin") || ci_has(type, "mai")) want = 2;
        int bad_type = want && want != kind;
        int bad_ver  = ver[0] && myver[0] && strtod(ver, NULL) != strtod(myver, NULL);
        if (bad_type || bad_ver) {
            char l1[80], l2[80];
            snprintf(l1, sizeof(l1), "These cheats are for:  %s v%s", type[0] ? type : "?", ver[0] ? ver : "?");
            snprintf(l2, sizeof(l2), "Your copy looks like:  %s v%s",
                     kind == 1 ? "NoNpDrm / retail" : "Vitamin / MaiDump", myver[0] ? myver : "?");
            const char *m[] = {
                "This cheat file may NOT work with your copy.",
                l1, l2, "",
                bad_type ? "Codes for a different kind of copy use other"
                         : "Codes for another game version use other",
                "memory addresses: they usually do nothing.",
                bad_ver ? "Update or downgrade the game to match, or" : "",
                bad_ver ? "look for a cheat file for your version." : "",
            };
            message(title, m, 8, COLOR_YELLOW);
            snprintf(howto, sizeof(howto), "May not work: made for %.20s v%.8s", type[0] ? type : "?", ver);
        }
    }
    int on = cheat_list_screen(title, path, b, ch, n, info, howto);
    g->on = (short)on; g->total = (short)n;
    free(b);
}

static void vita_games_screen(void) {
    busy("Cheat Manager > Vita Games", "Reading your games and cheat files...", NULL);
    vita_load_list();
    SceCtrlData old, now;
    int sel = 0, top = 0;
    const int list_y = TITLE_H + 8 + LINE_H;
    const int vis = (FOOTER_Y - 4 - list_y) / ROW_H;
    drain(&old);
    while (1) {
        display_start(); display_clear(COLOR_BG);
        title_bar("Cheat Manager > Vita Games (VitaCheat)");
        if (g_vg_n == 0) {
            draw_text(MENU_X, TITLE_H + 12, COLOR_YELLOW, "No games and no cheat files found.");
            draw_text(MENU_X, TITLE_H + 12 + LINE_H, COLOR_DIM, "Use Download / Update Cheats first.");
        } else {
            int inst = 0;
            for (int i = 0; i < g_vg_n; i++) inst += g_vg[i].installed;
            char t[80];
            const VGame *cg = &g_vg[sel];
            snprintf(t, sizeof(t), "%s %s   %d/%d   (%d of yours first)",
                     cg->installed ? "Your games:" : "Region:", REGION[(int)cg->region],
                     sel + 1, g_vg_n, inst);
            draw_text(MENU_X, TITLE_H + 8, COLOR_DIM, t);
            follow(sel, &top, vis, g_vg_n);
            for (int i = top; i < g_vg_n && i < top + vis; i++) {
                VGame *g = &g_vg[i];
                char row[96], tag[16];
                char nm[NAME_LEN + 8];
                snprintf(nm, sizeof(nm), "%-4s %s", REGION[(int)g->region], g->name);
                name_id(row, sizeof(row), nm, g->id);
                if (g->total < 0)  snprintf(tag, sizeof(tag), "get");
                else if (g->on)    snprintf(tag, sizeof(tag), "%d on", g->on);
                else               snprintf(tag, sizeof(tag), "%d", g->total);
                draw_row(list_y + (i - top) * ROW_H, i == sel, row,
                         g->installed ? COLOR_GREEN : COLOR_TEXT, tag,
                         g->on ? COLOR_GREEN : COLOR_DIM);
            }
        }
        footer("[X] Open [L/R] Region [Tri] Off: not yours [O]");
        display_end();
        sceCtrlPeekBufferPositive(0, &now, 1);
        move_sel(&now, &old, &sel, g_vg_n);
        if (pressed(&now, &old, SCE_CTRL_CIRCLE)) break;
        if (pressed(&now, &old, SCE_CTRL_CROSS) && g_vg_n > 0) { vita_game(&g_vg[sel]); drain(&old); }
        /* L / R: previous / next group (your games, then each region) */
        if (g_vg_n > 0 && pressed(&now, &old, SCE_CTRL_RTRIGGER)) {
            int i = sel, gi = g_vg[i].installed, rg = g_vg[i].region;
            while (i < g_vg_n && g_vg[i].installed == gi && g_vg[i].region == rg) i++;
            sel = (i < g_vg_n) ? i : 0;
        }
        if (g_vg_n > 0 && pressed(&now, &old, SCE_CTRL_LTRIGGER)) {
            int i = sel, gi = g_vg[i].installed, rg = g_vg[i].region;
            while (i > 0 && g_vg[i - 1].installed == gi && g_vg[i - 1].region == rg) i--;
            if (i == 0) i = g_vg_n;
            i--;
            gi = g_vg[i].installed; rg = g_vg[i].region;
            while (i > 0 && g_vg[i - 1].installed == gi && g_vg[i - 1].region == rg) i--;
            sel = i;
        }
        if (pressed(&now, &old, SCE_CTRL_TRIANGLE)) {      /* off for games you don't have */
            int changed = 0;
            for (int i = 0; i < g_vg_n; i++) {
                VGame *g = &g_vg[i];
                if (g->installed || g->on <= 0) continue;
                char p[96]; snprintf(p, sizeof(p), VC_DB_DIR "/%s.psv", g->id);
                int len = 0;
                char *b = read_all(p, &len, 512 * 1024);
                if (!b) continue;
                static Cheat ch[MAX_CHEATS];
                int n = collect_cheats(b, 0, len, 'V', ch, MAX_CHEATS);
                for (int k = 0; k < n; k++)
                    if (b[ch[k].off] == '1' && write_byte_at(p, ch[k].off, '0') == 0) changed++;
                free(b);
                g->on = 0;
            }
            char t[64]; snprintf(t, sizeof(t), "%d cheat%s turned off.", changed, changed == 1 ? "" : "s");
            const char *m[] = { t, "(Only games that are not installed.)" };
            message("Cheat Manager > Vita Games", m, 2, COLOR_GREEN);
            drain(&old);
        }
        old = now;
    }
    drain(&old);
}

/* ════════════════════════════════════════════════════════════════════════
 * PSP games (cheat.db)
 * ════════════════════════════════════════════════════════════════════════ */

typedef struct {
    long off, end;            /* this game's part of cheat.db */
    char id[12];
    char name[NAME_LEN];
    short on, total;
    char owned;
} PGame;

static PGame *g_pg;
static int    g_pg_n;
static char  *g_cwbuf;
static const char *g_psp_db = CW_DB;     /* the cheat.db that g_cwbuf came from */
static int    g_cwlen;

static int pg_cmp(const void *a, const void *b) {
    const PGame *x = a, *y = b;
    if (x->owned != y->owned) return y->owned - x->owned;
    int c = strcasecmp(x->name, y->name);
    return c ? c : strcmp(x->id, y->id);
}

static int psp_load(void) {
    free(g_cwbuf); g_cwbuf = NULL; g_pg_n = 0;
    g_psp_db = psp_db_path();
    g_cwbuf = read_all(g_psp_db, &g_cwlen, 48 * 1024 * 1024);
    if (!g_cwbuf) return -1;
    if (!g_pg) g_pg = malloc(sizeof(PGame) * MAX_PGAMES);
    if (!g_pg) return -2;
    psp_scan_owned();
    PGame *cur = NULL;
    long i = 0;
    while (i < g_cwlen) {
        const char *l = g_cwbuf + i;
        const char *nl = memchr(l, '\n', (size_t)(g_cwlen - i));
        long next = nl ? (long)(nl - g_cwbuf) + 1 : g_cwlen;
        if (l[0] == '_' && l[1] == 'S' && (l[2] == ' ' || l[2] == '\t')) {
            if (cur) cur->end = i;
            if (g_pg_n >= MAX_PGAMES) { cur = NULL; break; }
            cur = &g_pg[g_pg_n++];
            memset(cur, 0, sizeof(*cur));
            cur->off = i;
            clean_name(cur->id, sizeof(cur->id), skip_sp(l + 2));
            cur->owned = (char)psp_is_owned(cur->id);
        } else if (cur && l[0] == '_' && l[1] == 'G' && !cur->name[0]) {
            clean_name(cur->name, sizeof(cur->name), skip_sp(l + 2));
        } else if (cur && l[0] == '_' && l[1] == 'C' && l[2] >= '0' && l[2] <= '9') {
            cur->total++;
            if (l[2] != '0') cur->on++;
        }
        i = next;
    }
    if (cur) cur->end = g_cwlen;
    for (int k = 0; k < g_pg_n; k++)
        if (!g_pg[k].name[0]) snprintf(g_pg[k].name, sizeof(g_pg[k].name), "%s", g_pg[k].id);

    /* TempAR: games with a list saved from TempAR's own menu
     * (cheats/<ID>.db) use that list, so count from it. */
    if (!strcmp(g_psp_db, TP_DB)) {
        SceUID d = sceIoDopen(TP_DIR "/cheats");
        if (d >= 0) {
            SceIoDirent e;
            while (sceIoDread(d, &e) > 0) {
                int nl = (int)strlen(e.d_name);
                if (nl < 4 || strcasecmp(e.d_name + nl - 3, ".db") != 0) continue;
                char id[16];
                snprintf(id, sizeof(id), "%.*s", nl - 3 > 15 ? 15 : nl - 3, e.d_name);
                for (int k = 0; k < g_pg_n; k++) {
                    if (strcasecmp(g_pg[k].id, id) != 0) continue;
                    char gp[128];
                    snprintf(gp, sizeof(gp), TP_GAME_DB, g_pg[k].id);
                    int len = 0;
                    char *b = read_all(gp, &len, 4 * 1024 * 1024);
                    if (b) {
                        static Cheat tmp[MAX_CHEATS];
                        int n = collect_cheats(b, 0, len, 'C', tmp, MAX_CHEATS);
                        g_pg[k].total = (short)n;
                        g_pg[k].on = 0;
                        for (int j = 0; j < n; j++) if (b[tmp[j].off] != '0') g_pg[k].on++;
                        free(b);
                    }
                    break;
                }
            }
            sceIoDclose(d);
        }
    }
    qsort(g_pg, (size_t)g_pg_n, sizeof(PGame), pg_cmp);
    return 0;
}

static int  is_gta_stories(const char *id);
static void gta_screen(void);

/* GTA LCS / VCS: say why TempAR / CWCheat won't show before the list.
 * 0 back, 1 open the GTA page, 2 show the cheats anyway. */
static int gta_notice(const PGame *g) {
    static const char *const L[] = {
        "TempAR's and CWCheat's menus do not show in GTA",
        "Liberty City Stories / Vice City Stories: the game",
        "freezes until you press PS, and nothing appears.",
        "",
        "Use CheatDevice Remastered instead. It is made for",
        "these two games (menu: L + Up). Get it, and camera",
        "and HD plugins, on the GTA LCS / VCS page.",
        "",
        "Cheats you turn on here may still run at game start,",
        "but you can't switch them in the game.",
    };
    SceCtrlData old, now;
    char t[80];
    snprintf(t, sizeof(t), "PSP > %s", g->name);
    drain(&old);
    while (1) {
        display_start(); display_clear(COLOR_BG);
        title_bar(t);
        for (int i = 0; i < 10; i++)
            draw_text(MENU_X, TITLE_H + 12 + i * LINE_H, i < 3 ? COLOR_YELLOW : COLOR_TEXT, L[i]);
        footer("[X] GTA LCS / VCS page  [Sq] Show cheats  [O] Back");
        display_end();
        sceCtrlPeekBufferPositive(0, &now, 1);
        if (pressed(&now, &old, SCE_CTRL_CROSS))  { drain(&old); return 1; }
        if (pressed(&now, &old, SCE_CTRL_SQUARE)) { drain(&old); return 2; }
        if (pressed(&now, &old, SCE_CTRL_CIRCLE)) { drain(&old); return 0; }
        old = now;
    }
}

static void psp_game(PGame *g) {
    static Cheat ch[MAX_CHEATS];
    if (is_gta_stories(g->id)) {
        int a = gta_notice(g);
        if (a == 1) { gta_screen(); return; }
        if (a == 0) return;
    }
    char title[80];
    snprintf(title, sizeof(title), "PSP > %s", g->name);
    int tempar = !strcmp(g_psp_db, TP_DB);
    const char *howto = tempar ? "In game: press L + R + SELECT to open TempAR."
                               : "In game: hold SELECT (3 s) to open CWCheat.";

    /* TempAR saves changes made in its own menu to cheats/<ID>.db, and that
     * file wins over cheat.db: edit it instead when it is there. */
    if (tempar) {
        char gp[128];
        snprintf(gp, sizeof(gp), TP_GAME_DB, g->id);
        int len = 0;
        char *b = file_exists(gp) ? read_all(gp, &len, 4 * 1024 * 1024) : NULL;
        if (b) {
            int n = collect_cheats(b, 0, len, 'C', ch, MAX_CHEATS);
            char info[48];
            snprintf(info, sizeof(info), "%s (TempAR's saved list)", g->id);
            int on = cheat_list_screen(title, gp, b, ch, n, info, howto);
            g->on = (short)on;
            free(b);
            return;
        }
    }
    int n = collect_cheats(g_cwbuf, g->off, g->end, 'C', ch, MAX_CHEATS);
    int on = cheat_list_screen(title, g_psp_db, g_cwbuf, ch, n, g->id, howto);
    g->on = (short)on;
}

static char first_letter(const PGame *g) {
    char c = g->name[0];
    if (c >= 'a' && c <= 'z') c -= 32;
    return (c >= 'A' && c <= 'Z') ? c : '#';
}

static void psp_games_screen(void) {
    busy("Cheat Manager > PSP Games", "Reading cheat.db (a few seconds)...", NULL);
    int r = psp_load();
    if (r < 0) {
        const char *m[] = { "No cheat.db found at:", psp_db_path(), "",
                            "Use Download / Update Cheats to get it.",
                            "(Pick TempAR in Plugin Setup first.)" };
        message("Cheat Manager > PSP Games", m, 5, COLOR_YELLOW);
        return;
    }
    SceCtrlData old, now;
    int sel = 0, top = 0;
    const int list_y = TITLE_H + 8 + LINE_H;
    const int vis = (FOOTER_Y - 4 - list_y) / ROW_H;
    drain(&old);
    while (1) {
        display_start(); display_clear(COLOR_BG);
        title_bar(!strcmp(g_psp_db, TP_DB) ? "Cheat Manager > PSP Games (TempAR)" : "Cheat Manager > PSP Games (CWCheat)");
        int owned = 0;
        for (int i = 0; i < g_pg_n; i++) owned += g_pg[i].owned;
        char t[96];
        snprintf(t, sizeof(t), "%d games. %d of yours first (green).  %d/%d",
                 g_pg_n, owned, g_pg_n ? sel + 1 : 0, g_pg_n);
        draw_text(MENU_X, TITLE_H + 8, COLOR_DIM, t);
        follow(sel, &top, vis, g_pg_n);
        for (int i = top; i < g_pg_n && i < top + vis; i++) {
            PGame *g = &g_pg[i];
            char row[96], tag[16];
            name_id(row, sizeof(row), g->name, g->id);
            if (g->on) snprintf(tag, sizeof(tag), "%d on", g->on);
            else if (is_gta_stories(g->id)) snprintf(tag, sizeof(tag), "use CDR");
            else       snprintf(tag, sizeof(tag), "%d", g->total);
            draw_row(list_y + (i - top) * ROW_H, i == sel, row,
                     g->owned ? COLOR_GREEN : COLOR_TEXT, tag, g->on ? COLOR_GREEN : COLOR_DIM);
        }
        footer("[X] Open  [L/R] Letter  [O] Back");
        display_end();
        sceCtrlPeekBufferPositive(0, &now, 1);
        move_sel(&now, &old, &sel, g_pg_n);
        /* L / R: jump to the previous / next first letter (your games are
         * one group at the top) */
        if (g_pg_n > 0 && pressed(&now, &old, SCE_CTRL_RTRIGGER)) {
            int i = sel;
            char c = first_letter(&g_pg[i]); int ow = g_pg[i].owned;
            while (i < g_pg_n && first_letter(&g_pg[i]) == c && g_pg[i].owned == ow) i++;
            sel = (i < g_pg_n) ? i : 0;
        }
        if (g_pg_n > 0 && pressed(&now, &old, SCE_CTRL_LTRIGGER)) {
            int i = sel;
            char c = first_letter(&g_pg[i]); int ow = g_pg[i].owned;
            while (i > 0 && first_letter(&g_pg[i - 1]) == c && g_pg[i - 1].owned == ow) i--;
            if (i == 0) i = g_pg_n;                 /* wrap to the last group */
            i--;
            c = first_letter(&g_pg[i]); ow = g_pg[i].owned;
            while (i > 0 && first_letter(&g_pg[i - 1]) == c && g_pg[i - 1].owned == ow) i--;
            sel = i;
        }
        if (pressed(&now, &old, SCE_CTRL_CIRCLE)) break;
        if (pressed(&now, &old, SCE_CTRL_CROSS) && g_pg_n > 0) { psp_game(&g_pg[sel]); drain(&old); }
        old = now;
    }
    drain(&old);
    free(g_cwbuf); g_cwbuf = NULL;            /* 9 MB: give it back */
}

/* ════════════════════════════════════════════════════════════════════════
 * GTA Liberty City Stories / Vice City Stories plugins (Adrenaline)
 *
 * TempAR's and CWCheat's menus do not show in these two games (the games
 * draw in a way those menus can't draw over), so they get their own page:
 * four plugins downloaded from their authors' GitHub releases, each
 * explained before anything is installed.
 * ════════════════════════════════════════════════════════════════════════ */

#define SEP             "ux0:pspemu/seplugins/"
#define CDR_DIR         "ux0:pspemu/PSP/PLUGINS/cheatdevice_remastered"
#define CDR_PRX         SEP "cheatdevice_remastered.prx"
#define RC_PRX          SEP "gta_remastered.prx"
#define NR_PRX          SEP "gta_native.prx"
#define CPL_PRX         SEP "camera_patch_lite.prx"
#define CPL_INI         SEP "camera_patch_lite.ini"

#define URL_CDR_REL     "https://api.github.com/repos/Freakler/CheatDeviceRemastered/releases/latest"
#define URL_CDR_US      "https://api.github.com/repos/Freakler/CheatDeviceRemastered-UserScripts/zipball"
#define URL_RC_REL      "https://api.github.com/repos/TheOfficialFloW/RemasteredControls/releases/tags/GTARemastered"
#define URL_NR_PRX      "https://github.com/TheOfficialFloW/GTANativeRes/releases/download/v0.3/gta_native.prx"
#define URL_CPL_REL     "https://api.github.com/repos/Freakler/psp-camera_patch_lite/releases/latest"

/* Files from releases that never change (a tag), checked byte for byte */
#define RC_V2_SHA   "21f022c8c6a9ac2169d6481b7285455c3618c918486d53dc31d68cf3def32e96"
#define RC_V1_SHA   "c521e6ba21167246375fd472522c5e1f631cd683ab4ee6cefdf1fa8939f5b02a"
#define NR_SHA      "7ca32be4a1344176c01f2ef403d0a7489e2ad6d6819f640645a2d4c7fbc138c1"

enum { GTA_CDR = 0, GTA_RC, GTA_NR, GTA_CPL, GTA_N };

typedef struct {
    const char *name, *what;        /* list row, second line */
    const char *prx, *needle, *line;/* file, game.txt match, game.txt path */
    const char *const *info;
    int ninfo;
} GtaPlug;

static const char *const CDR_INFO[] = {
    "Cheat menu made just for GTA Liberty City Stories and",
    "Vice City Stories (by Freakler): money, health, weapons,",
    "cars, weather, teleport, editors and UserScripts.",
    "All versions of the games except the Japanese ones.",
    "In game: press L + Up to open and close it.",
    "",
    "Installs PSP/PLUGINS/cheatdevice_remastered/ and",
    "seplugins/cheatdevice_remastered.prx (+ game.txt).",
    "Recommended by its author (set these in Adrenaline):",
    "- Recovery > Advanced > Advanced configuration >",
    "  Force high memory layout ON (OFF with Native Res).",
    "- VSH menu (SELECT in the PSP menu): 333 MHz in game.",
};
static const char *const RC_INFO[] = {
    "Dual-analog controls for GTA LCS and VCS (by TheFloW):",
    "the right stick moves the camera, like the console",
    "versions. Version 2: R and X are not swapped any more.",
    "",
    "Before you play: in Adrenaline hold the PS button,",
    "open the official settings and remove anything that",
    "is mapped to the right stick, or the two will fight.",
    "",
    "Installs seplugins/gta_remastered.prx, adds it to",
    "game.txt. Other games are not touched by it.",
};
static const char *const NR_INFO[] = {
    "Draws GTA LCS and VCS at the Vita's full 960x544",
    "instead of 480x272, with sharper textures (by TheFloW).",
    "FPS: the game drops to about 20 FPS while it is on.",
    "Turn it off here and it goes back to about 30 FPS.",
    "It also uses 16-bit colour.",
    "Only US copies v3.00: ULUS10041 (LCS), ULUS10160 (VCS).",
    "",
    "Needs Force high memory layout OFF (Adrenaline",
    "Recovery > Advanced > Advanced configuration).",
    "While it is on, OTHER PSP games may not start: turn",
    "it off here before you play something else.",
    "With CheatDevice: CheatDevice is put first in",
    "game.txt, which its author says is needed.",
};
static const char *const CPL_INFO[] = {
    "Right stick camera for about 80 other PSP games (by",
    "Freakler): God of War, Monster Hunter, Metal Gear,",
    "Daxter, Syphon Filter, Ratchet & Clank and more.",
    "It moves the game's own camera buttons to the stick,",
    "so some games feel better than others.",
    "",
    "GTA and a few others are off in it on purpose: use",
    "Remastered Controls for GTA. Unmap the right stick in",
    "the official settings first (hold PS in Adrenaline).",
    "Installs seplugins/camera_patch_lite.prx + .ini, adds",
    "it to game.txt. An .ini you already have is kept.",
};

static const GtaPlug GTA[GTA_N] = {
    { "CheatDevice Remastered", "GTA cheats, editors, UserScripts. In game: L + Up.",
      CDR_PRX, "cheatdevice_remastered.prx", "ms0:/seplugins/cheatdevice_remastered.prx",
      CDR_INFO, (int)(sizeof(CDR_INFO) / sizeof(CDR_INFO[0])) },
    { "Remastered Controls (GTA)", "Right stick moves the camera in LCS and VCS.",
      RC_PRX, "gta_remastered.prx", "ms0:/seplugins/gta_remastered.prx",
      RC_INFO, (int)(sizeof(RC_INFO) / sizeof(RC_INFO[0])) },
    { "Native Resolution (GTA)", "960x544, but about 20 FPS (30 when off). US only.",
      NR_PRX, "gta_native.prx", "ms0:/seplugins/gta_native.prx",
      NR_INFO, (int)(sizeof(NR_INFO) / sizeof(NR_INFO[0])) },
    { "Camera Patch Lite (other games)", "Right stick camera for ~80 other PSP games.",
      CPL_PRX, "camera_patch_lite.prx", "ms0:/seplugins/camera_patch_lite.prx",
      CPL_INFO, (int)(sizeof(CPL_INFO) / sizeof(CPL_INFO[0])) },
};

/* Game IDs of LCS / VCS (cheat.db writes them as ULUS-10041) */
static int is_gta_stories(const char *id) {
    static const char *const IDS[] = {
        "ULUS10041", "ULES00151", "ULES00182", "ULJM05255",   /* LCS */
        "ULUS10160", "ULES00502", "ULES00503", "ULJM05297",   /* VCS */
        "ULUS01826", "ULUS11826", "ULUX80146", "ULET00417",   /* others CDR knows */
    };
    char k[12]; int n = 0;
    for (const char *p = id; *p && n < 11; p++) if (*p != '-') k[n++] = *p;
    k[n] = '\0';
    for (unsigned i = 0; i < sizeof(IDS) / sizeof(IDS[0]); i++)
        if (!strcasecmp(k, IDS[i])) return 1;
    return 0;
}

/* Make every folder of a file path (ux0:a/b/c.txt -> ux0:a, ux0:a/b). */
static void mkdir_parents(const char *path) {
    char d[256];
    snprintf(d, sizeof(d), "%s", path);
    for (char *p = strchr(d, '/'); p; p = strchr(p + 1, '/')) {
        *p = '\0'; sceIoMkdir(d, 0777); *p = '/';
    }
}

/* A PSP plugin is an ELF file (checked before anything is written). */
static int is_prx(const char *b, int len) {
    return len > 512 && len < 4 * 1024 * 1024 &&
           b[0] == 0x7F && b[1] == 'E' && b[2] == 'L' && b[3] == 'F';
}

/* From a GitHub release (API JSON), the download URL of the first asset
 * whose file name ends with `ext` and contains `has` (NULL = any).
 * Returns 1 found, 0 not. */
static int gh_asset(const char *json, const char *ext, const char *has, char *url, int usz) {
    const char *key = "\"browser_download_url\"";
    for (const char *p = strstr(json, key); p; p = strstr(p + 1, key)) {
        const char *q = strchr(p + strlen(key), '"');
        if (!q) break;
        q++;
        const char *e = strchr(q, '"');
        if (!e || e - q >= usz) continue;
        char u[512];
        int n = (int)(e - q);
        if (n >= (int)sizeof(u)) continue;
        memcpy(u, q, (size_t)n); u[n] = '\0';
        const char *base = strrchr(u, '/');
        base = base ? base + 1 : u;
        int bl = (int)strlen(base), el = (int)strlen(ext);
        if (bl < el || strcasecmp(base + bl - el, ext) != 0) continue;
        if (has && !ci_has(base, has)) continue;
        if (strncmp(u, "https://", 8) != 0) continue;
        snprintf(url, (size_t)usz, "%s", u);
        return 1;
    }
    return 0;
}

/* Put `first`'s game.txt line in front of `second`'s, when both are
 * there in the wrong order (CheatDevice must load before gta_native). */
static int gametxt_order(const char *first, const char *second) {
    int len = 0;
    char *b = read_all(CW_GAMETXT, &len, 1024 * 1024);
    if (!b) return 0;
    int fo = 0, so = 0;
    if (find_cfg_line(b, first, &fo) < 0 || find_cfg_line(b, second, &so) < 0 || fo < so) {
        free(b); return 0;
    }
    const char *fe = b + fo;
    while (*fe && *fe != '\n') fe++;
    if (*fe) fe++;                                   /* first's whole line */
    int fl = (int)(fe - (b + fo));
    char *out = malloc((size_t)len + 4);
    if (!out) { free(b); return -12; }
    int n = 0;
    memcpy(out, b, (size_t)so); n = so;              /* up to second's line */
    memcpy(out + n, b + fo, (size_t)fl); n += fl;    /* first's line */
    if (fl > 0 && out[n - 1] != '\n') {              /* it was the last line */
        if (strstr(b, "\r\n")) out[n++] = '\r';
        out[n++] = '\n';
    }
    memcpy(out + n, b + so, (size_t)(fo - so)); n += fo - so;
    int rest = len - (int)(fe - b);
    memcpy(out + n, fe, (size_t)rest); n += rest;
    int r = safe_write(CW_GAMETXT, out, n, 0);
    free(out); free(b);
    return r;
}

static int gta_set(int i, int on) {
    int r = gametxt_set(GTA[i].needle, GTA[i].line, on);
    if (r == 0 && on) r = gametxt_order("cheatdevice_remastered.prx", "gta_native.prx");
    return r;
}

/* Download a GitHub release's JSON and pick one asset from it. */
static int gh_find(const char *api, const char *ext, const char *has, const char *T,
                   char *url, int usz, char *msg, int msz) {
    char *js = NULL; int jl = 0;
    int r = fetch_simple(api, 512 * 1024, T, "Asking GitHub for the latest release", &js, &jl);
    if (r < 0) { snprintf(msg, (size_t)msz, r == -2 ? "Cancelled." : "Could not reach GitHub (0x%08X).", (unsigned)r); return r; }
    int ok = gh_asset(js, ext, has, url, usz);
    free(js);
    if (!ok) { snprintf(msg, (size_t)msz, "The release has no %s file. Nothing changed.", ext); return -2; }
    return 0;
}

/* ── zip unpacking for CheatDevice / UserScripts ────────────────────────── */

typedef struct {
    const char *marker;   /* only names containing this folder, path after it */
    const char *dest;     /* folder to write to */
    int keep;             /* 1: never overwrite files under SCRIPTS/, 2: any file */
    int written, kept, bad;
    int dry;              /* 1 = only check: has the prx, names safe */
    int has_prx;
} Unz;

static int unz_cb(const char *name, const char *data, int len, void *ctx) {
    Unz *u = (Unz *)ctx;
    const char *m = strstr(name, u->marker);
    if (!m) return 0;
    const char *rel = m + strlen(u->marker);
    if (!rel[0]) return 0;
    if (strstr(rel, "..") || rel[0] == '/' || strchr(rel, '\\') || strchr(rel, ':')) { u->bad++; return 0; }
    if (u->dry) {
        if (!strcmp(rel, "cheatdevice_remastered.prx") && is_prx(data, len)) u->has_prx = 1;
        return 0;
    }
    char path[256];
    /* safe_write() adds ".tmp" to names of up to 159 characters */
    if (snprintf(path, sizeof(path), "%s/%s", u->dest, rel) > 150) { u->bad++; return 0; }
    if ((u->keep == 2 || (u->keep == 1 && !strncasecmp(rel, "SCRIPTS/", 8))) && file_exists(path)) {
        u->kept++;                                   /* yours: left alone */
        return 0;
    }
    mkdir_parents(path);
    if (safe_write(path, data, len, 0) < 0) return -30;
    u->written++;
    return 0;
}

static int cdr_install(char *msg, int msz) {
    const char *T = "GTA > Install CheatDevice Remastered";
    char url[512];
    int r = gh_find(URL_CDR_REL, ".zip", NULL, T, url, sizeof(url), msg, msz);
    if (r < 0) return r;
    char *zip = NULL; int zl = 0;
    r = fetch_simple(url, 16 * 1024 * 1024, T, "Downloading CheatDevice Remastered", &zip, &zl);
    if (r < 0) { snprintf(msg, (size_t)msz, r == -2 ? "Cancelled." : "Download failed (0x%08X).", (unsigned)r); return r; }
    Unz u = { .marker = "cheatdevice_remastered/", .dest = CDR_DIR, .keep = 1, .dry = 1 };
    busy(T, "Checking the download", NULL);
    if (zipx_foreach(zip, zl, unz_cb, &u) != 0 || !u.has_prx) {
        free(zip);
        snprintf(msg, (size_t)msz, "Unexpected download (no plugin inside). Nothing changed.");
        return -3;
    }
    busy(T, "Installing", NULL);
    u.dry = 0;
    r = zipx_foreach(zip, zl, unz_cb, &u);
    if (r == 0) {
        int pl = 0;
        char *prx = zipx_get(zip, zl, "cheatdevice_remastered/cheatdevice_remastered.prx", &pl);
        r = prx ? safe_write(CDR_PRX, prx, pl, 0) : -31;
        free(prx);
    }
    free(zip);
    if (r < 0) { snprintf(msg, (size_t)msz, "Could not write the files (0x%08X).", (unsigned)r); return r; }
    r = gta_set(GTA_CDR, 1);
    if (r < 0) { snprintf(msg, (size_t)msz, "Installed, game.txt not saved (0x%08X).", (unsigned)r); return r; }
    snprintf(msg, (size_t)msz, "CheatDevice is on (%d files). Restart Adrenaline.", u.written + 1);
    return 0;
}

static int cdr_userscripts(char *msg, int msz) {
    const char *T = "GTA > Community UserScripts";
    char *zip = NULL; int zl = 0;
    int r = fetch_simple(URL_CDR_US, 16 * 1024 * 1024, T, "Downloading UserScripts from GitHub", &zip, &zl);
    if (r < 0) { snprintf(msg, (size_t)msz, r == -2 ? "Cancelled." : "Download failed (0x%08X).", (unsigned)r); return r; }
    busy(T, "Installing", NULL);
    /* zipball: <owner-repo-sha>/LCS/... and /VCS/... -> SCRIPTS/LCS, SCRIPTS/VCS */
    int total_w = 0, total_k = 0;
    static const char *const SUB[2][2] = {
        { "/LCS/", CDR_DIR "/SCRIPTS/LCS" }, { "/VCS/", CDR_DIR "/SCRIPTS/VCS" },
    };
    for (int k = 0; k < 2 && r == 0; k++) {
        Unz u = { .marker = SUB[k][0], .dest = SUB[k][1], .keep = 2 };   /* keep yours */
        r = zipx_foreach(zip, zl, unz_cb, &u);
        total_w += u.written; total_k += u.kept;
    }
    free(zip);
    if (r < 0) { snprintf(msg, (size_t)msz, "Could not write the scripts (0x%08X).", (unsigned)r); return r; }
    if (total_k) snprintf(msg, (size_t)msz, "%d UserScripts added, %d already there (kept).", total_w, total_k);
    else         snprintf(msg, (size_t)msz, "%d UserScripts saved. CheatDevice > UserScripts.", total_w);
    return 0;
}

static int rc_install(char *msg, int msz) {
    const char *T = "GTA > Install Remastered Controls";
    char url[512];
    char *js = NULL; int jl = 0;
    int r = fetch_simple(URL_RC_REL, 512 * 1024, T, "Asking GitHub for the release", &js, &jl);
    if (r < 0) { snprintf(msg, (size_t)msz, r == -2 ? "Cancelled." : "Could not reach GitHub (0x%08X).", (unsigned)r); return r; }
    int ok = gh_asset(js, ".prx", "v2", url, sizeof(url)) || gh_asset(js, ".prx", "gta_remastered", url, sizeof(url));
    free(js);
    if (!ok) { snprintf(msg, (size_t)msz, "The release has no .prx file. Nothing changed."); return -2; }
    char *prx = NULL; int pl = 0;
    r = fetch_simple(url, 1024 * 1024, T, "Downloading gta_remastered.prx", &prx, &pl);
    if (r < 0) { snprintf(msg, (size_t)msz, r == -2 ? "Cancelled." : "Download failed (0x%08X).", (unsigned)r); return r; }
    char hex[65];
    update_sha256_hex(prx, (size_t)pl, hex);
    if (!is_prx(prx, pl) || (strcmp(hex, RC_V2_SHA) && strcmp(hex, RC_V1_SHA))) {
        free(prx);
        snprintf(msg, (size_t)msz, "Unexpected file (checksum). Nothing installed.");
        return -3;
    }
    mkdir_parents(RC_PRX);
    r = safe_write(RC_PRX, prx, pl, 0);
    free(prx);
    if (r < 0) { snprintf(msg, (size_t)msz, "Could not copy the plugin (0x%08X).", (unsigned)r); return r; }
    r = gta_set(GTA_RC, 1);
    if (r < 0) { snprintf(msg, (size_t)msz, "Installed, game.txt not saved (0x%08X).", (unsigned)r); return r; }
    snprintf(msg, (size_t)msz, "Remastered Controls is on. Restart Adrenaline.");
    return 0;
}

static int nr_install(char *msg, int msz) {
    const char *T = "GTA > Install Native Resolution";
    char *prx = NULL; int pl = 0;
    int r = fetch_simple(URL_NR_PRX, 1024 * 1024, T, "Downloading gta_native.prx (v0.3)", &prx, &pl);
    if (r < 0) { snprintf(msg, (size_t)msz, r == -2 ? "Cancelled." : "Download failed (0x%08X).", (unsigned)r); return r; }
    char hex[65];
    update_sha256_hex(prx, (size_t)pl, hex);
    if (!is_prx(prx, pl) || strcmp(hex, NR_SHA) != 0) {
        free(prx);
        snprintf(msg, (size_t)msz, "Unexpected file (checksum). Nothing installed.");
        return -3;
    }
    mkdir_parents(NR_PRX);
    r = safe_write(NR_PRX, prx, pl, 0);
    free(prx);
    if (r < 0) { snprintf(msg, (size_t)msz, "Could not copy the plugin (0x%08X).", (unsigned)r); return r; }
    r = gta_set(GTA_NR, 1);
    if (r < 0) { snprintf(msg, (size_t)msz, "Installed, game.txt not saved (0x%08X).", (unsigned)r); return r; }
    snprintf(msg, (size_t)msz, "On: about 20 FPS now. Restart Adrenaline.");
    return 0;
}

static int cpl_install(char *msg, int msz) {
    const char *T = "GTA > Install Camera Patch Lite";
    char *js = NULL; int jl = 0;
    int r = fetch_simple(URL_CPL_REL, 512 * 1024, T, "Asking GitHub for the latest release", &js, &jl);
    if (r < 0) { snprintf(msg, (size_t)msz, r == -2 ? "Cancelled." : "Could not reach GitHub (0x%08X).", (unsigned)r); return r; }
    char zurl[512], purl[512], iurl[512];
    int has_zip = gh_asset(js, ".zip", NULL, zurl, sizeof(zurl));
    int has_prx = gh_asset(js, ".prx", "camera_patch", purl, sizeof(purl));
    int has_ini = gh_asset(js, ".ini", "camera_patch", iurl, sizeof(iurl));
    free(js);
    char *prx = NULL, *ini = NULL;
    int pl = 0, il = 0;
    if (has_zip) {
        char *zip = NULL; int zl = 0;
        r = fetch_simple(zurl, 4 * 1024 * 1024, T, "Downloading Camera Patch Lite", &zip, &zl);
        if (r < 0) { snprintf(msg, (size_t)msz, r == -2 ? "Cancelled." : "Download failed (0x%08X).", (unsigned)r); return r; }
        prx = zipx_get(zip, zl, "camera_patch_lite.prx", &pl);
        ini = zipx_get(zip, zl, "camera_patch_lite.ini", &il);
        free(zip);
    } else if (has_prx && has_ini) {
        r = fetch_simple(purl, 1024 * 1024, T, "Downloading camera_patch_lite.prx", &prx, &pl);
        if (r == 0) r = fetch_simple(iurl, 1024 * 1024, T, "Downloading camera_patch_lite.ini", &ini, &il);
        if (r < 0) { free(prx); snprintf(msg, (size_t)msz, r == -2 ? "Cancelled." : "Download failed (0x%08X).", (unsigned)r); return r; }
    } else {
        snprintf(msg, (size_t)msz, "The release has no plugin file. Nothing changed.");
        return -2;
    }
    if (!prx || !ini || !is_prx(prx, pl) || il < 16) {
        free(prx); free(ini);
        snprintf(msg, (size_t)msz, "Unexpected download. Nothing installed.");
        return -3;
    }
    mkdir_parents(CPL_PRX);
    r = safe_write(CPL_PRX, prx, pl, 0);
    if (r == 0 && !file_exists(CPL_INI)) r = safe_write(CPL_INI, ini, il, 0);   /* keep yours */
    free(prx); free(ini);
    if (r < 0) { snprintf(msg, (size_t)msz, "Could not copy the plugin (0x%08X).", (unsigned)r); return r; }
    r = gta_set(GTA_CPL, 1);
    if (r < 0) { snprintf(msg, (size_t)msz, "Installed, game.txt not saved (0x%08X).", (unsigned)r); return r; }
    snprintf(msg, (size_t)msz, "Camera Patch Lite is on. Restart Adrenaline.");
    return 0;
}

/* 1 on, 0 off, -1 not in game.txt, -2 file not there */
static int gta_state(int i, const char *gtxt) {
    if (!file_exists(GTA[i].prx)) return -2;
    return gtxt ? gametxt_state(gtxt, GTA[i].needle, GTA[i].line) : -1;
}

static const char *gta_tag(int st) {
    return st == 1 ? "[on]" : st == -2 ? "[none]" : "[off]";
}

/* One plugin: what it does, then install / update / switch on or off. */
static void gta_plugin_screen(int i) {
    const GtaPlug *p = &GTA[i];
    char T[64];
    snprintf(T, sizeof(T), "GTA > %s", p->name);
    SceCtrlData old, now;
    char msg[80] = "";
    uint32_t msgcol = COLOR_GREEN;
    int sel = 0;
    drain(&old);
    while (1) {
        char *g = read_all(CW_GAMETXT, NULL, 1024 * 1024);
        int st = gta_state(i, g);
        free(g);
        const char *act[3];
        int na = 0;
        act[na++] = st == -2 ? "Download and install (from GitHub)" : "Download again (update)";
        if (st != -2) act[na++] = st == 1 ? "Turn it off" : "Turn it on";
        if (i == GTA_CDR && st != -2) act[na++] = "Get community UserScripts (GitHub)";
        if (sel >= na) sel = 0;

        display_start(); display_clear(COLOR_BG);
        title_bar(T);
        int y = TITLE_H + 6;
        for (int k = 0; k < p->ninfo; k++, y += LINE_H)
            draw_text(MENU_X, y, (k == 0 || strstr(p->info[k], "FPS")) ? COLOR_YELLOW : COLOR_TEXT, p->info[k]);
        y += 4;
        draw_text(MENU_X, y, st == 1 ? COLOR_GREEN : COLOR_DIM,
                  st == 1 ? "Now: installed and ON" : st == -2 ? "Now: not installed" : "Now: installed, OFF");
        y += LINE_H + 4;
        for (int k = 0; k < na; k++, y += LINE_H)
            draw_row(y, k == sel, act[k], COLOR_TEXT, NULL, 0);
        if (msg[0]) draw_text(MENU_X, y + 2, msgcol, msg);
        footer("[X] Do it   [O] Back");
        display_end();

        sceCtrlPeekBufferPositive(0, &now, 1);
        move_sel(&now, &old, &sel, na);
        if (pressed(&now, &old, SCE_CTRL_CIRCLE)) break;
        if (pressed(&now, &old, SCE_CTRL_CROSS)) {
            int r = 0;
            msg[0] = '\0';
            if (sel == 0) {
                if (!wifi_ready()) { snprintf(msg, sizeof(msg), "WiFi is not connected."); r = -1; }
                else if (i == GTA_CDR) r = cdr_install(msg, sizeof(msg));
                else if (i == GTA_RC)  r = rc_install(msg, sizeof(msg));
                else if (i == GTA_NR)  r = nr_install(msg, sizeof(msg));
                else                   r = cpl_install(msg, sizeof(msg));
            } else if (sel == 1) {
                r = gta_set(i, st == 1 ? 0 : 1);
                if (r == 0 && i == GTA_NR)
                    snprintf(msg, sizeof(msg), st == 1 ? "Off: back to about 30 FPS. Restart Adrenaline."
                                                       : "On: about 20 FPS now. Restart Adrenaline.");
                else if (r == 0) snprintf(msg, sizeof(msg), "Turned %s. Restart Adrenaline.", st == 1 ? "off" : "on");
                else        snprintf(msg, sizeof(msg), "Could not save game.txt (0x%08X).", (unsigned)r);
            } else {
                if (!wifi_ready()) { snprintf(msg, sizeof(msg), "WiFi is not connected."); r = -1; }
                else r = cdr_userscripts(msg, sizeof(msg));
            }
            msgcol = r == 0 ? COLOR_GREEN : COLOR_RED;
            drain(&old);
        }
        old = now;
    }
    drain(&old);
}

/* The GTA page: why, the four plugins, and switching TempAR/CWCheat off. */
static void gta_screen(void) {
    SceCtrlData old, now;
    int sel = 0;
    char msg[80] = "";
    uint32_t msgcol = COLOR_GREEN;
    drain(&old);
    while (1) {
        PlugStatus s;
        plug_status(&s);
        char *g = read_all(CW_GAMETXT, NULL, 1024 * 1024);
        int st[GTA_N];
        for (int i = 0; i < GTA_N; i++) st[i] = gta_state(i, g);
        free(g);
        const int n = GTA_N + 1;

        display_start(); display_clear(COLOR_BG);
        title_bar("Cheat Manager > GTA LCS / VCS");
        int y = TITLE_H + 6;
        draw_text(MENU_X, y, COLOR_YELLOW, "TempAR and CWCheat menus do not show in GTA Liberty"); y += LINE_H;
        draw_text(MENU_X, y, COLOR_YELLOW, "City / Vice City Stories: use CheatDevice Remastered."); y += LINE_H;
        if (s.psp_active) {
            char t[80];
            snprintf(t, sizeof(t), "%s is on: don't open its menu in GTA (it freezes).", psp_name(s.psp_active));
            draw_text(MENU_X, y, COLOR_RED, t);
        } else {
            draw_text(MENU_X, y, COLOR_DIM, "X shows what a plugin does before anything is installed.");
        }
        y += LINE_H + 6;
        for (int i = 0; i < n; i++) {
            const char *a = i < GTA_N ? GTA[i].name : "TempAR / CWCheat: turn off";
            const char *b = i < GTA_N ? GTA[i].what : "Only if GTA crashes. Other games lose cheats too.";
            const char *tag = i < GTA_N ? gta_tag(st[i]) : (s.psp_active ? "[on]" : "[off]");
            uint32_t tcol = (i == GTA_N && s.psp_active) ? COLOR_YELLOW : COLOR_GREEN;
            uint32_t tc = (i < GTA_N ? st[i] == 1 : s.psp_active) ? tcol : COLOR_DIM;
            if (i == sel) {
                display_rect(0, y - 1, SCREEN_W - 8, LINE_H * 2 + 2, COLOR_SEL_BG);
                display_text_transp(MENU_X, y, COLOR_SELECTED, a);
                display_text_transp(TAG_X, y, COLOR_SELECTED, tag);
                display_text_transp(MENU_X, y + LINE_H, COLOR_SELECTED, b);
            } else {
                draw_text(MENU_X, y, COLOR_TEXT, a);
                draw_text(TAG_X, y, tc, tag);
                draw_text(MENU_X, y + LINE_H, COLOR_DIM, b);
            }
            y += LINE_H * 2 + 6;
        }
        if (msg[0]) draw_text(MENU_X, y, msgcol, msg);
        footer("[X] Open   [O] Back");
        display_end();

        sceCtrlPeekBufferPositive(0, &now, 1);
        move_sel(&now, &old, &sel, n);
        if (pressed(&now, &old, SCE_CTRL_CIRCLE)) break;
        if (pressed(&now, &old, SCE_CTRL_CROSS)) {
            msg[0] = '\0';
            if (sel < GTA_N) {
                gta_plugin_screen(sel);
            } else if (!s.psp_active) {
                snprintf(msg, sizeof(msg), "TempAR and CWCheat are already off.");
                msgcol = COLOR_DIM;
            } else {
                const char *q[] = {
                    "Turn off TempAR and CWCheat for ALL PSP games?",
                    "Only needed if GTA crashes while one is on.",
                    "Turn it back on any time in Plugin Setup.",
                };
                if (ask_yes_no("Cheat Manager > GTA LCS / VCS", q, 3)) {
                    int r = psp_use_plugin(PSP_NONE, &s);
                    snprintf(msg, sizeof(msg), r == 0 ? "Turned off. Restart Adrenaline."
                                                      : "Could not save game.txt (0x%08X).", (unsigned)r);
                    msgcol = r == 0 ? COLOR_GREEN : COLOR_RED;
                }
            }
            drain(&old);
        }
        old = now;
    }
    drain(&old);
}

/* ════════════════════════════════════════════════════════════════════════
 * Main screen
 * ════════════════════════════════════════════════════════════════════════ */

static int count_psv(void) {
    int n = 0;
    SceUID d = sceIoDopen(VC_DB_DIR);
    if (d < 0) return 0;
    SceIoDirent e;
    while (sceIoDread(d, &e) > 0) {
        int nl = strlen(e.d_name);
        if (nl > 4 && !strcasecmp(e.d_name + nl - 4, ".psv")) n++;
    }
    sceIoDclose(d);
    return n;
}

/* How to Use: three pages, Left / Right (or L / R) to switch. */
static void help_screen(void) {
    static const char *const P0[] = {
        "1. Plugin Setup > \"VitaCheat: install / turn on\".",
        "   The right build for your firmware is downloaded.",
        "2. REBOOT the Vita (VitaCheat loads at boot).",
        "3. Download / Update Cheats > \"Vita: cheats for my",
        "   installed games\".",
        "4. Vita Games: pick your game. Green = installed.",
        "   US / EU / JP / Asia: pick the one that matches",
        "   your copy (L / R jump between regions).",
        "5. X turns a cheat ON: it starts by itself when the",
        "   game starts. Square turns them all off.",
        "6. In the game, press L + Right to open VitaCheat",
        "   and switch cheats while you play.",
    };
    static const char *const P1[] = {
        "1. Plugin Setup > \"TempAR: use for PSP games\".",
        "   TempAR is built into this app: no download.",
        "2. Download / Update Cheats > \"PSP: cheat",
        "   database\" (one file for thousands of games).",
        "3. PSP Games: your own games come first (green).",
        "   X turns a cheat ON for when the game starts.",
        "4. Close Adrenaline completely and start it again,",
        "   then start the game.",
        "5. In the game: press L + R + SELECT together to",
        "   open TempAR and switch cheats while you play.",
        "   (With CWCheat instead: hold SELECT 3 seconds.)",
        "Only one PSP cheat plugin runs at a time: picking",
        "one in Plugin Setup switches the other off.",
    };
    static const char *const P2[] = {
        "- Back up your saves first: some cheats break them.",
        "- Turn on a few cheats at a time: too many at once",
        "  can crash a game.",
        "- A cheat does nothing? It may be for another",
        "  region, game version or kind of copy (NoNpDrm /",
        "  Vitamin): the app warns when it can tell.",
        "- Some cheats say when to use them in their name",
        "  (for example \"activate on the title screen\").",
        "- VitaCheat menu won't open: Plugin Setup must say",
        "  Ready, then reboot. Your config must be in ur0:tai.",
        "- TempAR menu won't open: pick TempAR again in",
        "  Plugin Setup, restart Adrenaline; still no menu:",
        "  Adrenaline menu > Reset Adrenaline Settings.",
        "- Vita Games, Triangle: turns off cheats for games",
        "  you don't have installed.",
    };
    static const char *const P3[] = {
        "TempAR's and CWCheat's menus don't show in GTA Liberty",
        "City Stories and Vice City Stories. For these two use",
        "the GTA LCS / VCS page instead (Cheat Manager menu):",
        "- CheatDevice Remastered: cheats made for them.",
        "  In game: L + Up opens and closes it.",
        "- Remastered Controls: camera on the right stick.",
        "- Native Resolution: 960x544, but about 20 FPS",
        "  (30 again when you turn it off). US copies only.",
        "- Camera Patch Lite: right stick in ~80 other games.",
        "Each one is explained before it is downloaded from",
        "its author's GitHub. Restart Adrenaline afterwards.",
        "Plugin Setup > \"Put back my original game.txt\"",
        "undoes every game.txt change made by this app.",
    };
    static const char *const *PAGES[4] = { P0, P1, P2, P3 };
    static const int COUNT[4] = { 12, 13, 15, 13 };
    static const char *const TITLES[4] = {
        "Vita games (VitaCheat)", "PSP games (TempAR)", "Tips and problems", "GTA LCS / VCS",
    };
    SceCtrlData old, now;
    int pg = 0;
    drain(&old);
    while (1) {
        display_start(); display_clear(COLOR_BG);
        title_bar("Cheat Manager > How to Use");
        char t[64];
        snprintf(t, sizeof(t), "%s   (%d/4)", TITLES[pg], pg + 1);
        draw_text(MENU_X, TITLE_H + 6, COLOR_YELLOW, t);
        for (int i = 0; i < COUNT[pg]; i++)
            draw_text(MENU_X, TITLE_H + 6 + LINE_H * (i + 1) + 6, COLOR_TEXT, PAGES[pg][i]);
        footer("[Left/Right] Page   [O] Back");
        display_end();
        sceCtrlPeekBufferPositive(0, &now, 1);
        if (pressed(&now, &old, SCE_CTRL_CIRCLE) || pressed(&now, &old, SCE_CTRL_CROSS)) break;
        if (pressed(&now, &old, SCE_CTRL_RIGHT) || pressed(&now, &old, SCE_CTRL_RTRIGGER)) pg = (pg + 1) % 4;
        if (pressed(&now, &old, SCE_CTRL_LEFT)  || pressed(&now, &old, SCE_CTRL_LTRIGGER)) pg = (pg + 3) % 4;
        old = now;
    }
    drain(&old);
}

void cheat_manager_screen_run(void *font) {
    (void)font;
    /* in the order you set things up */
    static const char *const L[6] = {
        "How to Use (start here)",
        "Plugin Setup",
        "Download / Update Cheats",
        "Vita Games (VitaCheat)",
        "PSP Games (TempAR / CWCheat)",
        "GTA LCS / VCS (CheatDevice and more)",
    };
    SceCtrlData old, now;
    int sel = 0;
    PlugStatus s;
    int npsv = 0;
    int refresh = 1;
    drain(&old);
    while (1) {
        if (refresh) { plug_status(&s); npsv = count_psv(); refresh = 0; }
        int wrong_build = s.skprx && s.vc_build && ((s.vc_build == 6) != s.fw365);
        int vc_ok = s.skprx && !wrong_build && s.cfg_state == 1 && s.suprx && s.font;
        int psp_ok = s.psp_active && !s.psp_both;
        char d[6][80];
        snprintf(d[0], 80, "Step by step for Vita and PSP games.");
        snprintf(d[1], 80, "VitaCheat: %s   PSP: %s", vc_ok ? "ready" : "not set up",
                 s.psp_both ? "TWO plugins on" : psp_ok ? psp_name(s.psp_active) : "not set up");
        snprintf(d[2], 80, "Latest cheats from GitHub (needs WiFi).");
        snprintf(d[3], 80, "%d games with cheats. Turn cheats on before you play.", npsv);
        if (s.psp_db >= 0) snprintf(d[4], 80, "cheat.db %ld KB. Turn cheats on before you play.", s.psp_db / 1024);
        else               snprintf(d[4], 80, "No cheat.db yet: use Download first.");
        snprintf(d[5], 80, "CheatDevice Remastered, camera and HD plugins.");

        display_start(); display_clear(COLOR_BG);
        title_bar("Cheat Manager");
        draw_text(MENU_X, TITLE_H + 8, COLOR_DIM, "Back up your saves: some cheats can break them.");
        for (int i = 0; i < 6; i++) {
            int y = TITLE_H + 8 + LINE_H * 2 + i * (LINE_H * 2 + 8);
            uint32_t dc = COLOR_DIM;
            if (i == 1) dc = (vc_ok && psp_ok) ? COLOR_GREEN : COLOR_YELLOW;
            if (i == 4 && s.psp_db < 0) dc = COLOR_YELLOW;
            if (i == sel) {
                display_rect(0, y - 1, SCREEN_W - 8, LINE_H * 2 + 2, COLOR_SEL_BG);
                display_text_transp(MENU_X, y, COLOR_SELECTED, L[i]);
                display_text_transp(MENU_X, y + LINE_H, COLOR_SELECTED, d[i]);
                display_text_transp(SCREEN_W - 24, y, COLOR_SELECTED, ">");
            } else {
                draw_text(MENU_X, y, COLOR_TEXT, L[i]);
                draw_text(MENU_X, y + LINE_H, dc, d[i]);
                draw_text(SCREEN_W - 24, y, COLOR_DIM, ">");
            }
        }
        footer("[X] Open   [O] Back");
        display_end();

        sceCtrlPeekBufferPositive(0, &now, 1);
        move_sel(&now, &old, &sel, 6);
        if (pressed(&now, &old, SCE_CTRL_CIRCLE)) break;
        if (pressed(&now, &old, SCE_CTRL_CROSS)) {
            switch (sel) {
                case 5: gta_screen(); break;
                case 0: help_screen(); break;
                case 1: plugin_setup_screen(); break;
                case 2: download_screen(); break;
                case 3: vita_games_screen(); break;
                case 4: psp_games_screen(); break;
            }
            refresh = 1;
            drain(&old);
        }
        old = now;
    }
    drain(&old);
}
