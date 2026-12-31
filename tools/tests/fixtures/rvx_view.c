/* SPDX-License-Identifier: GPL-3.0-only */
/* The view of a canvas in place of one of Apple's screens: its items, its focus as rows
 * come and go, the keys that act, and what the buttons do without an `input`. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#pragma GCC diagnostic ignored "-Wpragmas"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wvoid-pointer-to-int-cast"
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/runtime/internal.h"
#include "../../../core/runtime/ui/screens.h"
#undef _Static_assert
static int clicks, blocks;

static void click(void)
{
    clicks++;
}

#undef ADDR_Clicker_PlayClick
#define ADDR_Clicker_PlayClick click
#define osos_import_alloc(bytes) (blocks++, malloc(bytes))
#define osos_import_free(block) (blocks--, free(block))
#include "../../../core/runtime/libraries/pages/view.c"

struct frame *rvx_top, *rvx_closing, *rvx_drawing;
static void *top;
static int redraws;

void *rvx_top_controller(void)
{
    return top;
}

struct frame *rvx_frame_of(void *c)
{
    return rvx_top && rvx_top->ctx.controller == c ? rvx_top : NULL;
}

void rvx_canvas_redraw(struct frame *f)
{
    redraws++;
}

void rvx_count_alloc(Pkg *p, u32 bytes)
{
}

void rvx_count_free(Pkg *p, u32 bytes)
{
}

u32 rvx_hash(const char *s)
{
    u32 h = 1;
    while (*s)
        h = h * 31 + (uint8_t)*s++;
    return h;
}

int rvx_media_list_need(Pkg *p)
{
    return 1;
}

/* The Main menu. */
static u32 menu[] = {11, 12, 13, 14}, menu_length = 4, chosen_row;

u32 rows_count(const Pkg *p, enum rv_menu m, u32 item, u32 *index)
{
    for (u32 i = 0; i < menu_length; i++)
        if (item && menu[i] == item)
            *index = i;
    return menu_length;
}

int rows_read(const Pkg *p, enum rv_menu m, u32 index, struct rv_menu_row *out)
{
    *out =
        (struct rv_menu_row){sizeof *out, menu[index], "row", "", "", NULL, 0, 1, {0}};
    return RV_OK;
}

int rows_select(u32 item)
{
    chosen_row = item;
    return RV_OK;
}

const char *rows_title(enum rv_menu m)
{
    return "Extras";
}

const char *apple_title_of(void *c)
{
    return "iPod";
}

void *page_main_menu(void)
{
    return NULL;
}

static u32 place;

u32 page_place_of(const struct frame *f)
{
    return place;
}

/* Search. */
static u32 held = ~0u, result_chosen = ~0u;

int search_set(const char *text)
{
    return RV_OK;
}

int search_get(u32 *count, int *searching)
{
    *count = 3, *searching = 1;
    return RV_OK;
}

int search_row(u32 index, struct search_row *out)
{
    *out = (struct search_row){"hit", "8 Songs", 0};
    return RV_OK;
}

int search_select(u32 index)
{
    result_chosen = index;
    return RV_OK;
}

int search_hold(u32 index)
{
    held = index;
    return RV_OK;
}

/* The albums. */
static char names[3][8] = {"a", "b", "c"};
static u32 list_result, chosen_album = ~0u, open_rows, menu_chosen = ~0u;

static int info(const struct rv_media_selection *s, struct rv_media_list_info *i)
{
    i->count = 3, i->title = "Albums";
    return (int)list_result;
}

static int row(const struct rv_media_selection *s, u32 index, struct rv_media_row *r)
{
    r->title = names[index], r->subtitle = "artist", r->kind = RV_MEDIA_ROW_KIND_GROUP;
    r->items = 7, r->artwork = 0, r->unplayed = r->video = 0;
    return (int)list_result;
}

