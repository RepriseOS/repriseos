/* SPDX-License-Identifier: GPL-3.0-only */

/* The rows of Apple's menus and the indicators of Now Playing for an interface
 * that draws them itself (view.c, rv_indicator_get).
 *
 * The order is that of Apple's list: the rows of its table, each followed by the
 * rows of extensions placed after it. Nothing is copied. A read walks on from
 * the row before, and the frames that read redraw when a row changes. */

#include "apple.h"
#include "runtime/hooks/core_sites.h"
#include "rv_sites.h"

enum { LABEL_BYTES = 256, NOWHERE = 0xffffffffu };

/* The largest icon beside the shuffle icon. */
enum { ICON_WIDTH = 32, ICON_HEIGHT = 14 };

/* Where the last read of a menu ended. */
static struct {
    enum rv_menu menu;
    u32 index;                     /* of the row at this place */
    u32 apple;                     /* the row of Apple's table */
    const struct installed *guest; /* the extension's row after it, or NULL */
    uint8_t started;
} place;

/* Where the next read of the indicators goes on. */
static struct {
    Pkg *pkg;
    u32 number; /* of the package's next indicator */
    u32 index;  /* of the next one shown */
} next_indicator;

static uint8_t watching;

static const void *table_of(unsigned slot)
{
    u32 bytes;
    return rvx_bank ? osos_resource_get(rvx_bank, Resource_ITEM, rvx_menu_table(slot),
                                        &bytes)
                    : NULL;
}

static uint8_t *apple_row(u32 item)
{
    for (unsigned slot = 0; slot < MENU_SLOTS; slot++) {
        const void *items = table_of(slot);
        u32 bytes;
        const uint8_t *row =
            items ? core_block_with_word(items, MenuRow_id, item, &bytes) : NULL;
        if (row && bytes == MenuRow_bytes)
            return (uint8_t *)row;
    }
    return NULL;
}

static int follows(const struct installed *i, unsigned slot, u32 item)
{
    const struct menu_entry *e = i->entry;
    return !i->host && (e->menus & SLOT_BIT(slot)) &&
           (e->after ? e->after : rvx_menu_anchor(slot)) == item && rvx_entry_on(i);
}

/* All Photos and the albums work by their position in Apple's list. */
static int listed(const struct core_block *row)
{
    if (row->bytes != MenuRow_bytes || !row->data[MenuRow_visible])
        return 0;
    u32 item = core_word_at(row->data, MenuRow_id);
    return item != RES_PhotosMenu_AllPhotos_Item && item != RES_PhotosMenu_Album_Item;
}

/* Moves to the next row; 0 past the last. */
static int advance(const void *items, unsigned slot)
{
    struct core_block row;
    for (;;) {
        if (place.started) {
            if (!core_block_at(items, place.apple, &row))
                return 0;
            u32 item =
                row.bytes == MenuRow_bytes ? core_word_at(row.data, MenuRow_id) : 0;
            const struct installed *i = place.guest ? place.guest->next : rvx_installed;
            while (i && !follows(i, slot, item))
                i = i->next;
            place.guest = i;
            if (i)
                return 1;
            place.apple++;
        }
        place.started = 1;
        if (!core_block_at(items, place.apple, &row))
            return 0;
        if (listed(&row))
            return 1;
    }
}

static int find(const void *items, unsigned slot, enum rv_menu menu, u32 index)
{
    if (index == NOWHERE)
        return 0;
    if (!place.started || place.menu != menu || !index || index < place.index) {
        place.menu = menu;
        place.index = NOWHERE;
        place.apple = 0;
        place.guest = NULL;
        place.started = 0;
    }
    while (place.index != index) {
        if (!advance(items, slot)) {
            place.started = 0;
            return 0;
        }
        place.index++; /* NOWHERE + 1 is 0 */
    }
    return 1;
}

static void read_apple(const uint8_t *row, struct rv_menu_row *out)
{
    out->item = core_word_at(row, MenuRow_id);
    out->label = page_row_text(row, SourceDestination_Title);
    out->value = page_row_text(row, SourceDestination_InlineValue);
    out->kind = RV_ROW_KIND_STOCK;
    out->opens = core_word_at(row, MenuRow_style) == MenuRowStyle_Submenu;
}

static void read_guest(const struct installed *i, struct rv_menu_row *out)
{
    static char kept[LABEL_BYTES];
    const struct row *r = &i->entry->row;
    out->item = i->item;
    out->extension = i->pkg ? i->pkg->id : "reprise";
    out->id = r->id;
    out->kind = r->kind;
    out->opens = r->kind == RV_ROW_KIND_PUSH;
    u32 outer = rvx_enter(i->pkg);
    out->label = rvx_entry_label(i->entry, i->pkg);
    if (r->kind == RV_ROW_KIND_SETTING) {
        /* The value's callback may write the buffer the label is in. */
        rvx_copy_text(kept, sizeof kept, out->label ? out->label : "");
        out->label = kept;
        out->value = rvx_setting_label(i->pkg, r->key);
    }
    rvx_leave(outer);
}

