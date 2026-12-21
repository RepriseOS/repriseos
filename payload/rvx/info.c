/* SPDX-License-Identifier: GPL-3.0-only */

/* Settings > RepriseOS Info, after Legal, and the row's icon pane. Its
 * screens are the overlay overlays/info.c. */

#include "screen.h"
#include "text.h"
#include "../../rvx-sdk/osos-2.0.5.h"
#include "../../rvx-sdk/rv_api.h"

static const char *version_text(const struct context *ctx)
{
    (void)ctx;
    return CFW_VERSION_TEXT " (" CFW_REVISION ")";
}

static const struct bitmap icon = {"settings-info"};
static const struct pane pane = {.text = version_text, .bitmap = &icon};

const struct menu_entry rvx_core_entries[] = {
    {.menus = RV_MENU_BIT(RV_MENU_SETTINGS),
     .after = RES_SettingsMenu_Legal_Item,
     .row = {.label = CORE_TEXT(repriseos_info), .kind = RV_ROW_KIND_PUSH, .screen = "info"},
     .pane = &pane},
};
const u32 rvx_core_entry_count = sizeof rvx_core_entries / sizeof rvx_core_entries[0];