static int select_album(rv_extension_handle h, const struct rv_media_selection *s,
                        u32 i)
{
    chosen_album = i;
    return RV_OK;
}

static int prepare(rv_extension_handle h, const struct rv_media_selection *s, u32 i)
{
    open_rows = 2;
    return RV_OK;
}

static int menu_row(rv_extension_handle h, u32 i, struct rv_menu_row *r)
{
    r->label = i ? "Browse" : "Add";
    r->value = r->extension = "";
    return RV_OK;
}

static int menu_select(rv_extension_handle h, u32 i)
{
    menu_chosen = i, open_rows = 0;
    return RV_OK;
}

static u32 rows_open(const struct frame *f)
{
    return open_rows;
}

static void menu_shut(void)
{
    open_rows = 0;
}

const struct rvx_media_list_calls *rvx_media_list_library(void)
{
    static const struct rvx_media_list_calls calls = {.info = info,
                                                      .row = row,
                                                      .select = select_album,
                                                      .menu_prepare = prepare,
                                                      .menu_row = menu_row,
                                                      .menu_select = menu_select,
                                                      .menu_rows = rows_open,
                                                      .menu_close = menu_shut};
    return &calls;
}

static struct screen canvas = {.kind = RV_SCREEN_KIND_CANVAS};
static struct frame f = {.screen = &canvas};
static const struct rv_context *ctx = (const struct rv_context *)&f.ctx;

static int press(uint8_t button, int hold)
{
    struct input in = {.kind = RV_INPUT_KIND_PRESS, .button = button};
    int taken = page_view_input(&f, &in);
    in.kind = hold ? RV_INPUT_KIND_LONG_PRESS : RV_INPUT_KIND_RELEASE;
    return taken | page_view_input(&f, &in);
}

static void wheel(int steps)
{
    struct input in = {.kind = RV_INPUT_KIND_WHEEL, .delta = (int16_t)steps};
    assert(page_view_input(&f, &in));
}

static void home(void)
{
    struct rv_item item;
    place = RV_PLACE_HOME;
    f.stock_screen = 1;
    const struct rv_view *v = rv_context_view(ctx);
    assert(v->count == 4 && !v->focus && v->focus_key == 11 &&
           v->shape == RV_SHAPE_LIST);
    assert(!strcmp(rv_view_text(v, RV_VIEW_TITLE), "iPod"));
    assert(rv_view_item(v, 0, &item) == RV_OK && !strcmp(item.owner, "system") &&
           item.opens);
    assert(rv_view_item(v, 4, &item) == RV_NOT_FOUND);
    wheel(2);
    assert(clicks == 1 && redraws == 1 && rv_context_view(ctx)->focus_key == 13);
    wheel(9);
    wheel(1);
    assert(clicks == 2 && rv_context_view(ctx)->focus == 3);
    wheel(-1);
    assert(rv_context_view(ctx)->focus_key == 13);
    /* The focus stays on its row as one above goes, and near it as it goes itself. */
    memmove(menu, menu + 1, sizeof menu - sizeof *menu);
    menu_length = 3;
    v = rv_context_view(ctx);
    assert(v->focus == 1 && v->focus_key == 13);
    menu_length = 1;
    assert(rv_context_view(ctx)->focus_key == 12);
    assert(press(RV_BUTTON_CENTER, 0) && chosen_row == 12);
    chosen_row = 0;
    assert(press(RV_BUTTON_CENTER, 1) && !chosen_row && !open_rows);
    /* Menu, Play and a release without its press stay with Apple's code. */
    assert(!press(RV_BUTTON_MENU, 0) && !press(RV_BUTTON_PLAY, 0));
    struct input up = {.kind = RV_INPUT_KIND_RELEASE, .button = RV_BUTTON_CENTER};
    page_view_input(&f, &up);
    assert(!chosen_row);
    rvx_drawing = &f;
    assert(rv_view_act(ctx, 12) == RV_BAD_CONTEXT);
    rvx_drawing = NULL;
    top = NULL;
    assert(rv_view_act(ctx, 12) == RV_NOT_READY);
    top = &f;
    assert(rv_view_of(ctx, RV_PLACE_ALBUMS, &v) == RV_UNSUPPORTED && !v);
    assert(rv_view_of(ctx, RV_PLACE_EXTRAS, &v) == RV_OK && v->count == 1);
    assert(!strcmp(rv_view_text(v, RV_VIEW_TITLE), "Extras"));
}