void rows_changed(void)
{
    /* The place counted rows that are hidden now, or lacks new ones. */
    place.started = 0;
    struct frame *f = rvx_drawing ? NULL : rvx_shown();
    if (f && f->reads_rows && !f->covered && !f->leaving)
        rvx_canvas_redraw(f);
}

/* MenuItem_SetVisible: (item, visible). Most calls set what the row has. */
static u32 set_visible(u32 item, u32 visible, const void *next)
{
    /* The frames and the place belong to the UI task. */
    if (!rvx_on_ui_task()) {
        u32 result = rvx_next(next, item, visible, 0, 0, 0, 0);
        rvx_post_core(RVX_CORE_POST_ROWS, rows_changed);
        return result;
    }
    place.started = 0;
    const struct frame *f = rvx_shown();
    const uint8_t *row = f && f->reads_rows ? apple_row(item) : NULL;
    uint8_t before = row ? row[MenuRow_visible] : 0;
    u32 result = rvx_next(next, item, visible, 0, 0, 0, 0);
    if (row && row[MenuRow_visible] != before)
        rows_changed();
    return result;
}

static const struct rvx_hook visible_hook = {RV_SITE_MenuItem_SetVisible_branch,
                                             (u32)set_visible, INT16_MIN,
                                             RV_HOOK_MODE_FILTER, 0};

static void reads(const Pkg *p)
{
    for (struct frame *f = rvx_top; f; f = f->parent)
        if (f->screen->kind == RV_SCREEN_KIND_CANVAS && rvx_drawer(f) == p)
            f->reads_rows = 1;
}

static void watch(const Pkg *p)
{
    reads(p);
    if (!watching)
        watching = rvx_bind_core(&visible_hook) == OK;
}

u32 rows_count(const Pkg *p, enum rv_menu menu, u32 item, u32 *index)
{
    unsigned slot = MENU_SLOT(menu);
    const void *items = table_of(slot);
    u32 count = 0;
    watch(p);
    while (items && find(items, slot, menu, count)) {
        struct core_block row;
        u32 here = place.guest ? place.guest->item
                   : core_block_at(items, place.apple, &row)
                       ? core_word_at(row.data, MenuRow_id)
                       : 0;
        if (item && here == item)
            *index = count;
        count++;
    }
    return count;
}

const char *rows_title(enum rv_menu menu)
{
    static const struct {
        enum rv_menu menu;
        u32 item;
    } openers[] = {{RV_MENU_MUSIC, RES_MainMenu_Music_Item},
                   {RV_MENU_EXTRAS, RES_MainMenu_Extras_Item},
                   {RV_MENU_SETTINGS, RES_MainMenu_Settings_Item},
                   {RV_MENU_VIDEOS, RES_MainMenu_Videos_Item},
                   {RV_MENU_PHOTOS, RES_MainMenu_Photos_Item}};

    if (menu == RV_MENU_MAIN)
        return apple_title_of(page_main_menu());
    for (unsigned i = 0; i < sizeof openers / sizeof *openers; i++)
        if (openers[i].menu == menu) {
            const uint8_t *row = apple_row(openers[i].item);
            return row ? page_row_text(row, SourceDestination_Title) : NULL;
        }
    return NULL;
}

int rows_read(const Pkg *p, enum rv_menu menu, u32 index, struct rv_menu_row *out)
{
    unsigned slot = MENU_SLOT(menu);
    *out = (struct rv_menu_row){.size = sizeof *out};
    watch(p);
    const void *items = table_of(slot);
    struct core_block row;
    int found = items && find(items, slot, menu, index);
    if (found && place.guest)
        read_guest(place.guest, out);
    else if (found && core_block_at(items, place.apple, &row))
        read_apple(row.data, out);
    if (!out->label)
        out->label = "";
    if (!out->value)
        out->value = "";
    if (!out->extension)
        out->extension = "";
    return found ? RV_OK : RV_NOT_FOUND;
}

/* An action may push onto ctx->controller and set up the Main menu's fields,
 * so it gets that controller, as in Apple's Main and Music menus. The screens it
 * opens through the SDK go over the canvas. */
