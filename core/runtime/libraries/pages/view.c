/* SPDX-License-Identifier: GPL-3.0-only */

/* The view: what a canvas in place of one of the iPod's screens shows, one way for every
 * screen (rv_context_view, rv_view_item, rv_view_act), and what the wheel, Select, a held
 * Select and Menu do there when the canvas leaves them.
 *
 * A view copies nothing. An item is read as it is asked for: a row of a menu from rows.c,
 * a row of a media list from the library medialist, a result from search.c. The key of a
 * menu's row is its number, which lasts until the restart. The other lists know only
 * positions, so their key holds the position and a check of the label (LISTED). */

#include "apple.h"
#include "runtime/ui/menus.h"

enum {
    KEPT = 10,         /* the rows of one canvas, at least a screen of them */
    KEPT_BYTES = 96,   /* of each of the two texts */
    CANVASES = 2,      /* one opens over the other, and both draw */
    LISTED = 1u << 31, /* a key that is no number of a menu's row */
    POSITION = (1u << 20) - 1,
};

_Static_assert(!(RES_MainMenu_Music_Item & LISTED), "a menu's row has another key");

struct view {
    struct rv_view view; /* first: the canvas holds this address */
    struct frame *frame;
    const char *title;
};
static struct view own, other; /* of rv_context_view, and of rv_view_of */

/* A canvas that slides out draws once more, when another list has taken the rows. */
static struct kept {
    const struct frame *frame;
    const void *controller; /* a later frame can have the same address */
    u32 count;

    struct {
        struct rv_item item; /* without its texts */
        u32 index;
        char label[KEPT_BYTES], subtitle[KEPT_BYTES];
    } rows[KEPT];
} *kept;

static uint8_t kept_last;

static u32 menu_focus;                   /* of the menu that is open */
static const struct frame *center_frame; /* the canvas that saw the press of Select */

/* Which menu a place is, RV_MENU_NONE for another screen. */
static enum rv_menu menu_of(u32 place)
{
    switch (place) {
    case RV_PLACE_HOME:
        return RV_MENU_MAIN;
    case RV_PLACE_MUSIC:
        return RV_MENU_MUSIC;
    case RV_PLACE_EXTRAS:
        return RV_MENU_EXTRAS;
    case RV_PLACE_SETTINGS:
        return RV_MENU_SETTINGS;
    case RV_PLACE_VIDEOS:
        return RV_MENU_VIDEOS;
    case RV_PLACE_PHOTOS:
        return RV_MENU_PHOTOS;
    default:
        return RV_MENU_NONE;
    }
}

/* The canvas whose callback got `ctx`, NULL for any other. */
static struct frame *canvas_in(const struct rv_context *ctx)
{
    struct frame *const lists[] = {rvx_top, rvx_closing};
    for (unsigned l = 0; l < 2; l++)
        for (struct frame *f = lists[l]; f; f = f->parent)
            if ((const void *)&f->ctx == ctx)
                return f->screen->kind == RV_SCREEN_KIND_CANVAS && !f->page ? f : NULL;
    return NULL;
}

static int in_front(const struct frame *f)
{
    return !f->covered && !f->leaving && !f->ctx.leaving &&
           f->ctx.controller == rvx_top_controller();
}

static const struct rvx_media_list_calls *lists(void)
{
    return rvx_media_list_library();
}

/* The rows of the menu that is open over `f`, 0 for none. */
static u32 menu_rows(const struct frame *f)
{
    return lists() ? lists()->menu_rows(f) : 0;
}

static struct kept *kept_of(const struct frame *f)
{
    for (unsigned i = 0; kept && i < CANVASES; i++)
        if (kept[i].frame == f && kept[i].controller == f->stock_controller)
            return &kept[i];
    return NULL;
}

