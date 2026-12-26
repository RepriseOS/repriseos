/* SPDX-License-Identifier: GPL-3.0-only */

/* An interface: one extension draws the screens the others declare, and those
 * of RepriseOS. It gives the core a canvas screen of its main module
 * (rv_ui_renderer_set). Each list, choice, slider, text page, dialog, progress
 * and status screen that opens from then on is a page: that canvas, drawn once
 * per open page. */

#ifndef RV_PAGE_H
#define RV_PAGE_H
#include "rv_api.h"

/* The kinds an interface draws, as bits of rv_ui_renderer_set's `kinds`. A
 * screen of any other kind opens in the stock look. */
#define RV_PAGE_BIT(screen_kind) (1u << (screen_kind))
enum {
    RV_PAGES_LISTS = 1 << RV_SCREEN_KIND_LIST | 1 << RV_SCREEN_KIND_DYNAMIC_LIST |
                     1 << RV_SCREEN_KIND_CHOICE | 1 << RV_SCREEN_KIND_MULTI_CHOICE,
    RV_PAGES_ALL = RV_PAGES_LISTS | 1 << RV_SCREEN_KIND_SLIDER | 1 << RV_SCREEN_KIND_TEXT |
                   1 << RV_SCREEN_KIND_DIALOG | 1 << RV_SCREEN_KIND_PROGRESS |
                   1 << RV_SCREEN_KIND_STATUS,
};

/* The largest `maximum` of a bar: `value` times a width in pixels fits an int. */
#define RV_PAGE_BAR_MAX 0x3fffff

/* A page as it is now, `ctx->arg` of the canvas's callbacks. One struct per
 * open page, valid until `released` returns. In `released` the page has no rows,
 * texts or picture any more. The core writes every field but `scroll_max` and
 * `data`. */
struct rv_page {
    const char *extension; /* the id of the extension the page belongs to, "reprise"
                              for one of RepriseOS */
    const char *screen;    /* the screen's id, NULL for one made from a setting */
    uint16_t setting;      /* the setting's key on a choice, multi-choice or slider
                              page, else 0 */
    uint8_t kind;          /* rv_screen_kind */
    uint8_t menu;          /* 1 while the long-press menu is open: `count`, `selected`
                              and the rows are the menu's */
    uint32_t count;        /* rows, paragraphs, buttons or a slider's positions */
    uint32_t selected;     /* the highlighted one, or the slider's position */
    int32_t value;         /* a slider's position, or a bar's value */
    int32_t maximum;       /* the last position, or the bar's end, 0 for no bar. A bar
                              above RV_PAGE_BAR_MAX is scaled down with its value */
    int32_t scroll;        /* a text page: the pixels it is scrolled by */
    int32_t scroll_max;    /* set by the draw callback: the end of `scroll` */
    void *data;            /* the interface's own, NULL when the page opens */
};

/* A row, paragraph, button or slider position. The texts stay valid until the
 * next rv_page_ call or until the callback returns. */
struct rv_page_row {
    const char *label;
    const char *value;     /* "" for none */
    const char *extension; /* the id of the extension the row belongs to */
    const char *id;        /* the row's id, NULL for none */
    uint8_t kind;          /* rv_row_kind on a list, else 0 */
    uint8_t opens;         /* 1 for RV_ROW_PUSH, for RV_DETAIL_BELOW_SUBMENU and for
                              one of Apple's rows without a value: the row leads to
                              another screen */
    uint8_t checked;       /* 1 for the chosen row of a choice */
    uint8_t status;        /* rv_row_status */
    uint8_t detail;        /* rv_detail: where `value` goes */
    uint8_t reserved[3];
};

enum rv_page_text {
    RV_PAGE_TEXT_TITLE,
    RV_PAGE_TEXT_CAPTION, /* what the preview pane says about the highlighted row */
    RV_PAGE_TEXT_EMPTY,   /* a list without rows */
    RV_PAGE_TEXT_MESSAGE, /* a dialog, progress or status page */
    RV_PAGE_TEXT_DETAIL,
};

/* Draws the pages of `kinds` (RV_PAGE_BIT, or RV_PAGES_ALL) with the canvas
 * screen `screen` of the caller's main module. Open screens keep their look.
 * One extension at a time: RV_ALREADY_BOUND while another one draws them.
 *
 * RV_NOT_FOUND without such a canvas, RV_BAD_ARGUMENT for no or unknown kinds.
 *
 * NULL for `screen` gives the pages up, from any callback: the open ones close,
 * and screens open in the stock look again. RV_CONFLICT while a dialog, a
 * progress or a status page is open, RV_NOT_FOUND when the caller draws none.
 *
 * The canvas's callbacks run with the interface's handle in ctx->self and the
 * page in ctx->arg, after the page's own. A page that closes in its own `opened`
 * brings only `released`. `input` comes first for every event but those a status
 * page takes itself. What it answers 0 to does what it does on the stock screen:
 * - the wheel moves the highlight, the slider or the text
 * - Select acts, on its release, and closes a slider
 * - a held Select opens the screen's long-press menu on the same page
 * - Menu closes the menu or the page, and asks a progress page's `cancel`
 *
 * A screen opens in the stock look while the music library loads and without
 * memory for the page. */
int (rv_ui_renderer_set)(rv_extension_handle self, const char *screen, uint32_t kinds);

/* Row `index` of the page. RV_NOT_FOUND past the last one. */
int (rv_page_row)(const struct rv_page *page, uint32_t index, struct rv_page_row *row);
/* A text of the page, "" for none. It stays valid as a row's texts do. */
const char *(rv_page_text)(const struct rv_page *page, enum rv_page_text text);
/* The picture that belongs to the page now, for rv_gfx_bmap: the icon of a
 * status page, or the one the preview pane shows for the highlighted row. NULL
 * for none. Valid until the callback returns: ask again in every draw. */
const void *(rv_page_bitmap)(const struct rv_page *page);

/* Does what choosing one of Apple's rows does: opens its screen over the one on
 * top, or steps the setting of a row with a value. `item` is a row of the Main
 * menu (RV_MAIN_, and RES_MainMenu_*_Item for those of Music) or of Settings
 * (RV_SETTINGS_) in rv_menus.h, shown there or not. Menu then returns to the
 * screen below. RV_NOT_FOUND for any other item. RV_CONFLICT in a draw callback,
 * in `covered` while another of these screens opens, while the music library
 * loads and over a lock screen. */
int (rv_stock_screen_open)(rv_extension_handle self, uint32_t item);

#endif