static int act(const struct installed *i)
{
    struct context ctx = {
        .self = i->pkg, .controller = rvx_top_controller(), .row = -1};
    struct context given = ctx;
    const struct frame *f = rvx_shown();
    int action = i->entry->row.kind == RV_ROW_KIND_ACTION;
    if (action) {
        given.controller = page_main_menu();
        if (!given.controller)
            return RV_NOT_FOUND;
        NATIVE_CALL(MainMediaMenu_InvalidateLibraryBrowserCache)(given.controller);
    }
    int slides = action && f && f->ctx.controller == ctx.controller &&
                 f->screen->kind == RV_SCREEN_KIND_CANVAS;
    u32 slide = slides ? rvx_slide_begin(1) : 0;
    const struct context *prior = rvx_origin;
    rvx_origin = &ctx;
    u32 outer = rvx_enter(i->pkg);
    int result = rvx_act(&given, &i->entry->row, i->entry->pane);
    rvx_leave(outer);
    rvx_origin = prior;
    rvx_slide_end(slide);
    return result;
}

int rows_select(u32 item)
{
    if (pages_busy() || rvx_locked())
        return RV_NOT_READY;
    for (const struct installed *i = rvx_installed; i; i = i->next)
        if (i->item == item) {
            if (i->host || !(i->entry->menus & MENU_TABLES) || !rvx_entry_on(i))
                return RV_NOT_FOUND;
            rvx_leave_game();
            return act(i);
        }
    const uint8_t *row = apple_row(item);
    if (!row || !row[MenuRow_visible])
        return RV_NOT_FOUND;
    return page_choose_stock(item);
}

/* The canvas of `p` that keeps the icons: the one that draws, else the newest. */
static struct frame *canvas_of(const Pkg *p)
{
    if (rvx_drawing && rvx_drawer(rvx_drawing) == p)
        return rvx_drawing;
    struct frame *f = rvx_top;
    while (f && (f->screen->kind != RV_SCREEN_KIND_CANVAS || rvx_drawer(f) != p))
        f = f->parent;
    return f;
}

/* The mask the stock Now Playing screen would show; NULL for any other picture. */
static const void *icon_of(Pkg *p, const struct rv_bitmap *bitmap, struct frame *f)
{
    const uint8_t *b =
        f ? rvx_cached_bitmap(p, &f->bitmaps, (const struct bitmap *)bitmap, NULL)
          : NULL;
    if (!b)
        return NULL;
    const int32_t *bounds = (const int32_t *)(b + BMap_bounds);
    return RV_FIELD(b, BMap_format, uint16_t) == BMapFormat_Mask8 &&
                   RV_FIELD(b, BMap_depth, uint16_t) == 8 && !bounds[0] && !bounds[1] &&
                   bounds[2] > 0 && bounds[2] <= ICON_HEIGHT && bounds[3] > 0 &&
                   bounds[3] <= ICON_WIDTH
               ? b
               : NULL;
}

static int read_indicator(Pkg *p, const struct rv_indicator *d, struct frame *f,
                          struct rv_indicator_info *out)
{
    struct context ctx = {.self = p, .row = -1};
    const struct rv_context *given = (const struct rv_context *)&ctx;
    u32 outer = rvx_enter(p);
    int available = rvx_plays(d->kinds) && (!d->available || d->available(given));
    const char *text = available && d->text ? d->text(given) : NULL;
    rvx_leave(outer);
    if (!available)
        return 0;
    out->text = text ? text : "";
    out->icon = d->icon ? icon_of(p, d->icon, f) : NULL;
    out->extension = p->id;
    return *out->text || out->icon;
}

int rv_indicator_get(rv_extension_handle self, uint32_t index,
                     struct rv_indicator_info *out)
{
    if (!self || !out || out->size < sizeof *out)
        return RV_BAD_ARGUMENT;
    u32 size = out->size;
    struct frame *f = canvas_of((Pkg *)self);
    reads((Pkg *)self);
    if (!index || index != next_indicator.index) {
        next_indicator.pkg = rvx_packages;
        next_indicator.number = next_indicator.index = 0;
    }
    while (next_indicator.pkg) {
        Pkg *p = next_indicator.pkg;
        const struct rvx_descriptor *d =
            p->state == 2 && !p->modules[0].loading ? p->modules[0].desc : NULL;
        if (!d || next_indicator.number >= d->indicator_count) {
            next_indicator.pkg = p->next;
            next_indicator.number = 0;
            continue;
        }
        const struct rv_indicator *list = (const struct rv_indicator *)d->indicators;
        *out = (struct rv_indicator_info){.size = size};
        if (read_indicator(p, list + next_indicator.number++, f, out) &&
            next_indicator.index++ == index)
            return RV_OK;
    }
    *out = (struct rv_indicator_info){.size = size, .text = "", .extension = ""};
    next_indicator.index = NOWHERE;
    return RV_NOT_FOUND;
}

int rows_idle(void)
{
    return !watching;
}