/* The room for the rows of `f`: its own, else that of the canvas before the last. */
static struct kept *keep(const struct frame *f)
{
    struct kept *k = kept_of(f);
    if (k)
        return k;
    if (!kept) {
        kept = osos_import_alloc(CANVASES * sizeof *kept);
        if (!kept)
            return NULL;
        rvx_count_alloc(NULL, CANVASES * sizeof *kept);
        __builtin_memset(kept, 0, CANVASES * sizeof *kept);
    }
    kept_last = !kept_last;
    k = &kept[kept_last];
    __builtin_memset(k, 0, sizeof *k);
    k->frame = f;
    k->controller = f->stock_controller;
    for (unsigned i = 0; i < KEPT; i++)
        k->rows[i].index = POSITION;
    return k;
}

void page_view_idle(void)
{
    for (unsigned i = 0; kept && i < CANVASES; i++)
        for (struct frame *f = i ? rvx_closing : rvx_top; f; f = f->parent)
            if (kept_of(f))
                return;
    if (!kept)
        return;
    rvx_count_free(NULL, CANVASES * sizeof *kept);
    osos_import_free(kept);
    kept = NULL;
}

/* Reading. */

static u32 listed_key(const char *label, u32 index)
{
    return LISTED | (rvx_hash(label) & 0x7ff) << 20 | index;
}

static void set_texts(struct rv_item *out, const char *label, const char *subtitle,
                      const char *value)
{
    rvx_copy_text(out->label, sizeof out->label, label ? label : "");
    rvx_copy_text(out->subtitle, sizeof out->subtitle, subtitle ? subtitle : "");
    rvx_copy_text(out->value, sizeof out->value, value ? value : "");
}

static void from_menu(const struct rv_menu_row *row, struct rv_item *out)
{
    set_texts(out, row->label, NULL, row->value);
    out->key = row->item;
    out->kind = RV_ITEM_KIND_ROW;
    out->opens = row->opens;
    out->owner = *row->extension ? row->extension : "system";
    out->id = row->id;
}

static int read_menu(struct frame *f, u32 index, struct rv_item *out)
{
    struct rv_menu_row row = {.size = sizeof row};
    int result = lists()->menu_row((rv_extension_handle)f->ctx.self, index, &row);
    if (result != RV_OK)
        return result;
    from_menu(&row, out);
    out->key = listed_key(out->label, index);
    return RV_OK;
}

static int read_list(struct frame *f, u32 index, struct rv_item *out)
{
    static const uint8_t kinds[] = {
        [RV_MEDIA_ROW_KIND_ITEM] = RV_ITEM_KIND_MEDIA,
        [RV_MEDIA_ROW_KIND_GROUP] = RV_ITEM_KIND_GROUP,
        [RV_MEDIA_ROW_KIND_PLAYLIST] = RV_ITEM_KIND_PLAYLIST,
        [RV_MEDIA_ROW_KIND_FOLDER] = RV_ITEM_KIND_FOLDER,
        [RV_MEDIA_ROW_KIND_ALL] = RV_ITEM_KIND_ALL,
        [RV_MEDIA_ROW_KIND_GENIUS] = RV_ITEM_KIND_PLAYLIST,
        [RV_MEDIA_ROW_KIND_ACTION] = RV_ITEM_KIND_ACTION,
        [RV_MEDIA_ROW_KIND_CHAPTER] = RV_ITEM_KIND_CHAPTER,
    };
    struct rv_media_row row = {.size = sizeof row};
    int result = lists()->row(f->ctx.selection, index, &row);
    if (result != RV_OK)
        return result;
    set_texts(out, row.title, row.subtitle, NULL);
    out->kind = kinds[row.kind];
    out->opens = out->kind != RV_ITEM_KIND_MEDIA && out->kind != RV_ITEM_KIND_ACTION &&
                 out->kind != RV_ITEM_KIND_CHAPTER;
    out->count = row.items;
    out->artwork = row.artwork;
    out->unplayed = row.unplayed;
    out->video = row.video;
    return RV_OK;
}

static int read_result(u32 index, struct rv_item *out)
{
    struct search_row row;
    int result = search_row(index, &row);
    if (result != RV_OK)
        return result;
    set_texts(out, row.title, row.subtitle, NULL);
    out->kind = row.song ? RV_ITEM_KIND_MEDIA : RV_ITEM_KIND_GROUP;
    out->opens = !row.song;
    return RV_OK;
}

