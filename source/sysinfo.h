#pragma once

/* Max scroll offset in pixels — caller clamps to this */
#define SYSINFO_MAX_SCROLL  488   /* v1.1.9: + Drive access; v1.2.6: + 2 RAM rows */

void sysinfo_draw(void *font, int scroll_y);
