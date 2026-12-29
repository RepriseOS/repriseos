/* SPDX-License-Identifier: GPL-3.0-only */
#include "native_ui.h"
#include "runtime/ui/pages.h"
#include "resident/string_equal.h"
#include "resident/patch.h"

static struct core_screen *layouts;
/* A bit of `built`: the long-press menu's labels predate a language switch. */
#define STALE_LABELS 4u

/* Stores the long-press menu labels of built layout `s` again when a language
 * switch left them stale; `d` is its declaration. */
static void relabel(struct core_screen *s, const struct screen *d)
{
    if (!(s->built & STALE_LABELS))
        return;
    s->built &= ~STALE_LABELS;
    if (!d->context_count || !core_lists_kind(d->kind))
        return;
    /* The menu's ids follow the declaration, as while building. */
    s->declaration = d;
    core_screen_menu_labels(s, d);
    s->declaration = NULL;
}

/* The open screens follow at once; a closed one on its next push, since its
 * declaration may be in a module that unloaded. */
void rvx_screens_relabel(void)
{
    for (struct core_screen *s = layouts; s; s = s->next)
        if (s->built)
            s->built |= STALE_LABELS;
    for (struct frame *f = rvx_top; f; f = f->parent)
        if (f->native)
            relabel(f->native, f->screen);
}

static void notify(u32 id)
{
    void *model = NATIVE_CALL(SettingsModel_GetInstance)();
    if (model)
        osos_model_notify(model, OSOS_NOTIFY_ALL, id);
}

void rvx_native_notify(u32 id)
{
    notify(id);
}

const struct core_screen *rvx_native_table_screen(u32 table)
{
    for (const struct core_screen *s = layouts; s; s = s->next)
        if (s->id + 3 == table)
            return s;
    return NULL;
}

const struct core_screen *rvx_native_find(const Pkg *owner, const struct screen *d)
{
    for (const struct core_screen *s = layouts; s; s = s->next)
        if (s->owner == owner && s->kind == d->kind && d->id &&
            reprise_string_equal(s->name, d->id))
            return s;
    return NULL;
}

const struct core_screen *rvx_native_screen_of(u32 screen, int *split)
{
    for (const struct core_screen *s = layouts; s; s = s->next)
        for (*split = 0; core_lists_kind(s->kind) && *split < 2; (*split)++)
            if (core_lists_screen_id(s, *split) == screen)
                return s;
    return NULL;
}

int rvx_prepare_native(struct frame *f, u32 *screen_id, u32 *layout_id)
{
    const struct screen *d = f->screen;
    const char *name = d->id ? d->id : "";
    int list = core_lists_kind(d->kind);
    int split = list && f->split;
    /* A generated setting screen shows its opener's picture in the split
     * layout. It keeps one split layout with the pane's icon views and one
     * without, so a push never rebuilds a layout a copy sliding out shows. */
    u32 key = d->id ? 0 : d->choice.key | (split && d->bitmap ? 1u << 16 : 0);
    struct core_screen *s;
    for (s = layouts; s; s = s->next)
        if (s->owner == rvx_drawer(f) && s->kind == d->kind && s->key == key &&
            reprise_string_equal(name, s->name))
            break;
    if (!s) {
        unsigned length = 0;
        while (name[length])
            length++;
        s = osos_import_alloc(sizeof(*s) + length + 1);
        if (!s)
            return 0;
        rvx_count_alloc(rvx_drawer(f), sizeof(*s) + length + 1);
        for (unsigned i = 0; i <= length; i++)
            s->name[i] = name[i];
        s->owner = rvx_drawer(f);
        s->key = key;
        s->kind = d->kind;
        s->ids = core_clone_ids(d);
        s->id = core_resource_take(s->ids);
        if (!s->id) {
            rvx_count_free(rvx_drawer(f), sizeof(*s) + length + 1);
            osos_import_free(s);
            return 0;
        }
        s->next = layouts;
        layouts = s;
    }
    unsigned variant = 1u << split;
    if (!(s->built & variant)) {
        s->declaration = d;
        int ok = list                                 ? core_clone_list(s, split)
                 : d->kind == RV_SCREEN_KIND_TEXT     ? core_clone_text(s)
                 : d->kind == RV_SCREEN_KIND_DIALOG   ? core_clone_dialog(s)
                 : d->kind == RV_SCREEN_KIND_STATUS ||
                   d->kind == RV_SCREEN_KIND_PROGRESS ? core_clone_progress(s)
                 : d->kind == RV_SCREEN_KIND_STOCK    ? core_clone_stock(s)
                 : d->kind == RV_SCREEN_KIND_CANVAS   ? core_clone_canvas(s)
                                                      : core_clone_slider(s);
        s->declaration = NULL;
        if (!ok)
            return 0;
        s->built |= variant;
    }
    relabel(s, d);
    f->native = s;
    /* The rows the list shows decide where its highlight starts. */
    struct context ctx = f->ctx;
    ctx.controller = ctx.list = NULL;
    ctx.row = -1;
    core_lists_ask_available(s, d, &ctx);
    *screen_id = split ? core_lists_screen_id(s, 1) : s->id;
    *layout_id = list ? core_lists_initial_layout(s, d, split) : *screen_id + 1;
    return 1;
}

