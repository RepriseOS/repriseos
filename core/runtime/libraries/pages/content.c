/* SPDX-License-Identifier: GPL-3.0-only */

/* What a drawn page shows: its rows, texts and picture (rv_interface.h). */

#include "page.h"

enum { LABEL_BYTES = 256 };

static int hosts(const struct frame *f, const struct installed *i)
{
    return i->host && i->host == f->ctx.self && i->host_screen == f->page;
}

void page_read_rows(struct frame *f)
{
    struct rvx_page *p = f->drawn;
    const struct screen *d = f->page;
    u32 n = 0;
    if (choices(d)) {
        for (u32 rows = rvx_row_count(f); n < rows; n++)
            p->entries[n] = (struct page_row){NULL, rvx_choice_of_row(f, n)};
    } else if (d->kind == RV_SCREEN_KIND_LIST) {
        for (u32 k = 0; k < d->list.count; k++) {
            struct context own = rvx_row_context(&f->ctx, &d->list.rows[k]);
            if (d->list.rows[k].kind == RV_ROW_KIND_STOCK
                    ? rvx_stock_shown(d->list.rows[k].stock)
                    : !d->list.available || d->list.available(&own, k))
                p->entries[n++] = (struct page_row){NULL, k};
            for (const struct installed *i = rvx_installed; i; i = i->next)
                if (hosts(f, i) && i->host_index == k && rvx_entry_on(i))
                    p->entries[n++] = (struct page_row){i, k};
        }
    }
    p->rows = n;
}

u32 page_count(struct frame *f)
{
    const struct screen *d = f->page;
    switch (d->kind) {
    case RV_SCREEN_KIND_DYNAMIC_LIST:
        return d->dynamic.count ? d->dynamic.count(&f->ctx) : 0;
    case RV_SCREEN_KIND_TEXT:
        return d == &page_apple_text ? page_text_count(f) : d->text.count;
    case RV_SCREEN_KIND_DIALOG:
        return page_is_question(d) ? page_question_count(f) : d->dialog.count;
    case RV_SCREEN_KIND_SLIDER:
        return page_is_slider(d)
                   ? page_slider_count(f)
                   : rvx_positions(rvx_declaration(f->ctx.self, d->choice.key));
    default:
        return f->drawn->rows;
    }
}

void page_sync(struct frame *f)
{
    struct rvx_page *p = f->drawn;
    u32 rows = page_count(f);
    if (f->page->kind == RV_SCREEN_KIND_SLIDER) {
        f->selected =
            page_is_slider(f->page)
                ? page_slider_position(f)
                : rvx_shown_position(f->ctx.self,
                                     rvx_declaration(f->ctx.self, f->page->choice.key));
        p->page.value = (int32_t)f->selected;
        p->page.maximum = rows ? (int32_t)rows - 1 : 0;
    } else if (f->selected >= rows) {
        f->selected = rows ? rows - 1 : 0;
    }
    p->page.menu = p->menu_count != 0;
    p->page.count = p->menu_count ? p->menu_count + 1u : rows;
    p->page.selected = p->menu_count ? p->menu_selected : f->selected;
}

int page_read_bar(struct frame *f)
{
    const struct screen *d = f->page;
    u32 value = 0, maximum = 0;
    if ((d->kind != RV_SCREEN_KIND_PROGRESS && d->kind != RV_SCREEN_KIND_STATUS) ||
        !d->progress.bar)
        return 0;
    d->progress.bar(&f->ctx, &value, &maximum);
    if (value > maximum)
        value = maximum;
    while (maximum > RV_PAGE_BAR_MAX) {
        maximum >>= 1;
        value >>= 1;
    }
    struct rv_page *page = &f->drawn->page;
    int moved = page->value != (int32_t)value || page->maximum != (int32_t)maximum;
    page->value = (int32_t)value;
    page->maximum = (int32_t)maximum;
    return moved;
}

/* Texts. */

static const char *text_of(struct frame *f, uint16_t id,
                           const char *(*now)(const struct context *))
{
    const char *text = now ? now(&f->ctx) : NULL;
    return text ? text : rvx_text(f->ctx.self, id);
}

static const struct pane *pane_of(struct frame *f, Pkg **owner)
{
    const struct page_row *e =
        f->page->kind == RV_SCREEN_KIND_LIST ? highlighted(f) : NULL;
    *owner = e && e->guest ? e->guest->pkg : f->ctx.self;
    return !e                    ? NULL
           : e->guest            ? e->guest->entry->pane
           : f->page->list.panes ? f->page->list.panes + e->index
                                 : NULL;
}

