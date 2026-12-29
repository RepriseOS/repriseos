/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/ui/pages.h"
#include "osos.h"
#include "runtime/ui/native/native_ui.h"
#include "resident/string_equal.h"

#define VIEW_TREE_DEPTH 16 /* deeper than any stock screen; bounds a broken tree */

/* A view on its own compositor layer keeps its pixels until its own window is
 * dirtied, so a change to colours or artwork dirties every view. Only container
 * views (their find slot is View_FindViewById) carry the child array. */
static void invalidate_tree(uint8_t *view, uint32_t depth)
{
    NATIVE_CALL(View_InvalidateRect)(view, (const int32_t *)(view + View_bounds));
    void **vtable = RV_FIELD(view, 0, void **);
    if (depth > VIEW_TREE_DEPTH ||
        vtable[View_find_view_method / 4] != (void *)ADDR_View_FindViewById)
        return;
    uint32_t count = RV_FIELD(view, View_child_count, uint32_t);
    uint8_t **children = RV_FIELD(view, View_child_items, uint8_t **);
    for (uint32_t i = 0; children && i < count; i++)
        if (children[i])
            invalidate_tree(children[i], depth + 1);
}

/* Canvas `f` as {top, left, bottom, right} in the root's space, or 0 before its
 * first draw. Its view has the title bar's rows too. */
static int canvas_rect(const struct frame *f, int32_t *rect)
{
    if (!f->view)
        return 0;
    const int32_t *view = (const int32_t *)((const uint8_t *)f->view + View_bounds);
    for (unsigned i = 0; i < 4; i++)
        rect[i] = view[i];
    if (!f->screen->canvas.full_screen)
        rect[0] += RVX_TITLE_BAR;
    return 1;
}

void rvx_canvas_redraw(struct frame *f)
{
    int32_t rect[4];
    if (canvas_rect(f, rect))
        rvx_invalidate(rect);
}

/* How many times ui_redraw has run this boot. */
static u32 redraw_count;

void rv_ui_redraw(rv_extension_handle self)
{
    (void)self;
    redraw_count++;
    osos_ui_invalidate();
    uint8_t *root = NATIVE_CALL(UI_GetRootView)();
    if (root)
        invalidate_tree(root, 0);
}

uint32_t rv_ui_redraw_count(void)
{
    return redraw_count;
}

/* A rect redraws only that part of the canvas, in the root's space; the
 * firmware clips the draw to what it repaints. NULL redraws all of it. */
void rv_ui_invalidate(rv_extension_handle self, const struct rv_rect *r)
{
    int32_t view[4];
    const struct frame *f = rvx_shown();
    const struct rvx_pages_calls *pages = rvx_pages_library();
    if (pages && self && pages->drawn_drawer() == (Pkg *)self) {
        view[0] = view[1] = 0;
        view[2] = RVX_SCREEN_HEIGHT;
        view[3] = RVX_SCREEN_WIDTH;
    } else if (!f || rvx_drawer(f) != (Pkg *)self ||
               f->screen->kind != RV_SCREEN_KIND_CANVAS || !canvas_rect(f, view)) {
        return;
    }
    if (!r) {
        rvx_invalidate(view);
        return;
    }
    if (r->width <= 0 || r->height <= 0)
        return;
    int32_t part[] = {view[0] + r->y, view[1] + r->x, view[0] + r->y + r->height,
                      view[1] + r->x + r->width};
    rvx_invalidate(part);
}

/* NULL reads every open screen of the extension again, the panes that last
 * showed its rows and its status indicators. */
void rv_ui_refresh(rv_extension_handle self, const char *s)
{
    Pkg *p = (Pkg *)self;
    for (struct frame *f = rvx_top; f; f = f->parent)
        if (f->ctx.self == p && !f->ctx.leaving &&
            (!s || (rvx_page_of(f)->id && reprise_string_equal(rvx_page_of(f)->id, s)))) {
            if (f->native && !f->page)
                core_lists_ask_available(f->native, f->screen, &f->ctx);
            rvx_native_refresh(f);
        }
    if (!s) {
        rvx_menus_ask(p);
        rvx_refresh_pane(p);
        rvx_indicators_refresh(p);
        rvx_controls_refresh(p);
        if (rvx_pages_library())
            rvx_pages_library()->rows_changed();
    }
    rv_ui_invalidate(self, NULL);
}
