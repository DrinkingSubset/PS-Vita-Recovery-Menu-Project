/*
 * nav.c - held D-pad repeat for lists (v1.2.6). See nav.h.
 */
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include "nav.h"
#include "menu.h"

/* If a button was not looked at for this long, a hold seen now started on
 * another screen (or the screen was busy): wait the full delay again
 * instead of jumping straight into fast repeat. */
#define NAV_STALE_MS 500

typedef struct {
    unsigned int btn;
    int on;                     /* a hold is being tracked */
    SceUInt64 start, last, seen;
} NavSlot;

static NavSlot g_slots[4] = {
    { SCE_CTRL_UP,    0, 0, 0, 0 },
    { SCE_CTRL_DOWN,  0, 0, 0, 0 },
    { SCE_CTRL_LEFT,  0, 0, 0, 0 },
    { SCE_CTRL_RIGHT, 0, 0, 0, 0 },
};

int nav_repeat(const SceCtrlData *now, const SceCtrlData *old, unsigned int btn) {
    NavSlot *s = 0;
    for (int i = 0; i < 4; i++)
        if (g_slots[i].btn == btn) s = &g_slots[i];
    if (!s)                                         /* not a D-pad direction */
        return (now->buttons & btn) && !(old->buttons & btn);

    SceUInt64 t = sceKernelGetProcessTimeWide();
    if (!(now->buttons & btn)) {                    /* released */
        s->on = 0;
        s->seen = t;
        return 0;
    }
    int stale = !s->on || (t - s->seen > (SceUInt64)NAV_STALE_MS * 1000);
    s->seen = t;

    if (!(old->buttons & btn)) {                    /* new press: one step */
        s->on = 1;
        s->start = s->last = t;
        return 1;
    }
    if (stale) {                                    /* held in from elsewhere */
        s->on = 1;
        s->start = s->last = t;
        return 0;
    }
    if (t - s->start >= (SceUInt64)NAV_DELAY_MS * 1000 &&
        t - s->last  >= (SceUInt64)NAV_RATE_MS  * 1000) {
        s->last = t;
        return 1;
    }
    return 0;
}

/* ── Menu lists (menu.c) ─────────────────────────────────────────────────── */
/* Must match draw.c: rows 24 px, separators 8 px, items from y=46 to 514 */
#define M_H_ITEM 24
#define M_H_SEP   8
#define M_CH     (514 - 46)

static int skip(const MenuItem *it) {
    return it->type == ITEM_SEPARATOR || it->type == ITEM_HEADER;
}

void menu_nav_move(struct Menu *m, int dir) {
    if (!m || m->count <= 0) return;
    int guard = 0;
    do {
        m->selected = (m->selected + dir + m->count) % m->count;
    } while (++guard < m->count && skip(&m->items[m->selected]));

    /* keep the selected row on screen, also after a wrap */
    if (m->selected < m->scroll) m->scroll = m->selected;
    int first = 0;
    while (first < m->count && skip(&m->items[first])) first++;
    if (m->selected <= first)
        m->scroll = 0;                       /* show headers above the top */
    else if (m->scroll == m->selected &&
             m->items[m->selected - 1].type == ITEM_HEADER)
        m->scroll--;                         /* keep a section header with it */
    while (m->scroll < m->selected) {
        int y = 0;
        for (int i = m->scroll; i < m->selected; i++)
            y += (m->items[i].type == ITEM_SEPARATOR) ? M_H_SEP : M_H_ITEM;
        if (y + M_H_ITEM <= M_CH) break;
        m->scroll++;
    }
}
