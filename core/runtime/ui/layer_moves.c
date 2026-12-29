/* SPDX-License-Identifier: GPL-3.0-only */

/* The moves between two canvases that Apple's slide does not have (struct rv_move). Each
 * canvas is in a layer of its own, and a pass of the UI loop places both layers before it
 * commits them.
 *
 * A drawn move leaves the layers where they are. The one in front has the canvas above.
 * Its picture is copied, and each pass has `draw` paint the next one into the bitmap of
 * that layer that is not on display. */

#include "pages.h"
#include "screens.h"

enum {
    APPLE_MS = 270,
    LONGEST_MS = 2000,
    PASS_MS = 16, /* a picture shows up to a pass after its place is worked out */
    COMMIT_MS = 50,
    BITMAP_MORE =
        4096, /* the records of a bitmap and its surface, with room to spare */
    WHOLE = 1024,
    /* The display puts a layer without a pixel on the screen into the corner. */
    MOST = 1016,
};

struct offset {
    int16_t x, y;
};

static struct {
    struct rv_move move;
    const Pkg *owner; /* of `draw` */
    uint8_t *front, *back;
    u32 *above;       /* the copy of a drawn move */
    uint8_t *painted; /* the front bitmap the last picture went into */
    u32 start, bytes;
    struct offset in, out; /* where the one above starts, and the one below ends */
    uint8_t runs, started, drawn, entering, below_in_front, painting;
} now;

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

/* `part` of the way from its place on the screen to `away`. */
static void place(uint8_t *window, struct offset away, int part)
{
    if (!window)
        return;
    if (part > MOST)
        part = MOST;
    int32_t at[2] = {away.x * part / WHOLE, away.y * part / WHOLE};
    NATIVE_CALL(Window_SetOrigin)(window, at);
}

static void place_both(int above, int below)
{
    place(now.below_in_front ? now.back : now.front, now.in, above);
    place(now.below_in_front ? now.front : now.back, now.out, below);
}

/* Shows the canvas the move goes to, as far as the layers can: without memory for the
 * copy, or for one of the layers. */
static void give_up(void)
{
    static const struct offset right = {RVX_SCREEN_WIDTH + 1, 0};
    now.runs = 0;
    if (now.entering || !now.front || !now.back) {
        place(now.front, right, 0);
        place(now.back, right, 0);
    } else {
        place(now.front, right, WHOLE);
    }
}

static u32 *pixels(const uint8_t *bitmap)
{
    return RV_FIELD(bitmap, Bitmap_pixels, u32 *);
}

int rvx_layers_run(void)
{
    return now.runs;
}

int rvx_layers_painting(void)
{
    return now.painting;
}

int rvx_layers_paint(u32 to)
{
    if (!now.runs || !now.above)
        return 0;
    const uint8_t *bitmap = RV_FIELD(now.front, Window_draw_bitmap, uint8_t *);
    return bitmap && to == (u32)pixels(bitmap);
}

void rvx_layers_end(void)
{
    now.runs = 0;
    if (!now.above)
        return;
    /* The last picture is the canvas as it is, also when a key ends the move early. */
    uint8_t *shown = now.entering && now.front == rvx_layer_window(RVX_FRONT_LAYER)
                         ? rvx_shown_bitmap(now.front)
                         : NULL;
    if (shown) {
        __builtin_memcpy(pixels(shown), now.above, now.bytes);
        NATIVE_CALL(DataCache_CleanRange)(pixels(shown), now.bytes);
    }
    NATIVE_CALL(Runtime_OperatorDelete)(now.above);
    now.above = NULL;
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
    NATIVE_CALL(DataCache_CleanRange)(pixels(bitmap),
                                      (u32)(bounds[2] - bounds[0]) *
                                          RV_FIELD(bitmap, Bitmap_stride, u32));
    if (top)
        osos_ui_invalidate_rect((const int32_t[]){0, 0, top, RVX_SCREEN_WIDTH});
    if (bottom)
        osos_ui_invalidate_rect((const int32_t[]){RVX_SCREEN_HEIGHT - bottom, 0,
                                                  RVX_SCREEN_HEIGHT, RVX_SCREEN_WIDTH});
}

