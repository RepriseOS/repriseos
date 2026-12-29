/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "runtime/ui/native/native_ui.h"
#include "runtime/runtime.h"
#include "osos.h"
#include "resident/string_equal.h"
#include "rv_sites.h"

/* The menu entries of started extensions, shared by menus.c, context_menus.c,
 * stock_rows.c and toggle_rows.c. */

/* Main, Music, Extras, Settings, Videos and Photos: the menus with a row table. */
enum { MENU_SLOTS = 6, PHOTOS_SLOT = MENU_SLOT(RV_MENU_PHOTOS) };

struct installed {
    struct installed *next;
    const struct menu_entry *entry;
    Pkg *pkg;
    u32 item, source_id;
    void *row[MENU_SLOTS];
    char action[16];
    /* A hosted entry's place: the host, its main-module list screen and the
     * declared row the guest follows; host NULL while the row is in its stock
     * menu. host_row is the copy in the host's table, built once. */
    Pkg *host;
    const struct screen *host_screen;
    u32 host_index;
    void *host_row;
    uint8_t off; /* the last answer of a menu row's `available` was 0 */
};

/* Whether a menu row shows. A context menu asks `available` itself. */
static inline int rvx_entry_on(const struct installed *i)
{
    return !i->off && (!i->entry->shown || rvx_get_int(i->pkg, i->entry->shown));
}

enum {
    MENU_MAIN = 1u << RV_MENU_MAIN,
    MENU_MUSIC = 1u << RV_MENU_MUSIC,
    MENU_EXTRAS = 1u << RV_MENU_EXTRAS,
    MENU_SETTINGS = 1u << RV_MENU_SETTINGS,
    MENU_VIDEOS = 1u << RV_MENU_VIDEOS,
    MENU_PLAYING = 1u << RV_MENU_NOW_PLAYING_CONTEXT,
    MENU_SONG = 1u << RV_MENU_SONG_CONTEXT,
    MENU_ALBUM = 1u << RV_MENU_ALBUM_CONTEXT,
    MENU_ARTIST = 1u << RV_MENU_ARTIST_CONTEXT,
    MENU_PODCAST = 1u << RV_MENU_PODCAST_EPISODE_CONTEXT,
    MENU_UNIVERSITY = 1u << RV_MENU_ITUNES_U_EPISODE_CONTEXT,
    MENU_BOOK = 1u << RV_MENU_AUDIOBOOK_CONTEXT,
    MENU_MOVIE = 1u << RV_MENU_MOVIE_CONTEXT,
    MENU_TV = 1u << RV_MENU_TV_EPISODE_CONTEXT,
    MENU_VIDEO_PLAYLIST = 1u << RV_MENU_VIDEO_PLAYLIST_CONTEXT,
    MENU_PHOTOS = 1u << RV_MENU_PHOTOS,
    MENU_CONTEXT = MENU_PLAYING | MENU_SONG | MENU_ALBUM | MENU_ARTIST | MENU_PODCAST |
        MENU_UNIVERSITY | MENU_BOOK | MENU_MOVIE | MENU_TV | MENU_VIDEO_PLAYLIST,
    MENU_TABLES = MENU_MAIN | MENU_MUSIC | MENU_EXTRAS | MENU_SETTINGS | MENU_VIDEOS |
        MENU_PHOTOS
};

extern struct installed *rvx_installed;

/* A hook bound when an entry sits in one of `menus`. */
struct menu_hook {
    u32 menus;
    struct rvx_hook hook;
};

#define MENU_HOOK(menu, site, handler)                                                 \
    {MENU_##menu, {site, (u32)handler, INT16_MIN, RV_HOOK_MODE_FILTER, 0}}

/* 1 when an entry sits in one of `menus`. */
int rvx_menus_used(u32 menus);
void rvx_bind_menu_hooks(const struct menu_hook *hooks, u32 count);
/* The stock row an entry without `after` follows in menu `slot`. */
u32 rvx_menu_anchor(unsigned slot);
/* The row table of menu `slot`. */
u32 rvx_menu_table(unsigned slot);
/* Tells Apple's open lists that the row `item` changed. */
void rvx_notify_item(u32 item);

/* context_menus.c */
void rvx_context_menus_bind(void);
/* Gives `ctx` the item, row and list of the last context menu when
 * `controller` built it, else leaves it alone. */
void rvx_context_row(struct context *ctx, void *controller);
/* After a context row's action: `opened` when it opened a screen. */
void rvx_context_done(void *controller, int opened);

/* selection.c */
/* `item` stays the caller's. */
const struct rv_media_selection *rvx_selection_item(struct rv_media_selection *out,
                                                    const void *item);
/* The songs of row `row` of Apple's album or artist list. */
const struct rv_media_selection *rvx_selection_group(struct rv_media_selection *out,
                                                     void *controller, int32_t row);
/* A screen has its own copy of the selection. */
void rvx_selection_keep(const struct rv_media_selection *s);
/* A screen with the selection is gone. */
void rvx_selection_left(const struct rv_media_selection *s);
/* The screen that was to keep `s` did not open: the menu's action still reads it. */
void rvx_selection_unopened(const struct rv_media_selection *s);
/* A menu row's action has returned. */
void rvx_selection_done(void);
u32 rvx_selection_on_the_go(u32 app, u32 row, u32 browser, u32 save, const void *next);

/* stock_rows.c: claims the stock Settings rows the screens of `p` list. */
u32 rvx_stock_rows_claim(const Pkg *p, const struct rvx_descriptor *d);
void rvx_stock_rows_bind(void);
/* The pops of Apple's screens to a menu (stock_rows.c). */
void rvx_pops_bind(void);
