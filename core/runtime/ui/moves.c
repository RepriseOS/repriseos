/* SPDX-License-Identifier: GPL-3.0-only */

/* A canvas over a canvas. Each canvas has its layout twice, over the two canvas
 * templates (native_clones.c). The one that opens takes the template that is free,
 * so the two move past each other, also two copies of one declaration. A third
 * template draws the rows that stay still over both (canvas.c). */

#include "pages.h"
#include "screens.h"
#include "runtime/hooks/core_sites.h"
#include "rv_sites.h"

struct canvases rvx_canvases;

void rvx_canvas_leaves(void)
{
    rvx_canvases.fixed_top = rvx_canvases.fixed_bottom = 0;
    core_templates_hide_background(0);
}

int rvx_canvas_shows(const struct frame *f, u32 layout)
{
    int slot = core_canvas_slot(layout);
    return slot >= 0 && rvx_canvases.in[slot] == f;
}

void rvx_canvas_forget(const struct frame *f)
{
    for (unsigned i = 0; i < 2; i++)
        if (rvx_canvases.in[i] == f)
            rvx_canvases.in[i] = NULL;
}

/* The display changes layers at a refresh. At the start of a move the body of the root
 * window's picture turns transparent, and the two canvases show in layers below it.
 * Window_SwapBuffers then copies that picture into the buffer still on display, before
 * those layers are on: the body is black for up to a refresh. Its wait for the display
 * (DisplaySurface_WaitReleased) returns at once after a refresh without a change. The
 * first copy of a move waits until the UI task has committed the layers after the frame
 * and the display shows them. */
static uint8_t starts;
/* The canvas that comes in may have drawn text without its new characters. */
static uint8_t first_text;

/* The move on screen. The next one sets rvx_canvases before this one ends. */
static struct {
    int fixed_top, fixed_bottom;
    uint8_t runs;
} move_now;

static struct {
    void *to;
    const void *from;
    u32 bytes;
} late_copy;

static u32 copy_frame(u32 to, u32 from, u32 bytes, const void *next)
{
    if (rvx_layers.runs && rvx_moves_library()->paints(to))
        return to; /* the next picture replaces every pixel */
    uint8_t *window = starts ? rvx_layer_window(0) : NULL;
    uint8_t *drawn = window ? RV_FIELD(window, Window_draw_bitmap, uint8_t *) : NULL;
    if (!drawn || RV_FIELD(drawn, Bitmap_pixels, u32) != to)
        return rvx_next(next, to, from, bytes, 0, 0, 0);
    starts = 0;
    late_copy.to = (void *)to;
    late_copy.from = (const void *)from;
    late_copy.bytes = bytes;
    return to;
}

/* The original: Firmware Fixes copies the whole frame after a swap it missed. It returns
 * with a plain move to pc, so only ARM code can call it. */
static __attribute__((noinline)) PATCH_ARM void copy_late(void)
{
    NATIVE_CALL(Runtime_Memcpy_thunk)(late_copy.to, late_copy.from, late_copy.bytes);
    late_copy.bytes = 0;
}

/* The window of the canvas that stays. */
static uint8_t *canvas_window(void)
{
    void *manager = NATIVE_CALL(UI_GetLayoutManager)();
    void *view = NATIVE_CALL(UI_ResolveTemplateView)(
        manager, core_canvas_template(rvx_canvases.shown), NULL);
    return view ? NATIVE_CALL(View_GetWindow)(view) : NULL;
}

/* GraniteLayerManager_Update sets `committed` when a layer changed. It goes when the
 * display shows the change. */
static u32 commit(u32 layers, const void *next)
{
    if (first_text) {
        first_text = starts;
        /* Behind Apple's title bar a canvas has no text. */
        const struct frame *f = rvx_canvases.in[rvx_canvases.shown];
        int own = f && f->screen->canvas.full_screen;
        rvx_layers_complete_text(canvas_window(), own ? move_now.fixed_top : 0,
                                 own ? move_now.fixed_bottom : 0);
    }
    if (rvx_layers.runs)
        rvx_moves_library()->pass((const void *)layers, starts, move_now.fixed_top,
                                  move_now.fixed_bottom);
    u32 result = rvx_next(next, layers, 0, 0, 0, 0, 0);
    if (!late_copy.bytes)
        return result;
    rvx_display_wait((const void *)layers);
    copy_late();
    return result;
}

void rvx_moves_bind(void)
{
    /* First: Firmware Fixes copies parts of a frame without a call to the next. */
    static const struct rvx_hook hooks[] = {
        {RV_SITE_Window_SwapBuffers_CopyFrame_branch, (u32)copy_frame, INT16_MIN,
         RV_HOOK_MODE_FILTER, 0},
        {RV_CORE_SITE_UI_RunMessageLoop_CommitLcd_call, (u32)commit, 0,
         RV_HOOK_MODE_FILTER, 0},
    };
    for (u32 i = 0; i < sizeof hooks / sizeof *hooks; i++)
        rvx_bind_core(&hooks[i]);
}