static u32 duration(const struct rv_move *move)
{
    return !move->ms ? APPLE_MS : move->ms > LONGEST_MS ? LONGEST_MS : move->ms;
}

static int curved(uint8_t curve, int t)
{
    int left = WHOLE - t;
    switch (curve) {
    case RV_CURVE_LINEAR:
        return t;
    case RV_CURVE_EASE_IN:
        return t * t >> 10;
    case RV_CURVE_EASE_IN_OUT:
        return t < WHOLE / 2 ? t * t >> 9 : WHOLE - (left * left >> 9);
    default:
        return WHOLE - (left * left >> 10);
    }
}

/* How much of the canvas above is there, out of WHOLE. The clock starts at the first
 * call. */
static int progress(void)
{
    u32 us = NATIVE_CALL(Clock_GetMicroseconds)();
    if (!now.started) {
        now.start = us;
        now.started = 1;
    }
    u32 ms = (us - now.start) / 1000 + PASS_MS, all = duration(&now.move);
    int done = curved(now.move.curve, ms >= all ? WHOLE : (int)(ms * WHOLE / all));
    return now.entering ? done : WHOLE - done;
}

/* Gives the front window the bitmap and the surface that are not on display.
 * Window_SwapBuffers does that only for a window with a view, and the window of a layer
 * has none. */
static void swap(void)
{
    uint8_t *second = RV_FIELD(now.front, Window_back_bitmap, uint8_t *);
    if (!second)
        return;
    int next = now.painted != second;
    uint8_t *surface = (&RV_FIELD(now.front, Window_surfaces, uint8_t *))[next];
    now.painted = next ? second : RV_FIELD(now.front, Window_bitmap, uint8_t *);
    RV_FIELD(now.front, Window_draw_bitmap, uint8_t *) = now.painted;
    RV_FIELD(now.front, Window_surface, uint8_t *) = surface;
    const volatile uint8_t *released = surface + DisplaySurface_released;
    for (u32 ms = 0; ms < COMMIT_MS && !*released; ms++)
        NATIVE_CALL(Scheduler_YieldOrDelay)(1);
}

/* Keeps the picture of the canvas above. Apple draws into neither window from here on. */
static int keep_above(const uint8_t *front, const uint8_t *back, u32 bytes)
{
    if (RV_FIELD(front, Bitmap_bits_per_pixel, u32) != 32 ||
        RV_FIELD(back, Bitmap_bits_per_pixel, u32) != 32 ||
        RV_FIELD(front, Bitmap_stride, u32) != RV_FIELD(back, Bitmap_stride, u32) ||
        __builtin_memcmp(&RV_FIELD(front, Bitmap_bounds, const int32_t),
                         &RV_FIELD(back, Bitmap_bounds, const int32_t), 16))
        return 0;
    now.above = NATIVE_CALL(Runtime_OperatorNew)(bytes);
    if (!now.above)
        return 0;
    /* Window_CreateBackBitmap goes on without the pixels when the heap has no room. */
    if (!RV_FIELD(now.front, Window_back_bitmap, void *)) {
        void *room = NATIVE_CALL(Runtime_OperatorNew)(bytes + BITMAP_MORE);
        if (!room) {
            NATIVE_CALL(Runtime_OperatorDelete)(now.above);
            now.above = NULL;
            return 0;
        }
        NATIVE_CALL(Runtime_OperatorDelete)(room);
    }
    now.bytes = bytes;
    __builtin_memcpy(now.above, pixels(front), bytes);
    RV_FIELD(now.front, Window_redraw_held, uint8_t) = 1;
    RV_FIELD(now.back, Window_redraw_held, uint8_t) = 1;
    if (!RV_FIELD(now.front, Window_back_bitmap, void *))
        NATIVE_CALL(Window_CreateBackBitmap)(now.front);
    now.painted = RV_FIELD(now.front, Window_draw_bitmap, uint8_t *);
    return 1;
}

