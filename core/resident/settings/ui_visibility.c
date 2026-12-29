/* SPDX-License-Identifier: GPL-3.0-only */
/* Extension rows in Settings > Main Menu and Music Menu, after the stock row
 * their entry follows, Reset Menu last. */
#include "ui_visibility.h"
#include "osos.h"
#include "resident/patch.h"
#include "runtime/runtime.h"

static const uint32_t settings_items[] = {RES_Settings_MainMenu_Item,
                                          RES_Settings_MusicMenu_Item};

static const uint32_t *native_rows(unsigned menu)
{
    return (const uint32_t *)(menu ? ADDR_MusicMenuSettingsRows
                                   : ADDR_MainMenuSettingsRows);
}

static uint32_t native_count(unsigned menu)
{
    return menu ? MusicMenuSettings_row_count : MainMenuSettings_row_count;
}

enum { RVX_VISIBILITY_ROW = RVX_TOGGLE_ROW };

static uint32_t locate(unsigned menu, uint32_t position, uint32_t *anchor)
{
    if (!rvx_visible_rows(menu))
        return position < native_count(menu) ? position : UINT32_MAX;
    return rvx_visible_locate(menu, position, anchor);
}

static uint32_t displayed_index(unsigned menu, uint32_t row)
{
    uint32_t anchor;
    return locate(menu, row, &anchor);
}

void reprise_ui_visibility_adjust_property(uint32_t type, uint32_t property,
                                           uintptr_t *out)
{
    if (type == OSOS_PROPERTY_COUNT &&
        (property == SettingsProperty_MainMenuRows || property == SettingsProperty_MusicMenuRows))
        *out += rvx_visible_rows(property == SettingsProperty_MusicMenuRows);
}

int reprise_ui_visibility_property(void *model, uint32_t type, uint32_t property,
                                   uint32_t index, uintptr_t *out)
{
    if (property != SettingsProperty_MainMenuRows && property != SettingsProperty_MusicMenuRows)
        return osos_settings_indexed_property(model, type, property, index, out);
    unsigned menu = property == SettingsProperty_MusicMenuRows;
    const uint32_t *rows = native_rows(menu);
    uint32_t anchor = 0, original = locate(menu, index, &anchor);
    if (original == UINT32_MAX)
        return 0;
    if (original & RVX_VISIBILITY_ROW) {
        unsigned selected = index == osos_selection_index(osos_ui_selection());
        if (rvx_visible_property(menu, original - RVX_VISIBILITY_ROW, type, selected,
                                 out))
            return 1;
        /* Drawn like the row it follows: top level or indented. */
        return osos_settings_indexed_property(model, type, property, anchor, out);
    }
    int result = osos_settings_indexed_property(model, type, property, original, out);
    if (result && type == OSOS_RESOURCE_BMAP) {
        int checked = ((const uint8_t *)rows)[original * 20 + 16] != 0;
        void *selection = osos_ui_selection();
        int selected = index == osos_selection_index(selection);
        uint32_t icon = checked ? RES_Menu_Checked_Bitmap + selected
                        : selected && original == native_count(menu) - 1
                            ? RES_Menu_Chevron_Bitmap
                            : 0;
        *out = icon ? osos_ui_bitmap(icon) : 0;
    }
    return result;
}

PATCH_ARM uint32_t reprise_ui_main_menu_index(void *selection)
{
    return displayed_index(0, osos_selection_index(selection));
}

PATCH_ARM uint32_t reprise_ui_music_menu_index(void *selection)
{
    return displayed_index(1, osos_selection_index(selection));
}

static void toggle(void *model, unsigned menu, uint32_t index)
{
    if (index != UINT32_MAX && (index & RVX_VISIBILITY_ROW)) {
        rvx_toggle_row(menu, index - RVX_VISIBILITY_ROW);
        osos_model_notify(model, OSOS_NOTIFY_ALL, settings_items[menu]);
        return;
    }
    if (index < native_count(menu) - 1)
        osos_menu_toggle(model, menu, index);
}

PATCH_ARM void reprise_ui_main_menu_toggle(void *model, uint32_t index)
{
    toggle(model, 0, index);
}

PATCH_ARM void reprise_ui_music_menu_toggle(void *model, uint32_t index)
{
    toggle(model, 1, index);
}