static int owns(const struct frame *f, u32 id)
{
    return f->native && !f->released && id - f->native->id < f->native->ids;
}

/* Drawn pages share their layouts. One belongs to its uncovered page, then to
 * the page that slides out: of several popped at once the one that was on top.
 * A covered page has it while the screen over it slides in. */
struct frame *rvx_owner_of(u32 id)
{
    struct frame *under = NULL, *out = NULL;
    if ((id >> 24) != 0x71)
        return NULL;
    for (struct frame *f = rvx_top; f; f = f->parent)
        if (owns(f, id)) {
            if (!f->page || !f->covered)
                return f;
            if (!under)
                under = f;
        }
    /* A popped screen's views read it once more as it slides out. */
    for (struct frame *f = rvx_closing; f; f = f->parent)
        if (owns(f, id) && (!out || f->pass == out->pass))
            out = f;
    return out ? out : under;
}

static u32 choice_count(const struct screen *d)
{
    return d->kind == RV_SCREEN_KIND_MULTI_CHOICE && d->choice.count > 32
               ? 32
               : d->choice.count;
}

/* The setting of a choice or multi-choice screen when its `available` may
 * hide choices, else NULL. */
static const struct rvx_setting *hiding(const struct frame *f)
{
    const struct rvx_setting *s =
        f->ctx.self ? rvx_declaration(f->ctx.self, rvx_page_of(f)->choice.key) : NULL;
    return s && s->available ? s : NULL;
}

/* Walks the choices the setting shows: returns the choice of row `row`, the
 * choice count for none, and puts the row of choice `index` in *index_row,
 * -1 when hidden, the number of rows for an index past the choices. */
static u32 walk(const struct frame *f, u32 row, u32 index, int32_t *index_row)
{
    const struct rvx_setting *s = hiding(f);
    u32 count = choice_count(rvx_page_of(f)), choice = count, rows = 0;
    *index_row = -1;
    for (u32 i = 0; i < count; i++)
        if (rvx_value_shown(f->ctx.self, s, i)) {
            if (i == index)
                *index_row = (int32_t)rows;
            if (rows++ == row)
                choice = i;
        }
    if (index >= count)
        *index_row = (int32_t)rows;
    return choice;
}

u32 rvx_choice_of_row(const struct frame *f, u32 row)
{
    int32_t unused;
    return hiding(f) ? walk(f, row, UINT32_MAX, &unused) : row;
}

int32_t rvx_row_of_choice(const struct frame *f, int32_t value)
{
    int32_t row = value;
    if (value >= 0 && (u32)value < choice_count(rvx_page_of(f)) && hiding(f))
        walk(f, UINT32_MAX, (u32)value, &row);
    return row;
}