/* The shadow of Apple's title bar lies over the first rows of the canvas. */
enum { BAR_SHADOW = 4 };

/* Puts `in` below what `out` has: black with an alpha, or nothing. */
static void copy_under(u32 *out, const u32 *in, int width)
{
    for (int x = 0; x < width; x++) {
        u32 shadow = out[x] >> 24, c = in[x];
        if (!shadow)
            out[x] = c;
        else if (shadow < 255) /* rounded as Apple's own drawing of the shadow */
            out[x] = (c | 0xff000000) - (((c & 0xff00ff) * shadow >> 8) & 0xff00ff) -
                     (((c & 0xff00) * shadow >> 8) & 0xff00);
    }
}

/* The end of a move deletes the windows of the two canvases, and their layers go off
 * before the root window has drawn the canvas that stays. Its last picture goes into
 * the root window's shown one first. Before the first frame of the move the windows are
 * empty, and the root window still shows the canvas before. */
static void keep_picture(void)
{
    if (!move_now.runs || starts)
        return;
    void *manager = NATIVE_CALL(UI_GetLayoutManager)();
    /* While another move interrupts this one, rvx_canvases already names its canvas. */
    int slot = core_canvas_slot(RV_FIELD(manager, LayoutManager_layout, u32));
    if (slot < 0)
        return;
    void *view =
        NATIVE_CALL(UI_ResolveTemplateView)(manager, core_canvas_template(slot), NULL);
    uint8_t *window = view ? NATIVE_CALL(View_GetWindow)(view) : NULL,
            *root = rvx_layer_window(0);
    uint8_t *from = window && window != root ? rvx_shown_bitmap(window) : NULL,
            *to = root ? rvx_shown_bitmap(root) : NULL;
    if (!from || !to || RV_FIELD(from, Bitmap_bits_per_pixel, u32) != 32 ||
        RV_FIELD(to, Bitmap_bits_per_pixel, u32) != 32)
        return;
    const int32_t *bounds = &RV_FIELD(from, Bitmap_bounds, const int32_t);
    /* Where the move ends, also for one another key interrupts on its way. */
    int32_t x = bounds[1], y = bounds[0], width = bounds[3] - x, height = bounds[2] - y;
    if (x || y < 0 || width > RVX_SCREEN_WIDTH || y + height > RVX_SCREEN_HEIGHT)
        return;
    int32_t bottom = RVX_SCREEN_HEIGHT - move_now.fixed_bottom;
    move_now.runs = 0;
    for (int32_t row = 0; row < height; row++) {
        if (y + row < move_now.fixed_top || y + row >= bottom)
            continue;
        uint8_t *out = RV_FIELD(to, Bitmap_pixels, uint8_t *) +
                       (u32)(y + row) * RV_FIELD(to, Bitmap_stride, u32);
        const u32 *in = (const u32 *)(RV_FIELD(from, Bitmap_pixels, const uint8_t *) +
                                      (u32)row * RV_FIELD(from, Bitmap_stride, u32));
        if (y + row < move_now.fixed_top + BAR_SHADOW)
            copy_under((u32 *)out, in, width);
        else
            __builtin_memcpy(out, in, (u32)width * 4);
        NATIVE_CALL(DataCache_CleanRange)(out, (u32)width * 4);
    }
}

static PATCH_ARM void move_ends(u32 id)
{
    const struct rvx_moves_calls *moves = rvx_moves_library();
    if (moves)
        moves->end();
    keep_picture();
    NATIVE_CALL(UI_RunAnimationEndAction)(id);
}

/* The scheduler is an Array of animation pointers. The animations of the move are those
 * with Apple's end action. One without keeps its own end. */
static void watch_ends(void)
{
    uint8_t *scheduler = NATIVE_CALL(AnimationScheduler_Get)();
    u32 count = RV_FIELD(scheduler, Array_count, u32);
    for (u32 i = 0; i < count; i++) {
        uint8_t *animation = NULL;
        RV_METHOD(scheduler, Array_get_method,
                  int (*)(void *, u32, uint8_t **))(scheduler, i, &animation);
        if (animation && RV_FIELD(animation, Animation_end_function, u32) ==
                             ADDR_UI_RunAnimationEndAction)
            RV_FIELD(animation, Animation_end_function, u32) = (u32)move_ends;
    }
}

/* A canvas shows its layout. Over another canvas, on a push and on a pop, it
 * takes the layout whose template is not on screen, and the two move as the
 * canvas that opened asked for. */
