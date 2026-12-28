/* SPDX-License-Identifier: GPL-3.0-only */

/* An interface: draws the screens of the other extensions and of RepriseOS as
 * dark cards. Settings > Interface turns it on and off. */
#include "rv_page.h"
#include "rv_ui.h"

enum { DRAWN = 1 };

enum { WIDTH = 320, HEIGHT = 240, BAR = 28, EDGE = 12, ROW = 30, TALL_ROW = 42 };

static const rv_color back = RV_RGB(18, 20, 28), card = RV_RGB(38, 42, 56),
                      lit = RV_RGB(70, 110, 220), ink = RV_RGB(240, 242, 248),
                      dim = RV_RGB(160, 166, 184);

/* What an open page keeps between two draws. */
struct view {
    uint32_t first; /* the row at the top */
    uint32_t turns; /* of the spinner */
};

static void opened(const struct rv_context *ctx)
{
    struct rv_page *page = ctx->arg;
    page->data = rv_alloc(ctx->self, sizeof(struct view));
    if (page->data)
        *(struct view *)page->data = (struct view){0};
}

static void released(const struct rv_context *ctx)
{
    struct rv_page *page = ctx->arg;
    if (page->data)
        rv_free(ctx->self, page->data);
}

static void title_bar(const struct rv_page *page)
{
    rv_gfx_fill(&(struct rv_rect){0, 0, WIDTH, BAR}, card);
    rv_gfx_text_in(&(struct rv_rect){EDGE, 0, WIDTH - 2 * EDGE, BAR}, RV_FONT_TITLE,
                   ink, rv_page_text(page, RV_PAGE_TEXT_TITLE), RV_ALIGN_CENTER);
}

/* A chevron for a row that opens a screen, else a dot. The font draws only
 * characters that are in a text, so these are shapes. */
static void draw_mark(int y, int opens)
{
    int x = WIDTH - EDGE - 6;
    if (!opens) {
        rv_gfx_fill(&(struct rv_rect){(int16_t)x, (int16_t)(y - 3), 6, 6}, ink);
        return;
    }
    for (int i = 0; i < 5; i++)
        rv_gfx_fill(
            &(struct rv_rect){(int16_t)(x + i), (int16_t)(y - 4 + i), 2, 9 - 2 * i},
            dim);
}

static void draw_row(const struct rv_page *page, uint32_t index, int y, int height)
{
    struct rv_page_row row = {.size = sizeof row};
    if (rv_page_row(page, index, &row) != RV_OK)
        return;
    int right = WIDTH - 2 * EDGE;
    int below = row.detail != RV_DETAIL_BESIDE;
    if (index == page->selected)
        rv_gfx_fill(&(struct rv_rect){0, y, WIDTH, (int16_t)height}, lit);
    int label = below ? height / 2 : height;
    rv_gfx_text_in(&(struct rv_rect){EDGE, y, right, label}, RV_FONT_TEXT, ink,
                   row.label, RV_ALIGN_LEFT);
    if (row.checked || row.status == RV_ROW_STATUS_PLAYING || row.opens)
        draw_mark(y + height / 2, row.opens);
    else if (*row.value && !below)
        rv_gfx_text_in(&(struct rv_rect){EDGE, y, right, height}, RV_FONT_TEXT, dim,
                       row.value, RV_ALIGN_RIGHT);
    if (below)
        rv_gfx_text_in(&(struct rv_rect){EDGE, y + label, right, label}, RV_FONT_TEXT,
                       dim, row.value, RV_ALIGN_LEFT);
}

static void draw_rows(const struct rv_page *page)
{
    struct view *view = page->data;
    struct rv_page_row one = {.size = sizeof one};
    if (!page->count) {
        rv_gfx_text_in(&(struct rv_rect){EDGE, BAR, WIDTH - 2 * EDGE, HEIGHT - BAR},
                       RV_FONT_TEXT, dim, rv_page_text(page, RV_PAGE_TEXT_EMPTY),
                       RV_ALIGN_CENTER);
        return;
    }
    int height = rv_page_row(page, 0, &one) == RV_OK && one.detail != RV_DETAIL_BESIDE
                     ? TALL_ROW
                     : ROW;
    uint32_t shown = (uint32_t)((HEIGHT - BAR) / height),
             first = view ? view->first : 0;
    if (page->selected < first)
        first = page->selected;
    if (page->selected >= first + shown)
        first = page->selected - shown + 1;
    if (view)
        view->first = first;
    for (uint32_t i = 0; i < shown && first + i < page->count; i++)
        draw_row(page, first + i, BAR + (int)i * height, height);
}