/* The setting's label or caption as it is now. */
const char *rvx_choice_text(const struct frame *f, u32 index, int caption)
{
    const struct screen *d = rvx_page_of(f);
    const struct rvx_setting *s =
        f->ctx.self ? rvx_declaration(f->ctx.self, d->choice.key) : NULL;
    if (d->kind == RV_SCREEN_KIND_SLIDER) {
        if (index >= rvx_positions(s))
            return "";
        /* The value itself can lie between two steps. */
        int32_t value = index == rvx_shown_position(f->ctx.self, s)
                            ? rvx_shown_value(f->ctx.self, s->key)
                            : rvx_position_value(s, index);
        return rvx_value_text(f->ctx.self, s, value, caption);
    }
    if (s && index < s->label_count)
        return rvx_value_text(f->ctx.self, s, (int32_t)index, caption);
    return rvx_text(f->ctx.self, d->choice.labels[index]);
}

u32 rvx_row_count(struct frame *f)
{
    const struct screen *d = rvx_page_of(f);
    if (f->page && d->kind == RV_SCREEN_KIND_LIST)
        return rvx_pages_library()->count(f);
    switch (d->kind) {
    case RV_SCREEN_KIND_LIST:
        return d->list.count - core_lists_hidden(f->native, d);
    case RV_SCREEN_KIND_DYNAMIC_LIST:
        return d->dynamic.count ? d->dynamic.count(&f->ctx) : 0;
    case RV_SCREEN_KIND_MULTI_CHOICE:
    case RV_SCREEN_KIND_CHOICE: {
        /* A choice the setting's `available` hides has no row. */
        int32_t rows = (int32_t)choice_count(d);
        if (hiding(f))
            walk(f, UINT32_MAX, UINT32_MAX, &rows);
        return (u32)rows;
    }
    default:
        return 0;
    }
}

/* A row's text: what `text` returns, else its label. */
static const char *row_label(const struct row *row, struct frame *f)
{
    struct context own = rvx_row_context(&f->ctx, row);
    const char *text = row->text ? row->text(&own) : NULL;
    return text ? text : rvx_text(f->ctx.self, row->label);
}

/* A text of the screen as it shows now: `now`'s answer when it gives one, else
 * the text of `id`. For a declaration's id and _text pair. */
static const char *screen_text(struct frame *f, uint16_t id,
                               const char *(*now)(const struct context *))
{
    const char *text = now ? now(&f->ctx) : NULL;
    return text ? text : rvx_text(f->ctx.self, id);
}

/* A dialog's texts from its message source on (native_clones.c): the message,
 * the detail, then past the buttons' source one label per button. */
static const char *dialog_text(struct frame *f, u32 index)
{
    const struct screen *d = f->screen;
    if (index == 0)
        return screen_text(f, d->dialog.message, d->dialog.message_text);
    if (index == 1)
        return screen_text(f, d->dialog.detail, d->dialog.detail_text);
    return index >= 3 && index - 3 < d->dialog.count
               ? rvx_text(f->ctx.self, d->dialog.buttons[index - 3])
               : NULL;
}

const char *rvx_paragraph_text(struct frame *f, u32 index)
{
    const struct screen *d = rvx_page_of(f);
    const char *text = d->text.line_text ? d->text.line_text(&f->ctx, index) : NULL;
    return text ? text : rvx_text(f->ctx.self, d->text.lines[index]);
}

void rvx_native_build_glyphs(struct frame *f)
{
    void *set = rvx_text_glyphs();
    if (!set)
        return;
    for (u32 i = 0; i < rvx_page_of(f)->text.count; i++) {
        const char *text = rvx_paragraph_text(f, i);
        if (text)
            NATIVE_CALL(BitSet_AddUtf8)(set, text);
    }
    rvx_build_text_glyphs();
}

const void *rvx_status_icon(struct frame *f)
{
    const struct screen *d = rvx_page_of(f);
    u32 bytes = 0;
    const u32 *image = d->bitmap ? rvx_frame_bitmap(f, d->bitmap, &bytes) : NULL;
    /* A colour bitmap of at most 128 by 128 takes the Connected icon's
     * place; a mask takes the stock icon's. */
    u32 format = image && bytes > 28 ? image[0] & ~BMapFormat_ByteSwapped : 0;
    if ((format == BMapFormat_RGB565 || format == BMapFormat_BGRA8888 ||
         format == BMapFormat_Indexed8 || format == BMapFormat_Indexed16) &&
        image[4] <= 128 && image[5] <= 128)
        return image;
    return d->status.stock_icon ? (const void *)osos_ui_bitmap(d->status.stock_icon)
                                : NULL;
}

