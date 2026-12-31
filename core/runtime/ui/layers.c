/* SPDX-License-Identifier: GPL-3.0-only */

/* The layers two canvases are in while one moves over the other: what Apple's slide and
 * the core library moves both need. */

#include "pages.h"
#include "screens.h"

enum { COMMIT_MS = 50 };

struct layers rvx_layers;

uint8_t *rvx_layer_window(u32 layer)
{
    uint8_t *root = NATIVE_CALL(UI_GetRootView)();
    return NATIVE_CALL(UI_GetCompositorLayer)(
        RV_FIELD(root, RootView_compositor, void *), layer);
}

uint8_t *rvx_shown_bitmap(uint8_t *window)
{
    uint8_t *first = RV_FIELD(window, Window_bitmap, uint8_t *),
            *second = RV_FIELD(window, Window_back_bitmap, uint8_t *);
    return second && RV_FIELD(window, Window_draw_bitmap, uint8_t *) == first ? second
                                                                              : first;
}

void rvx_display_wait(const void *layers)
{
    const volatile uint8_t *committed =
        (const volatile uint8_t *)layers + GraniteLayerManager_committed;
    for (u32 ms = 0; ms < COMMIT_MS && *committed; ms++)
        NATIVE_CALL(Scheduler_YieldOrDelay)(1);
}

int rvx_layers_move(uint8_t transition, const struct rv_move *move)
{
    return transition > RV_TRANSITION_INSTANT ||
           (transition == RV_TRANSITION_SLIDE &&
            (move->from || move->curve || move->ms));
}

int rvx_layers_wanted(const struct screen *s)
{
    static const struct rv_move plain;
    return s->kind == RV_SCREEN_KIND_CANVAS &&
           (s->transition_over ||
            rvx_layers_move(s->transition, s->move ? s->move : &plain));
}

void rvx_layers_choose(struct frame *f, int chosen)
{
    /* Only a screen that declares RV_TRANSITION_REVEAL has the layout for it. */
    if (chosen < 0 || chosen > RV_TRANSITION_DRAWN ||
        (chosen == RV_TRANSITION_REVEAL && f->screen->transition != chosen) ||
        (chosen == RV_TRANSITION_DRAWN && !f->move.draw))
        chosen = RV_TRANSITION_SLIDE;
    f->transition = (uint8_t)chosen;
    if (rvx_layers_move(f->transition, &f->move) && !rvx_moves_library()) {
        f->transition = RV_TRANSITION_SLIDE;
        f->move = (struct rv_move){0};
    }
}

void rvx_layers_complete_text(uint8_t *window, int top, int bottom)
{
    if (!rvx_build_wanted_glyphs())
        return;
    uint8_t *bitmap = window && window != rvx_layer_window(0)
                          ? RV_FIELD(window, Window_draw_bitmap, uint8_t *)
                          : NULL;
    if (!bitmap) {
        osos_ui_invalidate();
        return;
    }
    const int32_t *bounds = &RV_FIELD(bitmap, Bitmap_bounds, const int32_t);
    NATIVE_CALL(Window_Redraw)(window, bounds);
    NATIVE_CALL(DataCache_CleanRange)(RV_FIELD(bitmap, Bitmap_pixels, void *),
                                      (u32)(bounds[2] - bounds[0]) *
                                          RV_FIELD(bitmap, Bitmap_stride, u32));
    if (top)
        osos_ui_invalidate_rect((const int32_t[]){0, 0, top, RVX_SCREEN_WIDTH});
    if (bottom)
        osos_ui_invalidate_rect((const int32_t[]){RVX_SCREEN_HEIGHT - bottom, 0,
                                                  RVX_SCREEN_HEIGHT, RVX_SCREEN_WIDTH});
}
