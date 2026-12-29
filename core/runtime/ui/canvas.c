/* SPDX-License-Identifier: GPL-3.0-only */
/* Canvas screens: the view and controller classes they use and their
 * ticks. */

#include "screens.h"
#include "pages.h"
#include "canvas_clock.h"
#include "runtime/services/ui_timer.h"
#include "osos.h"
#include "rv_sites.h"
#include "reprise.h"

/* Canvas ticks: one timer for the canvas on top, armed for one period at a
 * time. A canvas that leaves the top gets no tick after the next fire. */
enum { LCD_OFF_POLL_MS = 250 };

static void canvas_tick(struct rvx_ui_timer *);
static struct rvx_ui_timer tick_timer = {.fired = canvas_tick};
static struct frame *ticking;
static struct canvas_clock tick_clock;
extern volatile u32 reprise_sleep_count;

/* The canvas the tick is for: open, on top, settled and uncovered. */
static struct frame *tick_target(void)
{
    struct frame *f = rvx_shown();
    if (!f || f != ticking || f->ctx.leaving ||
        f->screen->kind != RV_SCREEN_KIND_CANVAS || !f->settled || f->covered ||
        !f->ctx.controller || !f->screen->canvas.tick || !f->tick_ms)
        return NULL;
    return f;
}

static void canvas_tick(struct rvx_ui_timer *timer)
{
    /* Resume outside activate: settled may itself push another screen. */
    struct frame *f = ticking;
    if (f && f->push_wait == PUSH_RESUME) {
        ticking = NULL;
        if (f == rvx_shown() && !f->leaving && !f->covered)
            rvx_advance_push(f, f->ctx.controller, PUSH_RESUME);
        return;
    }
    f = tick_target();
    if (!f) {
        ticking = NULL;
        return;
    }
    int off = *(const volatile u32 *)ADDR_Lcd_powered_off != 0;
    u32 elapsed;
    int deliver = canvas_elapsed(&tick_clock, NATIVE_CALL(Clock_GetMicroseconds)(),
                                 reprise_sleep_count, off, &elapsed);
    rvx_ui_timer_start(timer, off ? LCD_OFF_POLL_MS : f->tick_ms);
    if (deliver)
        f->screen->canvas.tick(&f->ctx, elapsed);
}

void rvx_canvas_start_tick(struct frame *f)
{
    if (!f->screen->canvas.tick || !f->tick_ms)
        return;
    ticking = f;
    tick_clock = (struct canvas_clock){NATIVE_CALL(Clock_GetMicroseconds)(),
                                       reprise_sleep_count, 0};
    rvx_ui_timer_start(&tick_timer, f->tick_ms);
}

int rv_ui_tick_set(rv_extension_handle self, uint32_t ms)
{
    struct frame *f = rvx_shown();
    if (!f || f->leaving || f->ctx.leaving || f->screen->kind != RV_SCREEN_KIND_CANVAS ||
        !f->screen->canvas.tick || rvx_drawer(f) != (Pkg *)self)
        return RV_NOT_FOUND;
    if (ms > UINT16_MAX)
        return RV_BAD_ARGUMENT;
    if (f->tick_ms == ms)
        return RV_OK;
    f->tick_ms = (uint16_t)ms;
    /* `settled` and `uncovered` start the tick of a canvas that waits for them. */
    if (!f->settled || f->covered || f->push_wait)
        return RV_OK;
    if (ms)
        rvx_canvas_start_tick(f);
    else
        rvx_canvas_stop_tick(f);
    return RV_OK;
}

void rvx_canvas_stop_tick(const struct frame *f)
{
    if (ticking == f)
        ticking = NULL;
}

/* Apple's main loop passes about every 33 ms while something moves. */
enum { STOCK_PASS_MS = 33 };

int rv_ui_smooth_motion_active(void)
{
    if (*(const volatile uint8_t *)ADDR_Backlight_state == BacklightState_Off)
        return 0;
    if (rvx_layers_run())
        return 1; /* a move is short: it needs no switch */
    const struct frame *f = tick_target();
    return f && f->tick_ms < STOCK_PASS_MS &&
           rvx_drawer(f)->smooth_motion == REPRISE_SWITCH_ON;
}