int rvx_native_property(u32 type, u32 id, uintptr_t *out)
{
    struct frame *f = rvx_owner_of(id);
    if (!f)
        return 0;
    const struct screen *d = f->screen;
    const struct core_screen *s = f->native;
    u32 rows = CORE_SCREEN_ROWS(s), index = (id - rows) / 2;
    const char *text = "";
    if (id == s->id + 2 && type == Property_String)
        text = screen_text(f, rvx_page_of(f)->title, rvx_page_of(f)->title_text);
    else if (d->kind == RV_SCREEN_KIND_TEXT && type == Property_String &&
             id - rows < d->text.count)
        text = rvx_paragraph_text(f, id - rows);
    else if (d->kind == RV_SCREEN_KIND_DIALOG && type == Property_String &&
             id - rows < 3u + d->dialog.count)
        text = dialog_text(f, id - rows);
    else if (d->kind == RV_SCREEN_KIND_STATUS && id == s->id + CORE_STATUS_ICON &&
             type == Property_Bitmap) {
        const void *icon = rvx_status_icon(f);
        *out = (uintptr_t)(icon ? icon : rvx_clear_bitmap);
        return 1;
    } else if ((d->kind == RV_SCREEN_KIND_PROGRESS || d->kind == RV_SCREEN_KIND_STATUS)
               && id - rows < 3) {
        if (id == rows + 2 && type == Property_Control && d->progress.bar) {
            u32 value = 0, maximum = 0;
            d->progress.bar(&f->ctx, &value, &maximum);
            f->range[ControlRange_value / 4] =
                (int32_t)(value < maximum ? value : maximum);
            f->range[ControlRange_minimum / 4] = 0;
            f->range[ControlRange_maximum / 4] = (int32_t)maximum;
            *out = (uintptr_t)f->range;
            return 1;
        }
        if (id == rows + 2 || type != Property_String)
            return 0;
        text = id == rows ? screen_text(f, d->progress.message, d->progress.message_text)
                          : screen_text(f, d->progress.detail, d->progress.detail_text);
    } else if (d->kind == RV_SCREEN_KIND_SLIDER && id - rows < 2) {
        const struct rvx_setting *s = rvx_declaration(f->ctx.self, d->choice.key);
        u32 count = rvx_positions(s), value = rvx_shown_position(f->ctx.self, s);
        if (id == rows && type == Property_Control) {
            f->range[0] = value;
            f->range[1] = 0;
            f->range[2] = count > 1 ? count - 1 : 1;
            *out = (uintptr_t)f->range;
            return 1;
        }
        if (id != rows + 1 || type != Property_String)
            return 0;
        text = rvx_choice_text(f, value, 0);
    } else if (d->kind == RV_SCREEN_KIND_LIST && index < d->list.count) {
        const struct row *row = d->list.rows + index;
        if (type == Property_Count) {
            *out = 1;
            return 1;
        }
        if (type != Property_String)
            return 0;
        text = (id - rows) % 2 ? (row->kind == RV_ROW_KIND_SETTING
                                      ? rvx_setting_label(f->ctx.self, row->key)
                                      : "")
                               : row_label(row, f);
    } else if (core_lists_indexed(d->kind) && id == rows) {
        static const u32 submenu[] = {MenuRowStyle_TwoLineSubmenu, 0};
        if (type == Property_Count)
            *out = rvx_row_count(f);
        else if (type == Property_LayoutSet && d->kind == RV_SCREEN_KIND_DYNAMIC_LIST &&
                 d->dynamic.detail == RV_DETAIL_BELOW_SUBMENU)
            *out = (uintptr_t)submenu;
        else
            return 0;
        return 1;
    } else if (core_lists_kind(d->kind) && f->split &&
               id - CORE_LIST_PANE_CAPTION(core_lists_screen_id(s, 1)) < 4) {
        u32 field = id - CORE_LIST_PANE_CAPTION(core_lists_screen_id(s, 1)), choice;
        /* A list's highlight is a position: a declared row's or a guest's. */
        u32 selected = f->selected;
        const struct installed *guest = d->kind == RV_SCREEN_KIND_LIST
                                            ? rvx_guest_at(s, d, f->selected, &selected)
                                            : NULL;
        if (guest)
            return rvx_guest_pane_property(guest, f->ctx.controller, field, type, out);
        /* A stock row's highlight switches to its own Settings layout
         * (native_lists.c); its pane at this index is unused. */
        const struct pane *p = d->kind == RV_SCREEN_KIND_LIST && d->list.panes &&
                                       selected < d->list.count &&
                                       d->list.rows[selected].kind != RV_ROW_KIND_STOCK
                                   ? d->list.panes + selected
                                   : NULL;
        if (field == 2 && type == Property_Bitmap) {
            /* The box view is shared by every Settings pane and keeps the last
             * bitmap bound to it: the layout shows or hides it. */
            *out = osos_ui_bitmap(RES_SettingsPreview_Background_Image);
            return 1;
        }
        if (field == 1 && type == Property_Bitmap) {
            const struct bitmap *b =
                p ? (p->image ? p->image(&f->ctx) : p->bitmap) : d->bitmap;
            u32 size = 0;
            const u32 *image = rvx_frame_bitmap(f, b, &size);
            *out = rvx_is_pane_icon(image, size) ? (uintptr_t)image
                                                 : (uintptr_t)rvx_clear_bitmap;
            return 1;
        }
        if (type != Property_String)
            return 0;
        if (field == 3)
            text = p ? row_label(d->list.rows + selected, f)
                     : screen_text(f, d->title, d->title_text);
        else if (field == 0 && p)
            text = rvx_pane_caption(p, f->ctx.self, &f->ctx);
        else if (field == 0 && d->kind == RV_SCREEN_KIND_CHOICE &&
                 (choice = rvx_choice_of_row(f, f->selected)) < d->choice.count)
            text = rvx_choice_text(f, choice, 1);
        else if (field == 0)
            text = screen_text(f, d->caption, d->caption_text);
        else
            return 0;
    } else if (type == Property_String && d->kind == RV_SCREEN_KIND_DYNAMIC_LIST &&
               id == s->id + 3)
        text = rvx_row_count(f) ? "" : rvx_text(f->ctx.self, d->dynamic.empty);
    else
        return 0;
    *out = (uintptr_t)(text ? text : "");
    return 1;
}