static void paint(const void *layers, int fixed_top, int fixed_bottom)
{
    static const struct offset home = {0, 0};
    const uint8_t *front = RV_FIELD(now.front, Window_draw_bitmap, uint8_t *),
                  *back = RV_FIELD(now.back, Window_draw_bitmap, uint8_t *);
    if (!front || !back)
        return;
    const int32_t *bounds = &RV_FIELD(front, Bitmap_bounds, const int32_t);
    int top = fixed_top - bounds[0], end = RVX_SCREEN_HEIGHT - fixed_bottom;
    if (top < 0)
        top = 0;
    if (end > bounds[2])
        end = bounds[2];
    int width = bounds[3] - bounds[1], height = end - bounds[0] - top;
    u32 stride = RV_FIELD(front, Bitmap_stride, u32) / 4,
        bytes = (u32)(bounds[2] - bounds[0]) * stride * 4;
    if (!now.above && !keep_above(front, back, bytes)) {
        give_up();
        return;
    }
    rvx_display_wait(layers);
    swap();
    u32 first = (u32)top * stride, *out = pixels(now.painted);
    struct rv_move_frame frame = {
        .out = out + first,
        .below = pixels(back) + first,
        .above = now.above + first,
        .width = width,
        .height = height,
        .stride = (int)stride,
        .top = top,
        .progress = progress(),
        .move = &now.move,
    };
    now.painting = 1;
    u32 outer = rvx_enter(now.owner);
    now.move.draw(&frame);
    rvx_leave(outer);
    now.painting = 0;
    NATIVE_CALL(DataCache_CleanRange)(out, now.bytes);
    place(now.front, home, 0);
}

void rvx_layers_pass(const void *layers, int starts, int fixed_top, int fixed_bottom)
{
    if (!now.runs || now.painting)
        return;
    if (now.front != rvx_layer_window(RVX_FRONT_LAYER) ||
        now.back != rvx_layer_window(RVX_FRONT_LAYER + 1)) {
        rvx_layers_end();
    } else if (starts) {
        /* The first picture is still to come: a layer that comes in stays outside. */
        static const struct offset right = {RVX_SCREEN_WIDTH + 1, 0};
        if (!now.drawn)
            place_both(now.entering ? WHOLE : 0, now.entering ? 0 : WHOLE);
        else if (now.entering)
            place(now.front, right, WHOLE);
    } else if (now.drawn) {
        paint(layers, fixed_top, fixed_bottom);
    } else {
        int part = progress();
        place_both(WHOLE - part, part);
    }
}

/* Moves the canvas view of `template` into `layer`. The end action of Apple's animation,
 * which moves nothing, takes it out again. What UI_SlideLayerIn and UI_SlideLayerOut do.
 * Without memory for the layer the view shows or hides at once. */
static uint8_t *enter_layer(u32 template, u32 layer, int in, u32 ms)
{
    void *manager = NATIVE_CALL(UI_GetLayoutManager)();
    void *view = NATIVE_CALL(UI_ResolveTemplateView)(manager, template, NULL);
    ((void (*)(void *, void *, u32, int, int))ADDR_UI_MoveViewToLayer)(manager, view,
                                                                       layer, in, 0);
    uint8_t *window = rvx_layer_window(layer);
    if (!window)
        return NULL;
    void *moves =
        NATIVE_CALL(UI_CreateTransitionAnimation)(manager, NULL, window, ms, 0, 1);
    u32 id = RV_FIELD(moves, Animation_id, u32);
    NATIVE_CALL(AnimationEndAction_ConstructWithWindow)(
        NATIVE_CALL(Runtime_OperatorNew)(AnimationEndAction_bytes), id, view, window,
        in ? AnimationEndKind_DeleteWindow : AnimationEndKind_DeleteWindowAndHide);
    void *scheduler = NATIVE_CALL(AnimationScheduler_Get)();
    ((void (*)(void *, void *))ADDR_AnimationScheduler_Add)(scheduler, moves);
    ((void (*)(void *, u32, u32))ADDR_AnimationScheduler_SetEndFunction)(
        scheduler, id, ADDR_UI_RunAnimationEndAction);
    ((void (*)(void *, const u32 *))ADDR_U32Vector_Append)(
        (uint8_t *)manager + LayoutManager_pending_animations, &id);
    return window;
}