/* A row of a media list or of Search, which a list above can hold: then as it was read
 * last. */
static int read_listed(struct frame *f, u32 index, struct rv_item *out)
{
    int result = f->ctx.selection && lists()                 ? read_list(f, index, out)
                 : f->stock_screen == RES_Search_Main_Screen ? read_result(index, out)
                                                             : RV_NOT_FOUND;
    if (result == RV_NOT_FOUND)
        return result;
    struct kept *k = result == RV_OK ? keep(f) : kept_of(f);
    unsigned slot = index % KEPT;
    if (result == RV_OK) {
        out->key = listed_key(out->label, index);
        if (k) {
            __builtin_memcpy(&k->rows[slot].item, out,
                             __builtin_offsetof(struct rv_item, label));
            rvx_copy_text(k->rows[slot].label, KEPT_BYTES, out->label);
            rvx_copy_text(k->rows[slot].subtitle, KEPT_BYTES, out->subtitle);
            k->rows[slot].index = index;
        }
        return RV_OK;
    }
    if (!k || k->rows[slot].index != index)
        return result;
    __builtin_memcpy(out, &k->rows[slot].item,
                     __builtin_offsetof(struct rv_item, label));
    set_texts(out, k->rows[slot].label, k->rows[slot].subtitle, NULL);
    return RV_OK;
}

static int read_item(const struct view *v, u32 index, struct rv_item *out)
{
    *out = (struct rv_item){.owner = "system"};
    if (v->view.flags & RV_VIEW_MENU)
        return read_menu(v->frame, index, out);
    enum rv_menu menu = menu_of(v->view.place);
    if (!menu)
        return read_listed(v->frame, index, out);
    struct rv_menu_row row = {.size = sizeof row};
    int result = rows_read(v->frame->ctx.self, menu, index, &row);
    if (result == RV_OK)
        from_menu(&row, out);
    return result;
}

int(rv_view_item)(const struct rv_view *view, uint32_t index, struct rv_item *item,
                  uint32_t bytes)
{
    const struct view *v = (const struct view *)view;
    if ((v != &own && v != &other) || !v->frame || !item || bytes < sizeof *item)
        return RV_BAD_ARGUMENT;
    return index < view->count ? read_item(v, index, item) : RV_NOT_FOUND;
}

const char *rv_view_text(const struct rv_view *view, enum rv_view_text part)
{
    const struct view *v = (const struct view *)view;
    if ((v != &own && v != &other) || !v->frame || part != RV_VIEW_TITLE)
        return "";
    const char *text = v->title;
    enum rv_menu menu = menu_of(view->place);
    if (!text)
        text = v == &other
                   ? rows_title(menu)
                   : apple_title_of(menu == RV_MENU_MAIN ? page_main_menu()
                                                         : v->frame->stock_controller);
    return text ? text : "";
}

/* The number of rows of a media list or of Search. */
static u32 count_listed(struct view *v)
{
    struct frame *f = v->frame;
    u32 count = 0;
    int result = RV_NOT_FOUND, searching = 0;
    if (f->ctx.selection && lists()) {
        struct rv_media_list_info info = {.size = sizeof info};
        result = lists()->info(f->ctx.selection, &info);
        count = info.count;
        v->title = result == RV_OK ? info.title : "";
    } else if (f->stock_screen == RES_Search_Main_Screen) {
        result = search_get(&count, &searching);
    }
    struct kept *k = result == RV_OK ? keep(f) : kept_of(f);
    if (result != RV_OK)
        return k ? k->count : 0;
    if (k)
        k->count = count;
    v->view.flags |= searching ? RV_VIEW_LOADING : 0;
    return count;
}