int rvx_indexed_property(u32 type, u32 id, u32 index, uintptr_t *out)
{
    struct frame *f = rvx_owner_of(id);
    if (!f || id - CORE_SCREEN_ROWS(f->native) > 1 ||
        !core_lists_indexed(f->screen->kind) || index >= rvx_row_count(f))
        return 0;
    const struct screen *d = f->screen;
    int title = id == CORE_SCREEN_ROWS(f->native);
    u32 choice =
        d->kind == RV_SCREEN_KIND_DYNAMIC_LIST ? index : rvx_choice_of_row(f, index);
    if (type == Property_String) {
        const char *detail = NULL;
        const char *label = d->kind == RV_SCREEN_KIND_DYNAMIC_LIST
                                ? d->dynamic.row(&f->ctx, index, &detail)
                                : rvx_choice_text(f, choice, 0);
        const char *value = title ? label : detail;
        *out = (uintptr_t)(value ? value : "");
    } else if (title && type == Property_Layout &&
               d->kind == RV_SCREEN_KIND_DYNAMIC_LIST &&
               d->dynamic.detail == RV_DETAIL_BELOW_SUBMENU)
        *out = MenuRowStyle_TwoLineSubmenu;
    else if (title && type == Property_Bitmap) {
        u32 bitmap = 0;
        if (d->kind == RV_SCREEN_KIND_DYNAMIC_LIST) {
            if (d->dynamic.status &&
                d->dynamic.status(&f->ctx, index) == RV_ROW_STATUS_PLAYING)
                bitmap = RES_Menu_Playing_Bitmap;
        } else if (d->kind == RV_SCREEN_KIND_MULTI_CHOICE &&
                   (rvx_get_int(f->ctx.self, d->choice.key) >> choice & 1u)) {
            bitmap = RES_Menu_Checked_Bitmap;
        }
        *out = bitmap
                   ? osos_ui_bitmap(
                         bitmap + (index == osos_selection_index(osos_ui_selection())))
                   : 0;
    } else
        return 0;
    return 1;
}

