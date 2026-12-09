/* SPDX-License-Identifier: GPL-3.0-only */

/* The first extension of docs/sdk/README.md: a Settings row after Legal that
 * opens a text page. */

#include "rv_api.h"
#include "rv_menus.h"
#include "rv_ui.h"

static rv_extension_handle self;

/* Every text is a key of translations/en.toml. */
static const rv_text_id about[] = {RV_TEXT(about)};

static const struct rv_screen screens[] = {
    RV_SCREEN_TEXT("about", RV_TEXT(hello), about),
};

static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_SETTINGS, RV_SETTINGS_LEGAL, RV_ROW_PUSH(RV_TEXT(hello), "about"),
                  .pane = RV_PANE(.caption = RV_TEXT(says_hello))),
};

static const struct rv_descriptor extension = {
    .size = sizeof extension, RV_SCREENS(screens), RV_ENTRIES(entries),
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    return &extension;
}