static void look(struct view *v, struct frame *f)
{
    u32 place = page_place_of(f), rows = menu_rows(f);
    enum rv_menu menu = menu_of(place);
    *v = (struct view){
        .view = {.size = sizeof v->view,
                 .place = (uint8_t)place,
                 .shape = menu || f->ctx.selection || place == RV_PLACE_SEARCH
                              ? RV_SHAPE_LIST
                              : RV_SHAPE_NONE},
        .frame = f,
    };
    if (rows) {
        v->view.flags = RV_VIEW_MENU;
        v->view.count = rows;
        v->view.focus = menu_focus < rows ? menu_focus : rows - 1;
    } else {
        v->view.focus = f->selected;
        v->view.count =
            menu ? rows_count(f->ctx.self, menu, f->focus_key, &v->view.focus)
                 : count_listed(v);
        if (v->view.focus >= v->view.count)
            v->view.focus = v->view.count ? v->view.count - 1 : 0;
        f->selected = v->view.focus;
    }
    struct rv_item item;
    if (v->view.count && read_item(v, v->view.focus, &item) == RV_OK)
        v->view.focus_key = item.key;
    if (!rows)
        f->focus_key = v->view.focus_key;
}

const struct rv_view *rv_context_view(const struct rv_context *ctx)
{
    struct frame *f = canvas_in(ctx);
    if (!f || !f->stock_screen)
        return NULL;
    look(&own, f);
    return &own.view;
}

int rv_view_of(const struct rv_context *ctx, enum rv_place place,
               const struct rv_view **view)
{
    struct frame *f = canvas_in(ctx);
    if (!view)
        return RV_BAD_ARGUMENT;
    *view = NULL;
    if (!f)
        return RV_BAD_CONTEXT;
    enum rv_menu menu = menu_of(place);
    if (!menu)
        return RV_UNSUPPORTED;
    other = (struct view){.view = {.size = sizeof other.view,
                                   .place = (uint8_t)place,
                                   .shape = RV_SHAPE_LIST},
                          .frame = f};
    other.view.count = rows_count(f->ctx.self, menu, 0, &other.view.focus);
    *view = &other.view;
    return RV_OK;
}

/* Acting. */

/* The canvas of `ctx` when it can act now, for RV_OK. */
static int acting(const struct rv_context *ctx, struct frame **f)
{
    *f = canvas_in(ctx);
    if (!*f || rvx_drawing)
        return RV_BAD_CONTEXT;
    return in_front(*f) ? RV_OK : RV_NOT_READY;
}

/* The position of an item of the view as it is now. */
static int find(const struct view *v, u32 key, u32 *index)
{
    struct rv_item item;
    if (key & LISTED) {
        *index = key & POSITION;
        if (*index >= v->view.count || read_item(v, *index, &item) != RV_OK ||
            item.key != key)
            return RV_STALE;
        return RV_OK;
    }
    if (v->view.flags & RV_VIEW_MENU || !menu_of(v->view.place))
        return RV_NOT_FOUND;
    *index = POSITION;
    rows_count(v->frame->ctx.self, menu_of(v->view.place), key, index);
    return *index == POSITION ? RV_NOT_FOUND : RV_OK;
}

int rv_view_act(const struct rv_context *ctx, uint32_t key)
{
    struct frame *f;
    u32 index;
    int result = acting(ctx, &f);
    if (result != RV_OK)
        return result;
    rv_extension_handle self = (rv_extension_handle)f->ctx.self;
    /* A row of any menu, also of one rv_view_of showed. */
    if (!(key & LISTED))
        return rows_select(key);
    look(&own, f);
    result = find(&own, key, &index);
    if (result != RV_OK)
        return result;
    if (own.view.flags & RV_VIEW_MENU) {
        result = lists()->menu_select(self, index);
        if (rvx_frame_of(f->ctx.controller) == f && !f->covered)
            rvx_canvas_redraw(f);
        return result;
    }
    return f->ctx.selection ? lists()->select(self, f->ctx.selection, index)
                            : search_select(index);
}

