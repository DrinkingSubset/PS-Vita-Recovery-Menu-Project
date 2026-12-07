#pragma once

#define MAX_PLUGINS 128

int         plugins_load(void);
int         plugins_get_count(void);
const char *plugins_get_name(int idx);
const char *plugins_get_section(int idx);
const char *plugins_get_path(int idx);      /* full path as written in the config */
const char *plugins_get_config_path(void);   /* path of the active tai config */
int         plugins_is_enabled(int idx);
void        plugins_toggle(int idx);
int         plugins_save(void);
int plugins_is_essential(int idx);
/* v1.2.4: 1 = Safe Mode leaves this plugin on: the essentials above, plus
 * storage plugins (yamt, usbmc) and this app's boot plugins. Same list as
 * Auto Safe Mode in boot_recovery.skprx. */
int plugins_keep_in_safe_mode(int idx);
int plugins_remove_duplicates(void);
int plugins_clean_config(void);
int plugins_apply_safe_mode(void);  /* disable all non-essential plugins, no confirm */
int plugins_last_error(void);       /* detail code of the last load/save failure */
int plugins_snapshot(const char *suffix);   /* copy config to <config>.<suffix> */