PATCH_ARM void rvx_canvas_show_layout(void *controller, u32 layout, int entering,
                                      int pushes, u32 reason)
{
    typedef void (*Show)(void *, u32, int, int, u32);
    Show stock = ((const Show *)ADDR_ResourceScreenController_vtable)
        [ResourceScreenController_show_layout_method / 4];
    struct frame *f = rvx_frame_of(controller);
    /* While the controller activates it only keeps the number. */
    if (!f || !f->native ||
        RV_FIELD(controller, ResourceScreenController_activating, uint8_t)) {
        stock(controller, layout, entering, pushes, reason);
        return;
    }
    void *manager = NATIVE_CALL(UI_GetLayoutManager)();
    uint16_t *saved = &RV_FIELD(manager, LayoutManager_saved_transition, uint16_t);
    u32 before = RV_FIELD(manager, LayoutManager_layout, u32),
        first = f->native->id + 1;
    int bare = layout == f->native->id + CORE_REVEAL_LAYOUT;
    int from = core_canvas_slot(before), to = from < 0 ? 0 : from;
    struct frame *old =
        from < 0 || rvx_canvases.in[from] == f ? NULL : rvx_canvases.in[from];
    if (from >= 0 && rvx_canvases.in[from] != f)
        to = !from;
    if (bare)
        to = 0;
    rvx_canvases.in[to] = f;
    if (*saved != Transition_Hidden)
        rvx_canvases.shown = (uint8_t)to;
    if (!bare)
        layout = to ? f->native->id + CORE_CANVAS_SECOND : first;
    /* A canvas that still reveals itself has no background in its layout. */
    int moves = old && !bare && before != old->native->id + CORE_REVEAL_LAYOUT &&
                (!*saved || *saved == Transition_ScreenPush) &&
                !old->screen->canvas.full_screen == !f->screen->canvas.full_screen;
    const struct frame *opened = entering ? f : old;
    if (!moves || opened->transition == RV_TRANSITION_INSTANT) {
        if (moves)
            *saved = Transition_Instant;
        stock(controller, layout, entering, pushes, reason);
        return;
    }
    const struct screen *o = old->screen, *n = f->screen;
    int full = n->canvas.full_screen;
    rvx_canvases.fixed_top = !full ? RVX_TITLE_BAR
                             : o->canvas.fixed_top == n->canvas.fixed_top
                                 ? n->canvas.fixed_top
                                 : 0;
    rvx_canvases.fixed_bottom = full && o->canvas.fixed_bottom == n->canvas.fixed_bottom
                                    ? n->canvas.fixed_bottom
                                    : 0;
    core_templates_hide_background(1);
    /* InstanceStyle_ListSlide enters from the right and leaves to the left on a push,
     * the other way round on a pop: Apple's list over list. The new one is in layer
     * 1, the old in layer 2. */
    int16_t old_styles[2] = {-1, InstanceStyle_ListSlide},
            new_styles[2] = {InstanceStyle_ListSlide, -1};
    int layers = rvx_layers_move(opened->transition, &opened->move);
    if (layers) {
        old_styles[1] = InstanceStyle_InPlaceAfterSlides;
        new_styles[0] = InstanceStyle_InPlace;
    }
    u32 old_view = core_canvas_template(from), new_view = core_canvas_template(to);
    core_clone_swap_styles(before, old_view, old_styles);
    core_clone_swap_styles(layout, new_view, new_styles);
    uint16_t *own = &RV_FIELD(controller,
                              ResourceScreenController_screen_definition +
                                  ScreenDefinition_transition,
                              uint16_t);
    uint16_t kept = *own, wanted = *saved;
    *own = *saved = Transition_Standard;
    stock(controller, layout, entering, pushes, reason);
    *own = kept;
    core_clone_swap_styles(before, old_view, old_styles);
    core_clone_swap_styles(layout, new_view, new_styles);
    if (RV_FIELD(manager, LayoutManager_layout, u32) != layout) {
        /* Apple shows nothing on the way to a screen further down. */
        *saved = wanted;
        rvx_canvas_leaves();
        return;
    }
    if (layers)
        rvx_moves_library()->begin(opened, entering, entering ? new_view : old_view,
                                   entering ? old_view : new_view,
                                   RVX_SCREEN_HEIGHT - rvx_canvases.fixed_top -
                                       rvx_canvases.fixed_bottom);
    starts = first_text = move_now.runs = 1;
    move_now.fixed_top = rvx_canvases.fixed_top;
    move_now.fixed_bottom = rvx_canvases.fixed_bottom;
    watch_ends();
    /* Two copies of one screen share the title's source: it is read again. */
    rvx_native_notify(f->native->id + 2);
}