int rv_view_select(const struct rv_context *ctx, uint32_t key)
{
    struct frame *f;
    u32 index;
    int result = acting(ctx, &f);
    if (result != RV_OK)
        return result;
    look(&own, f);
    result = find(&own, key, &index);
    if (result != RV_OK)
        return result;
    if (own.view.flags & RV_VIEW_MENU) {
        menu_focus = index;
    } else {
        f->selected = index;
        f->focus_key = key;
    }
    rvx_canvas_redraw(f);
    return RV_OK;
}

int rv_view_menu(const struct rv_context *ctx, uint32_t key)
{
    struct frame *f;
    u32 index = 0;
    int result = acting(ctx, &f);
    if (result != RV_OK)
        return result;
    rv_extension_handle self = (rv_extension_handle)f->ctx.self;
    if (menu_rows(f)) {
        lists()->menu_close();
        rvx_canvas_redraw(f);
        if (!key)
            return RV_OK;
    }
    if (page_place_of(f) == RV_PLACE_NOW_PLAYING) {
        if (!rvx_media_list_need(f->ctx.self))
            return RV_NO_MEMORY;
        result = lists()->menu_prepare(self, NULL, RV_MEDIA_MENU_PLAYING);
    } else {
        look(&own, f);
        result = find(&own, key, &index);
        if (result != RV_OK)
            return result;
        if (!f->ctx.selection)
            return f->stock_screen == RES_Search_Main_Screen ? search_hold(index)
                                                             : RV_NOT_FOUND;
        result = lists()->menu_prepare(self, f->ctx.selection, index);
    }
    menu_focus = 0;
    if (result == RV_OK)
        rvx_canvas_redraw(f);
    return result;
}

int rv_view_search(const struct rv_context *ctx, const char *text)
{
    struct frame *f;
    if (!text)
        return RV_BAD_ARGUMENT;
    int result = acting(ctx, &f);
    if (result != RV_OK)
        return result;
    if (f->stock_screen != RES_Search_Main_Screen)
        return RV_NOT_FOUND;
    result = search_set(text);
    if (result == RV_OK)
        f->selected = f->focus_key = 0;
    return result;
}

/* Input. */

static void turn(struct frame *f, int steps)
{
    const struct rv_view *v = &own.view;
    int32_t to = (int32_t)v->focus + steps, last = (int32_t)v->count - 1;
    to = to > last ? last : to;
    to = to < 0 ? 0 : to;
    if ((u32)to == v->focus)
        return;
    if (v->flags & RV_VIEW_MENU) {
        menu_focus = (u32)to;
    } else {
        f->selected = (u32)to;
        f->focus_key = 0; /* the row there gives its own */
    }
    ((void (*)(void))ADDR_Clicker_PlayClick)();
    rvx_canvas_redraw(f);
}

int page_view_input(struct frame *f, const struct input *in)
{
    int wheel = in->kind == RV_INPUT_KIND_WHEEL;
    if (!wheel && in->button != RV_BUTTON_CENTER && in->button != RV_BUTTON_MENU)
        return 0;
    const struct rv_context *ctx = (const struct rv_context *)&f->ctx;
    look(&own, f);
    int menu = (own.view.flags & RV_VIEW_MENU) != 0;
    if (!menu && own.view.shape != RV_SHAPE_LIST)
        return 0;
    if (wheel) {
        turn(f, in->delta);
        return 1;
    }
    if (in->button == RV_BUTTON_MENU) {
        if (!menu || in->kind == RV_INPUT_KIND_LONG_PRESS)
            return 0;
        if (in->kind == RV_INPUT_KIND_RELEASE)
            rv_view_menu(ctx, 0);
        return 1;
    }
    int press = center_frame == f, held = in->kind == RV_INPUT_KIND_LONG_PRESS;
    center_frame = in->kind == RV_INPUT_KIND_PRESS ? f : NULL;
    /* No release follows a long press. */
    if (press && own.view.count) {
        if (held && !menu)
            rv_view_menu(ctx, own.view.focus_key);
        else if (held || in->kind == RV_INPUT_KIND_RELEASE)
            rv_view_act(ctx, own.view.focus_key);
    }
    return 1;
}
