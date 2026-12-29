/* SPDX-License-Identifier: GPL-3.0-only */

/* The second extension of docs/first-extension.md: a Settings screen with the
 * song that plays and a switch for its artist. */

#include "rv_api.h"
#include "rv_events.h"
#include "rv_media.h"
#include "rv_menus.h"
#include "rv_player.h"
#include "rv_ui.h"

/* The number is the setting's name in the saved settings: keep it. */
enum { KEY_SHOW_ARTIST = 1 };

static char title[128], artist[128];

static void read_song(void)
{
    struct rv_media_item item;
    title[0] = artist[0] = 0;
    if (rv_player_item(-1, &item) != RV_OK)
        return;
    rv_media_item_text(&item, RV_MEDIA_TEXT_TITLE, title, sizeof title);
    rv_media_item_text(&item, RV_MEDIA_TEXT_ARTIST, artist, sizeof artist);
}

static const char *title_text(const struct rv_context *ctx)
{
    (void)ctx;
    return title[0] ? title : rv_text(rv_self, RV_TEXT(no_song));
}

static const char *artist_text(const struct rv_context *ctx)
{
    (void)ctx;
    return artist;
}

enum { ROW_TITLE, ROW_ARTIST, ROW_SWITCH };

static const struct rv_row rows[] = {
    [ROW_TITLE] = RV_ROW_INFO(0, title_text),
    [ROW_ARTIST] = RV_ROW_INFO(0, artist_text),
    [ROW_SWITCH] = RV_ROW_SETTING(RV_TEXT(show_artist), KEY_SHOW_ARTIST),
};

static int available(const struct rv_context *ctx, uint32_t row)
{
    return row != ROW_ARTIST || (artist[0] && rv_setting_int_get(ctx->self, KEY_SHOW_ARTIST));
}

static const struct rv_setting settings[] = {
    RV_SETTING_BOOL(KEY_SHOW_ARTIST, RV_TEXT(show_artist), 1),
};

static const struct rv_screen screens[] = {
    RV_SCREEN_LIST("song", RV_TEXT(current_song), rows, .list.available = available),
};

static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_SETTINGS, 0, RV_ROW_PUSH(RV_TEXT(current_song), "song")),
};

static void refresh(void)
{
    read_song();
    rv_ui_refresh(rv_self, "song");
}

/* Another song plays. */
static void event(uint32_t event, uint32_t value)
{
    (void)event, (void)value;
    refresh();
}

static void setting_changed(uint16_t key)
{
    (void)key;
    rv_ui_refresh(rv_self, "song");
}

/* The player exists from here on. */
static void ready(void)
{
    read_song();
}

RV_EXTENSION(RV_SETTINGS(settings), RV_SCREENS(screens), RV_ENTRIES(entries), .event = event,
             .setting_changed = setting_changed, .ready = ready);
