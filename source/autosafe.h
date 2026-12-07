#pragma once
/*
 * autosafe.h - Plugin Fix Mode > Auto Safe Mode (v1.2.5).
 * The setting itself is a file: ur0:tai/autosafe_off means OFF. The boot
 * plugin (boot_recovery.skprx) checks the same file at every boot.
 */

int  autosafe_is_on(void);
void autosafe_set(int on);

/* Full screen: explains what Auto Safe Mode does, X turns it on / off. */
void autosafe_screen_run(void);