static void refresh_pane(struct frame *f)
{
    if (!f->split || !core_lists_kind(f->screen->kind))
        return;
    u32 base = CORE_LIST_PANE_CAPTION(core_lists_screen_id(f->native, 1));
    for (unsigned i = 0; i < 4; i++)
        notify(base + i);
}

void rvx_native_refresh(struct frame *f)
{
    if (f && f->page) {
        rvx_pages_library()->refresh(f);
        return;
    }
    if (!f || !f->native || f->released || f->screen->kind == RV_SCREEN_KIND_STOCK ||
        f->screen->kind == RV_SCREEN_KIND_CANVAS)
        return;
    u32 first = CORE_SCREEN_ROWS(f->native);
    if (f->screen->kind == RV_SCREEN_KIND_LIST)
        for (u32 i = 0; i < 2 * f->screen->list.count; i++)
            notify(first + i);
    else if (f->screen->kind == RV_SCREEN_KIND_TEXT)
        for (u32 i = 0; i < f->screen->text.count; i++)
            notify(first + i);
    else {
        int choice = f->screen->kind == RV_SCREEN_KIND_CHOICE ||
                     f->screen->kind == RV_SCREEN_KIND_MULTI_CHOICE;
        int32_t row = choice && hiding(f) ? rvx_highlighted(f) : -1;
        notify(first);
        notify(first + 1);
        /* Apple's list goes to its first row when the number of rows changes. */
        if (row >= 0)
            rvx_highlight(f, (u32)row);
        if (f->screen->kind == RV_SCREEN_KIND_STATUS && f->screen->status.bar &&
            CORE_PROGRESS_DETAIL(f->screen))
            rvx_follow_bar(f);
        if ((f->screen->kind == RV_SCREEN_KIND_PROGRESS ||
             f->screen->kind == RV_SCREEN_KIND_STATUS) && f->screen->progress.bar)
            notify(first + 2);
        if (f->screen->kind == RV_SCREEN_KIND_DYNAMIC_LIST)
            notify(f->native->id + 3);
    }
    refresh_pane(f);
}

static unsigned menu_count(const struct screen *d)
{
    return d->context_count < 16 ? d->context_count : 16;
}

static u32 menu_base(const struct frame *f)
{
    return f->native->id + f->native->ids - CORE_LIST_SPLIT_IDS -
           core_lists_context_ids(f->screen);
}

/* What a context menu row gets in ctx->row: on a list the highlighted row's
 * index in `rows`, -1 on a hosted row; on a dynamic list its index. */
static int32_t context_row(const struct frame *f)
{
    u32 index;
    if (f->screen->kind != RV_SCREEN_KIND_LIST)
        return (int32_t)f->selected;
    return rvx_guest_at(f->native, f->screen, f->selected, &index) ||
                   index >= f->screen->list.count
               ? -1
               : (int32_t)index;
}

static void open_context(struct frame *f)
{
    const struct screen *d = f->screen;
    u32 count = menu_count(d), base = menu_base(f);
    struct context ctx = f->ctx;
    f->selected = osos_selection_index(osos_ui_selection());
    ctx.row = context_row(f);
    /* A list's rows are its declared rows and the guests among them. */
    u32 guests = d->kind == RV_SCREEN_KIND_LIST ? rvx_guest_count(f->native) : 0;
    if (f->selected >= rvx_row_count(f) + guests)
        return;
    if (!f->context_actions)
        f->context_actions = osos_import_alloc(count * sizeof *f->context_actions);
    if (!f->context_actions)
        return;
    u32 store[ContextMenuItems_bytes / 4];
    struct osos_context_menu *menu = (void *)store;
    osos_context_menu_init(menu);
    unsigned shown = 0;
    for (u32 i = 0; i < count; i++) {
        ctx.data = d->context_rows[i].row.data;
        if (d->context_rows[i].available && !d->context_rows[i].available(&ctx))
            continue;
        core_screens_handler_name(f->context_actions[i], base + 1 + i);
        osos_context_menu_append(menu, base + 1 + i, f->context_actions[i], 1);
        shown++;
    }
    if (shown) {
        osos_context_menu_append(menu, RES_ContextMenu_Cancel_String, "HandleCancel",
                                 0);
        void *model = NATIVE_CALL(ContextMenuModel_Get)();
        NATIVE_CALL(ContextMenuModel_SetItems)(model, menu);
        u32 id = base + count + 1;
        NATIVE_CALL(UI_SetScreenState)(
            NATIVE_CALL(UI_GetLayoutManager)(), id, 0, 0,
            NATIVE_CALL(ContextMenuModel_GetRememberedIndex)(model), 0);
        void *c =
            osos_create_screen_controller(osos_controller_registry(), id, id + 1, 0);
        if (c)
            osos_controller_push(f->ctx.controller, c);
    }
    osos_context_menu_destroy(menu);
}