/* What a hosted entry's callbacks get, as in a stock list's pane. */
static struct context pane_context(struct frame *f, Pkg *owner)
{
    if (owner == f->ctx.self)
        return f->ctx;
    return (struct context){.self = owner, .controller = f->ctx.controller, .row = -1};
}

static const char *caption(struct frame *f)
{
    const struct screen *d = f->page;
    Pkg *owner;
    const struct pane *pane = pane_of(f, &owner);
    if (pane) {
        struct context ctx = pane_context(f, owner);
        return rvx_pane_caption(pane, owner, &ctx);
    }
    const struct page_row *e = d->kind == RV_SCREEN_KIND_CHOICE ? highlighted(f) : NULL;
    if (e)
        return rvx_choice_text(f, e->index, 1);
    return text_of(f, d->caption, d->caption_text);
}

static struct frame *readable(const struct rv_page *page)
{
    struct frame *f = page ? ((const struct rvx_page *)page)->frame : NULL;
    return f && !f->released ? f : NULL;
}

static const char *read_text(struct frame *f, enum rv_page_text which)
{
    const char *text = NULL;
    const struct screen *d = f->page;
    switch (which) {
    case RV_PAGE_TEXT_TITLE:
        text = text_of(f, d->title, d->title_text);
        break;
    case RV_PAGE_TEXT_CAPTION:
        text = caption(f);
        break;
    case RV_PAGE_TEXT_EMPTY:
        if (d->kind == RV_SCREEN_KIND_DYNAMIC_LIST)
            text = page_is_apple(d) ? page_apple_empty(f, 0)
                                    : rvx_text(f->ctx.self, d->dynamic.empty);
        break;
    case RV_PAGE_TEXT_MESSAGE:
        if (message(d))
            text = d->kind == RV_SCREEN_KIND_DIALOG
                       ? text_of(f, d->dialog.message, d->dialog.message_text)
                       : text_of(f, d->progress.message, d->progress.message_text);
        break;
    case RV_PAGE_TEXT_DETAIL:
        if (message(d))
            text = d->kind == RV_SCREEN_KIND_DIALOG
                       ? text_of(f, d->dialog.detail, d->dialog.detail_text)
                       : text_of(f, d->progress.detail, d->progress.detail_text);
        else if (d == &page_apple_list && !page_count(f))
            text = page_apple_empty(f, 1);
        break;
    }
    return text ? text : "";
}

/* These run callbacks of the page's extension, or of the one whose row it is.
 * A crash there counts to that one and not to the interface that asked. */

const char *rv_page_text(const struct rv_page *page, enum rv_page_text which)
{
    struct frame *f = readable(page);
    if (!f)
        return "";
    Pkg *owner = f->ctx.self;
    if (which == RV_PAGE_TEXT_CAPTION)
        pane_of(f, &owner);
    u32 outer = rvx_enter(owner);
    const char *text = read_text(f, which);
    rvx_leave(outer);
    return text;
}

static const void *read_bitmap(struct frame *f, const struct pane *pane, Pkg *owner)
{
    if (f->page->kind == RV_SCREEN_KIND_STATUS)
        return rvx_status_icon(f);
    struct context ctx = pane_context(f, owner);
    const struct bitmap *b = !pane         ? f->page->bitmap
                             : pane->image ? pane->image(&ctx)
                                           : pane->bitmap;
    return rvx_cached_bitmap(owner, &f->bitmaps, b, NULL);
}

const void *rv_page_bitmap(const struct rv_page *page)
{
    struct frame *f = readable(page);
    if (!f)
        return NULL;
    if (f->page == &page_apple_text)
        return page_text_picture(f);
    Pkg *owner;
    const struct pane *pane = pane_of(f, &owner);
    u32 outer = rvx_enter(owner);
    const void *bitmap = read_bitmap(f, pane, owner);
    rvx_leave(outer);
    return bitmap;
}

/* A menu row's or list row's text and value. The value's callback may write the
 * buffer the text came in, so the text moves out first. */