/* Apple's timers of this transition run APPLE_MS. The one that hides the canvas that
 * leaves ends the move. The vector holds pointers to them. */
static void stretch_timers(u32 ms)
{
    uint8_t *manager = NATIVE_CALL(UI_GetLayoutManager)();
    uint8_t ***timers = &RV_FIELD(manager, LayoutManager_pending_timers, uint8_t **);
    for (uint8_t **timer = timers[0]; timer != timers[1]; timer++)
        RV_FIELD(*timer, AnimationTimer_duration_ms, u32) = ms;
}

int rvx_layers_move(uint8_t transition, const struct rv_move *move)
{
    return transition > RV_TRANSITION_INSTANT ||
           (transition == RV_TRANSITION_SLIDE &&
            (move->from || move->curve || move->ms));
}

/* `percent` of the way across the canvas, whose rows between the fixed ones are `rows`. */
static struct offset offset(int x, int y, int rows)
{
    return (struct offset){(int16_t)(x * RVX_SCREEN_WIDTH / 100),
                           (int16_t)(y * rows / 100)};
}

/* Toward the edge `from`, or away from it with less than 0. */
static struct offset toward(uint8_t from, int percent, int rows)
{
    if (from == RV_EDGE_LEFT || from == RV_EDGE_TOP)
        percent = -percent;
    return from == RV_EDGE_BOTTOM || from == RV_EDGE_TOP ? offset(0, percent, rows)
                                                         : offset(percent, 0, rows);
}

void rvx_layers_begin(const struct frame *opened, int entering, u32 above, u32 below,
                      int rows)
{
    const struct rv_move *move = &opened->move;
    uint8_t kind = opened->transition;
    rvx_layers_end();
    now.move = *move;
    now.owner = rvx_drawer(opened);
    now.entering = (uint8_t)entering;
    now.drawn = kind == RV_TRANSITION_DRAWN;
    now.started = 0;
    now.below_in_front = kind == RV_TRANSITION_UNCOVER ||
                         (kind == RV_TRANSITION_OFFSETS && move->below_in_front);
    if (kind == RV_TRANSITION_OFFSETS) {
        now.in = offset(move->above.x, move->above.y, rows);
        now.out = offset(move->below.x, move->below.y, rows);
    } else {
        now.in = toward(move->from,
                        kind == RV_TRANSITION_UNCOVER || now.drawn ? 0 : 100, rows);
        now.out = toward(move->from,
                         kind == RV_TRANSITION_COVER || now.drawn ? 0
                         : kind == RV_TRANSITION_PARALLAX         ? -33
                                                                  : -100,
                         rows);
    }
    /* A layer starts in the corner. A refresh with an earlier commit would show it. */
    rvx_display_wait(RV_FIELD(rvx_layer_window(0), Window_display, void *));
    u32 ms = duration(move);
    u32 front = now.below_in_front ? below : above,
        back = now.below_in_front ? above : below;
    now.back = enter_layer(back, RVX_FRONT_LAYER + 1, (back == above) == entering, ms);
    now.front = enter_layer(front, RVX_FRONT_LAYER, (front == above) == entering, ms);
    now.runs = 1;
    if (!now.front || !now.back)
        give_up();
    else if (!now.drawn)
        place_both(entering ? WHOLE : 0, entering ? 0 : WHOLE);
    stretch_timers(ms);
}