static void albums(void)
{
    static const struct rv_media_selection selection;
    struct rv_item item;
    place = RV_PLACE_ALBUMS;
    f.ctx.selection = &selection;
    f.selected = f.focus_key = 0;
    const struct rv_view *v = rv_context_view(ctx);
    assert(v->count == 3 && !strcmp(rv_view_text(v, RV_VIEW_TITLE), "Albums"));
    assert(rv_view_item(v, 1, &item) == RV_OK && !strcmp(item.label, "b") &&
           item.count == 7);
    u32 key = item.key;
    assert(rv_view_act(ctx, key) == RV_OK && chosen_album == 1);
    /* The library changed: another album has the place. */
    strcpy(names[1], "x");
    assert(rv_view_act(ctx, key) == RV_STALE);
    strcpy(names[1], "b");
    wheel(1);
    assert(press(RV_BUTTON_CENTER, 1) && open_rows == 2);
    v = rv_context_view(ctx);
    assert(v->flags & RV_VIEW_MENU && v->count == 2 && !v->focus);
    wheel(1);
    assert(rv_view_item(rv_context_view(ctx), 1, &item) == RV_OK &&
           !strcmp(item.label, "Browse"));
    assert(press(RV_BUTTON_MENU, 0) && !open_rows);
    assert(rv_context_view(ctx)->focus == 1); /* of the list again */
    assert(press(RV_BUTTON_CENTER, 1) && open_rows == 2);
    wheel(1);
    assert(press(RV_BUTTON_CENTER, 0) && menu_chosen == 1);
    /* A list above took the rows: the draw as it slides gets those it read. */
    rv_view_item(rv_context_view(ctx), 1, &item);
    list_result = RV_CONFLICT;
    v = rv_context_view(ctx);
    assert(v->count == 3 && rv_view_item(v, 1, &item) == RV_OK &&
           !strcmp(item.label, "b"));
    assert(rv_view_item(v, 2, &item) != RV_OK);
    list_result = RV_OK;
    assert(blocks == 1);
    page_view_idle();
    assert(blocks == 1);
    f.ctx.selection = NULL;
}

static void search(void)
{
    place = RV_PLACE_SEARCH;
    f.stock_screen = RES_Search_Main_Screen;
    f.selected = f.focus_key = 0;
    const struct rv_view *v = rv_context_view(ctx);
    assert(v->count == 3 && v->flags & RV_VIEW_LOADING);
    wheel(2);
    assert(press(RV_BUTTON_CENTER, 1) && held == 2 && result_chosen == ~0u);
    assert(press(RV_BUTTON_CENTER, 0) && result_chosen == 2);
    assert(rv_view_search(ctx, "x") == RV_OK && !rv_context_view(ctx)->focus);
}

int main(void)
{
    f.ctx.controller = &f;
    assert(!rv_context_view(ctx)); /* not open */
    rvx_top = &f;
    top = &f;
    assert(!rv_context_view(ctx)); /* in no place */
    home();
    albums();
    search();
    /* A place whose view has no items keeps its buttons. */
    place = RV_PLACE_RADIO;
    f.stock_screen = RES_Radio_Screen;
    assert(rv_context_view(ctx)->shape == RV_SHAPE_NONE && !press(RV_BUTTON_CENTER, 0));
    rvx_top = NULL;
    page_view_idle();
    assert(!blocks);
    return 0;
}