PATCH_ARM int rvx_native_action(void *controller, const char *name, u32 argument)
{
    struct frame *f = rvx_top;
    while (f && f->ctx.controller != controller)
        f = f->parent;
    if (!f)
        return osos_settings_action(controller, name, argument);
    u32 id = 0;
    if (name && name[0] == 'R' && name[1] == 'v') {
        unsigned i = 2;
        for (; i < 10; i++) {
            const char *p = name + i;
            unsigned digit = (unsigned char)*p - '0';
            if (digit > 9)
                digit = (unsigned char)*p - 'a' + 10;
            if (digit > 15 || (*p > '9' && *p < 'a'))
                break;
            id = (id << 4) | digit;
        }
        if (i != 10 || name[i])
            id = 0;
    }
    if (!id && rvx_menu_action(controller, name, argument, 0))
        return 1; /* a guest row of this list */
    if (!id || rvx_owner_of(id) != f) {
        typedef int (*Action)(void *, const char *, u32);
        return ((Action)f->native_methods[ScreenController_action_method / 4])(
            controller, name, argument);
    }
    if (argument == ActionSupportQuery)
        return 1;
    const struct screen *d = f->screen;
    u32 base = menu_base(f), rows = CORE_SCREEN_ROWS(f->native);
    if (d->context_count && id == base)
        open_context(f);
    else if (d->context_count && id - base - 1 < menu_count(d)) {
        struct context ctx = f->ctx;
        ctx.row = context_row(f);
        ctx.list = controller;
        const struct context *prior = rvx_origin;
        rvx_origin = &ctx;
        rvx_act(&ctx, &d->context_rows[id - base - 1].row, NULL);
        rvx_origin = prior;
    } else if (f->split &&
               id == CORE_LIST_PANE_CAPTION(core_lists_screen_id(f->native, 1))) {
        f->selected = osos_selection_index(osos_ui_selection());
        refresh_pane(f);
    } else {
        u32 i = d->kind == RV_SCREEN_KIND_LIST
                    ? (id - rows) / 2
                    : osos_selection_index(osos_ui_selection());
        if (i >= (d->kind == RV_SCREEN_KIND_LIST ? d->list.count : rvx_row_count(f)))
            return 1;
        /* A list keeps the highlighted position: guests may sit before row i. */
        f->selected = d->kind == RV_SCREEN_KIND_LIST
                          ? osos_selection_index(osos_ui_selection())
                          : i;
        switch (d->kind) {
        case RV_SCREEN_KIND_LIST:
            rvx_act(&f->ctx, d->list.rows + i, d->list.panes ? d->list.panes + i : NULL);
            break;
        case RV_SCREEN_KIND_CHOICE:
            rvx_set_int(f->ctx.self, d->choice.key, rvx_choice_of_row(f, i));
            rvx_pop_frame(f);
            break;
        case RV_SCREEN_KIND_MULTI_CHOICE:
            rvx_set_int(f->ctx.self, d->choice.key,
                        rvx_get_int(f->ctx.self, d->choice.key) ^
                            (1u << rvx_choice_of_row(f, i)));
            notify(rows);
            break;
        case RV_SCREEN_KIND_DYNAMIC_LIST:
            if (d->dynamic.select && d->dynamic.select(&f->ctx, i))
                rvx_pop_frame(f);
            break;
        }
    }
    return 1;
}