/* Draws rows `from` to `to` of the screen, those the window repaints of them. */
static void draw_rows(void *view, struct frame *f, int from, int to)
{
    int full = f->screen->canvas.full_screen;
    if (from < to && from < RVX_TITLE_BAR && !full) {
        /* Behind Apple's title bar the canvas has only its background. */
        int end = to < RVX_TITLE_BAR ? to : RVX_TITLE_BAR;
        if (end < to)
            draw_rows(view, f, end, to);
        to = end;
    }
    if (from >= to)
        return;
    u32 context[GraphicsContext_bytes / 4];
    int32_t bounds[4];
    osos_graphics_construct(context);
    osos_view_bind_graphics(view, context);
    int32_t *clip = (int32_t *)context + GraphicsContext_clip_top / 4;
    int origin = ((const int32_t *)context)[GraphicsContext_origin_y / 4];
    if (clip[0] < from + origin)
        clip[0] = from + origin;
    if (clip[2] > to + origin)
        clip[2] = to + origin;
    if (clip[0] >= clip[2])
        return;
    osos_view_local_rect(view, bounds);
    bounds[0] += full ? 0 : RVX_TITLE_BAR;
    rvx_begin_draw(context, bounds);
    struct frame *outer = rvx_drawing;
    rvx_drawing = f;
    rvx_paint_background(full ? 0 : RVX_TITLE_BAR);
    if (full || from >= RVX_TITLE_BAR)
        f->screen->canvas.draw(&f->ctx, bounds[3] - bounds[1], bounds[2] - bounds[0]);
    rvx_end_draw();
    rvx_drawing = outer;
}

static PATCH_ARM void draw(void *view, void *arg, const int32_t *clip)
{
    /* A popped canvas draws again, into the copy that moves out. */
    u32 id = RV_FIELD(view, View_id, u32), over = core_template_built(CORE_TEMPLATE_DRAWN);
    if (over && id == over + 1) {
        const struct rvx_pages_calls *pages = rvx_pages_library();
        struct frame *drawn = pages ? pages->drawn_frame() : NULL;
        if (drawn)
            draw_rows(view, drawn, 0, RVX_SCREEN_HEIGHT);
        return;
    }
    int slot = id == core_canvas_built(0) + 1 ? 0 : id == core_canvas_built(1) + 1 ? 1 : -1;
    struct frame *f = rvx_canvases.in[slot < 0 ? rvx_canvases.shown : slot];
    if (!f || f->released || !f->screen->canvas.draw) {
        typedef void (*Draw)(void *, void *, const int32_t *);
        if (slot >= 0)
            ((const Draw *)ADDR_View_vtable)[View_draw_method / 4](view, arg, clip);
        return;
    }
    if (slot >= 0) {
        if (f->ctx.controller)
            f->view = view;
        draw_rows(view, f, rvx_canvases.fixed_top,
                  RVX_SCREEN_HEIGHT - rvx_canvases.fixed_bottom);
        return;
    }
    draw_rows(view, f, 0, rvx_canvases.fixed_top);
    draw_rows(view, f, RVX_SCREEN_HEIGHT - rvx_canvases.fixed_bottom, RVX_SCREEN_HEIGHT);
}

/* What the running draw callback asked for: the firmware clears the window's
 * dirty rectangle when the draw ends. Empty while the top is not above the
 * bottom. */
static int32_t next_draw[4];

void rvx_invalidate(const int32_t *rect)
{
    if (!rvx_drawing) {
        osos_ui_invalidate_rect(rect);
        return;
    }
    int empty = next_draw[0] >= next_draw[2];
    for (unsigned i = 0; i < 4; i++)
        if (empty || (i < 2 ? rect[i] < next_draw[i] : rect[i] > next_draw[i]))
            next_draw[i] = rect[i];
}

u32 rvx_ui_pass;

void rvx_canvas_drawn(void)
{
    rvx_ui_pass++;
    const struct rvx_pages_calls *pages = rvx_pages_library();
    if (pages)
        pages->drawn_pass();
    if (rvx_build_wanted_glyphs())
        osos_ui_invalidate_rect(
            (const int32_t[]){0, 0, RVX_SCREEN_HEIGHT, RVX_SCREEN_WIDTH});
    if (next_draw[0] >= next_draw[2])
        return;
    osos_ui_invalidate_rect(next_draw);
    next_draw[2] = next_draw[0];
}