static void draw_text(struct rv_page *page)
{
    int y = BAR + 8 - page->scroll;
    for (uint32_t i = 0; i < page->count; i++) {
        struct rv_page_row paragraph = {.size = sizeof paragraph};
        if (rv_page_row(page, i, &paragraph) == RV_OK)
            y = rv_gfx_paragraph(EDGE, y, WIDTH - 2 * EDGE, RV_FONT_TEXT, ink,
                                 paragraph.label, 1000) +
                8;
    }
    int end = y + page->scroll - HEIGHT;
    page->scroll_max = end > 0 ? end : 0;
}

static void draw_bar(const struct rv_page *page, int y)
{
    struct rv_rect bar = {40, y, WIDTH - 80, 10};
    rv_gfx_fill(&bar, card);
    bar.width = (int16_t)((WIDTH - 80) * page->value / page->maximum);
    rv_gfx_fill(&bar, lit);
}

static void draw_message(const struct rv_page *page)
{
    struct view *view = page->data;
    const void *icon = rv_page_bitmap(page);
    int y = 64;
    if (icon) {
        rv_gfx_bmap(EDGE, 44, icon);
        y = 120;
    }
    rv_gfx_text_in(&(struct rv_rect){EDGE, y, WIDTH - 2 * EDGE, 24}, RV_FONT_LARGE, ink,
                   rv_page_text(page, RV_PAGE_TEXT_MESSAGE), RV_ALIGN_CENTER);
    if (page->maximum)
        draw_bar(page, y + 40);
    else
        rv_gfx_text_in(&(struct rv_rect){EDGE, y + 30, WIDTH - 2 * EDGE, 24},
                       RV_FONT_TEXT, dim, rv_page_text(page, RV_PAGE_TEXT_DETAIL),
                       RV_ALIGN_CENTER);
    if (page->kind == RV_SCREEN_KIND_PROGRESS && view) {
        uint32_t at = view->turns++ % 4;
        for (uint32_t i = 0; i < 4; i++)
            rv_gfx_fill(&(struct rv_rect){(int16_t)(136 + i * 14), 190, 6, 6},
                        i == at ? ink : card);
    }
    for (uint32_t i = 0; i < page->count; i++) {
        struct rv_page_row button = {.size = sizeof button};
        int width = (WIDTH - 2 * EDGE) / (int)page->count;
        struct rv_rect box = {(int16_t)(EDGE + (int)i * width + 3), 176,
                              (int16_t)(width - 6), 32};
        rv_gfx_fill(&box, i == page->selected ? lit : card);
        if (rv_page_row(page, i, &button) == RV_OK)
            rv_gfx_text_in(&box, RV_FONT_TEXT, ink, button.label, RV_ALIGN_CENTER);
    }
}

static void draw_slider(const struct rv_page *page)
{
    struct rv_page_row position = {.size = sizeof position};
    if (rv_page_row(page, page->selected, &position) == RV_OK)
        rv_gfx_text_in(&(struct rv_rect){EDGE, 84, WIDTH - 2 * EDGE, 30}, RV_FONT_LARGE,
                       ink, position.label, RV_ALIGN_CENTER);
    if (page->maximum)
        draw_bar(page, 130);
}

static void draw(const struct rv_context *ctx, int width, int height)
{
    struct rv_page *page = ctx->arg;
    rv_gfx_fill(&(struct rv_rect){0, 0, (int16_t)width, (int16_t)height}, back);
    if (page->menu)
        draw_rows(page);
    else if (page->kind == RV_SCREEN_KIND_TEXT)
        draw_text(page);
    else if (page->kind == RV_SCREEN_KIND_SLIDER)
        draw_slider(page);
    else if (page->kind == RV_SCREEN_KIND_DIALOG ||
             page->kind == RV_SCREEN_KIND_PROGRESS ||
             page->kind == RV_SCREEN_KIND_STATUS)
        draw_message(page);
    else
        draw_rows(page);
    title_bar(page);
}

static rv_extension_handle me;

static void changed(uint16_t key)
{
    if (key == DRAWN || key == RV_SETTING_KEY_ALL)
        rv_ui_renderer_set(me, rv_setting_int_get(me, DRAWN) ? "page" : NULL,
                           RV_PAGES_ALL);
}

static const struct rv_setting settings[] = {RV_SETTING_BOOL(DRAWN, RV_TEXT(draw), 0)};
static const struct rv_row rows[] = {RV_ROW_SETTING(RV_TEXT(draw), DRAWN)};
static const struct rv_screen screens[] = {
    RV_SCREEN_CANVAS("page", RV_TEXT(interface), draw, NULL, .canvas.full_screen = 1,
                     .opened = opened, .released = released),
    RV_SCREEN_LIST("home", RV_TEXT(interface), rows),
};
static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_SETTINGS, 0, RV_ROW_PUSH(RV_TEXT(interface), "home")),
};
RV_DESCRIPTOR(extension, RV_SETTINGS(settings), RV_SCREENS(screens),
              RV_ENTRIES(entries), .setting_changed = changed);

const struct rv_descriptor *rv_module_entry(rv_extension_handle self)
{
    me = self;
    return &extension;
}
