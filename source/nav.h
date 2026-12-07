#pragma once
/*
 * nav.h - held D-pad repeat for lists (v1.2.6)
 *
 * nav_repeat() is a drop-in for the "newly pressed" checks used by every
 * list: it is true on the first press, then, while the button stays held,
 * again after NAV_DELAY ms and every NAV_RATE ms after that. Only Up, Down,
 * Left and Right repeat; any other button behaves like a normal press.
 * Call it once per frame per button.
 */
#include <psp2/ctrl.h>

#define NAV_DELAY_MS 400   /* hold this long before it starts repeating */
#define NAV_RATE_MS  110   /* then one step this often (about 9 a second) */

int nav_repeat(const SceCtrlData *now, const SceCtrlData *old, unsigned int btn);

/* Move a Menu's selection one row (dir +1 / -1), skipping headers and
 * separators, wrapping at both ends, and scrolling so the row is shown. */
struct Menu;
void menu_nav_move(struct Menu *m, int dir);