/* Copies of Apple's vtables with their C++ prefix; objects point past it. */
#define VTABLE_PREFIX (CxxVtable_prefix_bytes / 4)
static uintptr_t view_table[(CxxVtable_prefix_bytes + View_vtable_bytes) / 4],
    controller_table[(CxxVtable_prefix_bytes + ResourceScreenController_vtable_bytes) /
                     4];

static PATCH_ARM void *create_view(void *owner, void *parent, void *target,
                                   const void *desc)
{
    (void)owner;
    u32 opts[View_options_bytes / 4];
    for (unsigned i = 0; i < sizeof opts / 4; i++)
        opts[i] = 0;
    osos_view_init_options(desc, opts);
    void *v = osos_view_construct(osos_cpp_new(View_bytes), parent, target, opts);
    if (v)
        *(uintptr_t **)v = view_table + VTABLE_PREFIX;
    return v;
}

/* The styles between the canvas's template and those of Now Playing or a
 * context menu leave gaps while they run, and a list comes in from the left.
 * The whole screen slides instead. A canvas that reveals itself stays still in
 * a layer as it leaves (native_clones.c), which would cover the copy that
 * slides: it hides at once for this push. Between Now Playing and a canvas of
 * the full-screen kind UI_TransitionToLayout always takes the styles. */
u32 rvx_slide_begin(int leaving)
{
    void *manager = NATIVE_CALL(UI_GetLayoutManager)();
    uint16_t *saved = &RV_FIELD(manager, LayoutManager_saved_transition, uint16_t);
    uint8_t kind = RV_FIELD(manager, LayoutManager_kind, uint8_t);
    if (*saved || (!leaving && kind != LayoutKind_NowPlaying && kind != LayoutKind_List))
        return 0;
    *saved = Transition_ScreenPush;
    if (!leaving || kind != LayoutKind_CoverFlow)
        return 1;
    u32 layout = RV_FIELD(manager, LayoutManager_layout, u32);
    core_clone_set_style(layout, core_canvas_template(core_canvas_slot(layout)),
                         InstanceStyle_StillLayer2, InstanceStyle_InPlace);
    return layout;
}

void rvx_slide_end(u32 slides)
{
    if (!slides)
        return;
    uint16_t *saved = rvx_saved_transition();
    if (*saved == Transition_ScreenPush)
        *saved = Transition_Standard;
    if (slides != 1)
        core_clone_set_style(slides, core_canvas_template(core_canvas_slot(slides)),
                             InstanceStyle_StillLayer2, InstanceStyle_StillLayer2);
}

/* Now Playing's cover joins the window as it leaves, except for a screen of
 * Cover Flow's kind, which goes on using the cover's layer. A canvas that
 * reveals itself has that kind and does not: the cover would stay behind it. */
static PATCH_ARM void cover_leaves(void *view, u32 kind)
{
    const struct frame *f = rvx_shown();
    if (kind == LayoutKind_CoverFlow && f && f->screen->kind == RV_SCREEN_KIND_CANVAS &&
        f->ctx.controller == rvx_top_controller())
        kind = LayoutKind_FullScreen;
    NATIVE_CALL(GLAlbumArtView_LeaveOwnLayer)(view, kind);
}

/* A covered canvas whose controller is active again shows again. */
static PATCH_ARM u32 canvas_activate(void *controller, u32 entering)
{
    typedef u32 (*Activate)(void *, u32);
    const Activate *canvas = (const Activate *)ADDR_ResourceScreenController_vtable;
    struct frame *f = rvx_frame_of(controller);
    u32 slides = f && f->covered && !f->leaving ? rvx_slide_begin(0) : 0;
    u32 result = canvas[ScreenController_activate_method / 4](controller, entering);
    rvx_slide_end(slides);
    f = rvx_frame_of(controller);
    if (!f || !f->covered || f->leaving || f->ctx.leaving)
        return result;
    if (f->stock_above == STOCK_SLIDESHOW)
        rvx_pages_library()->slideshow_ended(f, 0);
    f->covered = f->stock_above = 0;
    if (f->pop_pending)
        rvx_pop_later(f);
    rvx_forget_missing_bitmaps(&f->bitmaps);
    if (f->screen->canvas.uncovered)
        f->screen->canvas.uncovered(&f->ctx);
    if (rvx_frame_of(controller) != f || f->leaving || f->covered)
        return result;
    if (f->push_wait == PUSH_RESUME) {
        ticking = f;
        rvx_ui_timer_start(&tick_timer, 1);
    } else if (f->settled) {
        rvx_canvas_start_tick(f);
    }
    return result;
}