static void declared_row(Pkg *p, const struct context *ctx, const struct row *r,
                         struct rv_page_row *out)
{
    static char kept[LABEL_BYTES];
    if (r->kind == RV_ROW_KIND_STOCK) {
        out->label = page_stock_text(r->stock, SourceDestination_Title);
        out->value = page_stock_text(r->stock, SourceDestination_InlineValue);
        out->id = r->id;
        out->kind = r->kind;
        out->opens = !out->value;
        return;
    }
    struct context own = rvx_row_context(ctx, r);
    const char *text = r->text ? r->text(&own) : NULL;
    out->label = text ? text : rvx_text(p, r->label);
    out->id = r->id;
    out->kind = r->kind;
    out->opens = r->kind == RV_ROW_KIND_PUSH;
    if (r->kind != RV_ROW_KIND_SETTING)
        return;
    if (text) {
        rvx_copy_text(kept, sizeof kept, text);
        out->label = kept;
    }
    out->value = rvx_setting_label(p, r->key);
}

static void menu_row(struct frame *f, u32 index, struct rv_page_row *out)
{
    struct rvx_page *p = f->drawn;
    int link = f->page == &page_apple_text && index < p->menu_count;
    out->label =
        link ? page_note_link(f, index)
        : index < p->menu_count
            ? rvx_text(f->ctx.self, f->page->context_rows[p->menu[index]].row.label)
            : (const char *)osos_ui_string(RES_ContextMenu_Cancel_String);
}

static void read_row(struct frame *f, const struct page_row *e, u32 index,
                     struct rv_page_row *out)
{
    const struct screen *d = f->page;
    if (f->drawn->menu_count) {
        menu_row(f, index, out);
    } else if (e && e->guest) {
        const struct installed *i = e->guest;
        struct context ctx = {.self = i->pkg, .row = -1};
        out->extension = i->pkg ? i->pkg->id : "reprise";
        declared_row(i->pkg, &ctx, &i->entry->row, out);
    } else if (e && d->kind == RV_SCREEN_KIND_LIST) {
        declared_row(f->ctx.self, &f->ctx, d->list.rows + e->index, out);
    } else if (e) {
        out->label = rvx_choice_text(f, e->index, 0);
        out->checked =
            d->kind == RV_SCREEN_KIND_MULTI_CHOICE
                ? (u32)rvx_get_int(f->ctx.self, d->choice.key) >> e->index & 1u
                : (u32)rvx_shown_value(f->ctx.self, d->choice.key) == e->index;
    } else if (d->kind == RV_SCREEN_KIND_DYNAMIC_LIST) {
        out->label = d->dynamic.row(&f->ctx, index, &out->value);
        out->detail = d->dynamic.detail;
        out->opens = d->dynamic.detail == RV_DETAIL_BELOW_SUBMENU;
        if (d == &page_apple_list)
            page_list_row(f, index, out);
        if (d->dynamic.status)
            out->status = (uint8_t)d->dynamic.status(&f->ctx, index);
    } else if (d->kind == RV_SCREEN_KIND_SLIDER) {
        out->label = page_is_slider(d) ? page_slider_label(f, index)
                                       : rvx_choice_text(f, index, 0);
    } else if (d == &page_apple_text) {
        page_text_row(f, index, out);
    } else if (d->kind == RV_SCREEN_KIND_TEXT) {
        out->label = rvx_paragraph_text(f, index);
    } else {
        out->label = page_is_question(d)
                         ? page_question_button(f, index)
                         : rvx_text(f->ctx.self, d->dialog.buttons[index]);
    }
    if (!out->label)
        out->label = "";
    if (!out->value)
        out->value = "";
}

int rv_page_row(const struct rv_page *page, uint32_t index, struct rv_page_row *out)
{
    if (!out || out->size < sizeof *out)
        return RV_BAD_ARGUMENT;
    struct frame *f = readable(page);
    *out = (struct rv_page_row){.size = out->size,
                                .label = "",
                                .value = "",
                                .extension = page ? page->extension : ""};
    if (!f)
        return RV_NOT_FOUND;
    const struct rvx_page *p = f->drawn;
    const struct page_row *e =
        !p->menu_count && index < p->rows ? p->entries + index : NULL;
    u32 outer = rvx_enter(e && e->guest ? e->guest->pkg : f->ctx.self);
    int found = index < (p->menu_count ? p->menu_count + 1u : page_count(f));
    if (found)
        read_row(f, e, index, out);
    rvx_leave(outer);
    return found ? RV_OK : RV_NOT_FOUND;
}
