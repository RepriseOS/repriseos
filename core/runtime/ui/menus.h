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
enum { MENU_SLOTS = 6, PHOTOS_SLOT = 5 };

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
};

enum {
    MENU_MAIN = 1u << 0,
    MENU_MUSIC = 1u << 1,
    MENU_EXTRAS = 1u << 2,
    MENU_SETTINGS = 1u << 3,
    MENU_VIDEOS = 1u << 4,
    MENU_PLAYING = 1u << 5,
    MENU_SONG = 1u << 6,
    MENU_ALBUM = 1u << 7,
    MENU_ARTIST = 1u << 8,
    MENU_PODCAST = 1u << 9,
    MENU_UNIVERSITY = 1u << 10,
    MENU_BOOK = 1u << 11,
    MENU_MOVIE = 1u << 12,
    MENU_TV = 1u << 13,
    MENU_VIDEO_PLAYLIST = 1u << 14,
    MENU_PHOTOS = 1u << 15,
    MENU_CONTEXT = 0x7fe0,
    MENU_TABLES = MENU_MAIN | MENU_MUSIC | MENU_EXTRAS | MENU_SETTINGS | MENU_VIDEOS |
        MENU_PHOTOS
};

extern struct installed *rvx_installed;

/* A hook bound when an entry sits in one of `menus`. */
struct menu_hook {
    uint16_t menus;
    struct rvx_hook hook;
};

#define MENU_HOOK(menu, site, handler) {MENU_##menu, {site, (u32)handler, -32768, 0, 0}}

/* 1 when an entry sits in one of `menus`. */
int rvx_menus_used(u32 menus);
void rvx_bind_menu_hooks(const struct menu_hook *hooks, u32 count);
/* The stock row an entry without `after` follows in menu `slot`. */
u32 rvx_menu_anchor(unsigned slot);
/* Tells Apple's open lists that the row `item` changed. */
void rvx_notify_item(u32 item);

/* context_menus.c */
void rvx_context_menus_bind(void);
/* Gives `ctx` the item, row and list of the last context menu when
 * `controller` built it, else leaves it alone. */
void rvx_context_row(struct context *ctx, void *controller);
/* After a context row's action: `opened` when it opened a screen. */
void rvx_context_done(void *controller, int opened);

/* stock_rows.c: claims the stock Settings rows the screens of `p` list. */
u32 rvx_stock_rows_claim(const Pkg *p, const struct rvx_descriptor *d);
void rvx_stock_rows_bind(void);
/* The pops of Apple's screens to a menu (rvx_pop_to_screen). */
void rvx_pops_bind(void);