static PATCH_ARM void *create_controller(const char *name, u32 screen, u32 layout,
                                         u32 transition)
{
    void *c = osos_controller_create_screen(name, screen, layout, transition);
    if (c)
        *(uintptr_t **)c = controller_table + VTABLE_PREFIX;
    return c;
}

static __attribute__((noinline, noclone)) void
copy_methods(uintptr_t *dest, const uintptr_t *src, unsigned count)
{
    while (count--)
        *dest++ = *src++;
}

/* The system UI consumes the hold switch before any screen controller sees
 * it; the top canvas screen receives it as input kind 3 afterwards. */
static u32 hold_changed(u32 system, u32 locked, const void *next)
{
    u32 result = rvx_next(next, system, locked, 0, 0, 0, 0);
    struct frame *f = rvx_shown();
    if (f && !f->ctx.leaving && f->screen->kind == RV_SCREEN_KIND_CANVAS &&
        f->screen->canvas.input) {
        struct input in = {.kind = RV_INPUT_KIND_HOLD_SWITCH, .delta = !!locked};
        f->screen->canvas.input(&f->ctx, &in);
    }
    return result;
}

static const struct rvx_hook hold_hook = {RV_SITE_SystemUI_HandleHoldChange_call,
                                          (u32)hold_changed, 0, RV_HOOK_MODE_FILTER, 0};

/* Whether NowPlayingModel_HandleIdleTimer may open Now Playing over the screen. Apple's
 * screen behind the canvas answers for it: the idle clock and the notes refuse. */
static PATCH_ARM int allows_idle_jump(void *controller)
{
    const struct frame *f = rvx_frame_of(controller);
    void *c = f ? f->stock_controller : NULL;
    return !c ||
           RV_METHOD(c, ScreenController_allows_idle_jump_method, int (*)(void *))(c);
}

void rvx_register_controller(void)
{
    copy_methods(view_table,
                 (const uintptr_t *)(ADDR_View_vtable - CxxVtable_prefix_bytes),
                 sizeof view_table / sizeof *view_table);
    copy_methods(controller_table,
                 (const uintptr_t *)(ADDR_ResourceScreenController_vtable -
                                     CxxVtable_prefix_bytes),
                 sizeof controller_table / sizeof *controller_table);
    view_table[VTABLE_PREFIX + View_draw_method / 4] = (uintptr_t)draw;
    controller_table[VTABLE_PREFIX + ScreenController_event_method / 4] =
        (uintptr_t)rvx_screen_event;
    controller_table[VTABLE_PREFIX + ScreenController_destroy_method / 4] =
        (uintptr_t)rvx_screen_destroy;
    controller_table[VTABLE_PREFIX + ScreenController_deactivate_method / 4] =
        (uintptr_t)rvx_screen_deactivate;
    controller_table[VTABLE_PREFIX + ScreenController_activate_method / 4] =
        (uintptr_t)canvas_activate;
    controller_table[VTABLE_PREFIX + ScreenController_allows_idle_jump_method / 4] =
        (uintptr_t)allows_idle_jump;
    controller_table[VTABLE_PREFIX + ResourceScreenController_show_layout_method / 4] =
        (uintptr_t)rvx_canvas_show_layout;
    RV_FIELD(ADDR_GLAlbumArtView_vtable, View_leave_layer_method, uintptr_t) =
        (uintptr_t)cover_leaves;
    osos_register_view_factory(CORE_VIEW_CANVAS, create_view);
    osos_ui_register_controllers(osos_controller_registry(), CORE_CANVAS_FACTORY, NULL,
                                 create_controller);
    rvx_bind_core(&hold_hook);
    rvx_moves_bind();
}
