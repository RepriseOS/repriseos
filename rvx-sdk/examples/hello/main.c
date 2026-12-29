/* SPDX-License-Identifier: GPL-3.0-only */

/* The first extension of docs/first-extension.md: a Settings row that opens a
 * text page. */

#include "rv_api.h"
#include "rv_menus.h"
#include "rv_ui.h"

/* Every text is a key of translations/en.toml. */
static const rv_text_id about[] = {RV_TEXT(about)};

static const struct rv_screen screens[] = {
    RV_SCREEN_TEXT("about", RV_TEXT(hello), about),
};

static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_SETTINGS, 0, RV_ROW_PUSH(RV_TEXT(hello), "about"),
                  .pane = RV_PANE(.caption = RV_TEXT(says_hello))),
};

RV_EXTENSION(RV_SCREENS(screens), RV_ENTRIES(entries));
