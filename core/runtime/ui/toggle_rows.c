/* SPDX-License-Identifier: GPL-3.0-only */
/* The rows of extensions in Settings > Main Menu and Music Menu. */

#include "menus.h"

static struct installed *visibility_entry(unsigned menu, unsigned index)
{
    for (struct installed *i = rvx_installed; i; i = i->next) {
        if (i->entry->shown && (i->entry->menus & SLOT_BIT(menu))) {
            if (!index--)
                return i;
        }
    }
    return NULL;
}

unsigned cfw_rvx_visible_rows(unsigned menu)
{
    unsigned n = 0;
    for (struct installed *i = rvx_installed; i; i = i->next)
        n += i->entry->shown && (i->entry->menus & SLOT_BIT(menu));
    return n;
}

int cfw_rvx_visible_property(unsigned menu, unsigned row, uint32_t type, int selected,
                             uintptr_t *out)
{
    struct installed *i = visibility_entry(menu, row);
    if (!i)
        return 0;
    if (type == OSOS_PROPERTY_STRING)
        *out = osos_ui_string(i->item + 2);
    else if (type == OSOS_RESOURCE_BMAP)
        *out = rvx_get_int(i->pkg, i->entry->shown)
                   ? osos_ui_bitmap(RES_Menu_Checked_Bitmap + selected)
                   : 0;
    else
        return 0;
    return 1;
}

/* Settings > Main Menu and Music Menu list Apple's rows from a table, Reset
 * Menu last; the toggle rows of extensions follow the stock row their entry
 * follows, unanchored ones come just before Reset Menu. */
static const u32 *toggle_table(unsigned menu)
{
    return (const u32 *)(menu == MENU_SLOT(RV_MENU_MUSIC) ? ADDR_MusicMenuSettingsRows
                                                          : ADDR_MainMenuSettingsRows);
}

static u32 toggle_count(unsigned menu)
{
    return menu == MENU_SLOT(RV_MENU_MUSIC) ? MusicMenuSettings_row_count
                                            : MainMenuSettings_row_count;
}

static int toggle_anchored(unsigned menu, u32 after)
{
    for (u32 a = 0; after && a + 1 < toggle_count(menu); a++)
        if (toggle_table(menu)[a * 5] == after)
            return 1;
    return 0;
}

/* The list position as Apple's index or CFW_RVX_TOGGLE_ROW plus a toggle row,
 * UINT32_MAX past the end; *anchor is the Apple index a toggle row follows. */
uint32_t cfw_rvx_visible_locate(unsigned menu, uint32_t position, uint32_t *anchor)
{
    u32 count = toggle_count(menu), at = 0;
    for (u32 a = 0; a < count; a++) {
        int reset = a + 1 == count;
        if (!reset && at++ == position)
            return a;
        unsigned n = 0;
        for (struct installed *i = rvx_installed; i; i = i->next) {
            if (!i->entry->shown || !(i->entry->menus & SLOT_BIT(menu)))
                continue;
            u32 after = i->entry->after ? i->entry->after : rvx_menu_anchor(menu);
            int here = reset ? !toggle_anchored(menu, after)
                             : after == toggle_table(menu)[a * 5];
            if (here && at++ == position) {
                *anchor = reset ? a - 1 : a;
                return CFW_RVX_TOGGLE_ROW + n;
            }
            n++;
        }
        if (reset && at++ == position)
            return a;
    }
    return UINT32_MAX;
}

void cfw_rvx_toggle_row(unsigned menu, unsigned row)
{
    struct installed *i = visibility_entry(menu, row);
    if (i)
        rvx_set_int(i->pkg, i->entry->shown, !rvx_get_int(i->pkg, i->entry->shown));
}
