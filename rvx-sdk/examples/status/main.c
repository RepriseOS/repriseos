/* SPDX-License-Identifier: GPL-3.0-only */

#include "rv_menus.h"
#include "rv_ui.h"
#include "osos-2.0.5.h"

static int level;

static void bar(const struct rv_context *ctx, uint32_t *value, uint32_t *maximum)
{
    (void)ctx;
    *value = level;
    *maximum = level ? 100 : 0;
}

static int input(const struct rv_context *ctx, const struct rv_input *event)
{
    if (event->kind != RV_INPUT_WHEEL)
        return 0;
    level += event->delta;
    level = level < 0 ? 0 : level > 100 ? 100 : level;
    rv_ui_refresh(ctx->self, "level");
    return 1;
}

static const struct rv_screen screens[] = {
    RV_SCREEN_STATUS("level", RV_TEXT(status), RV_TEXT(level), RV_TEXT(detail),
                     .status.bar = bar, .status.input = input,
                     .status.stock_icon = RES_Menu_Playing_Bitmap),
};
static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_SETTINGS, RV_SETTINGS_BRIGHTNESS,
                  RV_ROW_PUSH(RV_TEXT(status), "level")),
};
static const struct rv_descriptor extension = {
    .size = sizeof extension, RV_SCREENS(screens), RV_ENTRIES(entries),
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle self)
{
    (void)self;
    return &extension;
}
