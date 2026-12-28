/* SPDX-License-Identifier: GPL-3.0-only */
/* Canvas screens: the view and controller classes they use, their ticks and
 * the last draw of one that closes. */

#include "screens.h"
#include "canvas_clock.h"
#include "osos.h"
#include "rv_sites.h"

/* The canvas popped last, until the next push or its retirement. A pop
 * deactivates the controller before the transition draws the leaving screen
 * once more, into the copy that slides out. The status bar's children then
 * leave on layers of their own, and the strip they uncover draws the
 * background again; the frame keeps its bitmaps for that until it retires. */
static struct frame *popped_canvas;
static uint8_t popped_waiting; /* popped_canvas's `closed` has not run yet */

/* Runs the popped canvas's `closed` once. */
static void canvas_closed(void)
{
    if (popped_canvas && popped_waiting) {
        popped_waiting = 0;
        rvx_screen_closed(popped_canvas);
    }
}

void rvx_canvas_drop(void)
{
    canvas_closed();
    popped_canvas = NULL;
}

/* The controller of `f` is gone. Its last draw, a later push or canvas pop, or
 * its retirement runs `closed`. */
void rvx_canvas_popped(struct frame *f)
{
    rvx_canvas_drop();
    popped_canvas = f;
    popped_waiting = 1;
}

void rvx_canvas_retiring(void)
{
    if (popped_canvas && popped_canvas->retiring == 1)
        rvx_canvas_drop();
}

/* Canvas ticks: one timer for the canvas on top, armed for one period at a
 * time. A canvas that leaves the top gets no tick after the next fire. */
enum { LCD_OFF_POLL_MS = 250 };
static struct {
    const void *vtable;
} ticker;
static u32 tick_timer[EventTimer_bytes / 4];
static uint8_t tick_ready;
static struct frame *ticking;
static struct canvas_clock tick_clock;
extern volatile u32 cfw_sleep_count;

/* The canvas the tick is for: open, on top, settled and uncovered. */
static struct frame *tick_target(void)
{
    struct frame *f = rvx_shown();
    if (!f || f != ticking || f->screen->kind != RV_SCREEN_KIND_CANVAS || !f->settled ||
        f->covered || !f->ctx.controller || !f->screen->canvas.tick ||
        !f->screen->canvas.tick_ms)
        return NULL;
    return f;
}

static void arm_tick(u32 ms)
{
    if (!tick_ready) {
        typedef void (*TimerInit)(void *, void *, u32, void *);
        ((TimerInit)ADDR_UI_InitializeEventTimer)(&ticker, tick_timer, ms, NULL);
        tick_ready = 1;
    }
    if (((int (*)(void *))ADDR_Timer_IsRunning)(tick_timer))
        ((TimerOp)ADDR_Timer_Stop)(tick_timer);
    ((void (*)(void *, u32))ADDR_Timer_SetPeriod)(tick_timer, ms);
    ((TimerOp)ADDR_Timer_Start)(tick_timer);
}

static PATCH_ARM u32 canvas_tick(void *self, const uint8_t *event)
{
    (void)self;
    if (!event || RV_FIELD(event, Event_kind, u32) != Event_Timer)
        return 0;
    /* A fire queued before rvx_canvas_start_tick armed the timer again belongs
     * to the old period. */
    if (((int (*)(void *))ADDR_Timer_IsRunning)(tick_timer))
        return 1;
    /* Resume outside activate: settled may itself push another screen. */
    struct frame *f = ticking;
    if (f && f->push_wait == PUSH_RESUME) {
        ticking = NULL;
        if (f == rvx_shown() && !f->leaving && !f->covered)
            rvx_advance_push(f, f->ctx.controller, PUSH_RESUME);
        return 1;
    }
    f = tick_target();
    if (!f) {
        ticking = NULL;
        return 1;
    }
    int off = *(const volatile u32 *)ADDR_Lcd_powered_off != 0;
    u32 elapsed;
    int deliver = canvas_elapsed(&tick_clock, NATIVE_CALL(Clock_GetMicroseconds)(),
                                 cfw_sleep_count, off, &elapsed);
    arm_tick(off ? LCD_OFF_POLL_MS : f->screen->canvas.tick_ms);
    if (deliver)
        f->screen->canvas.tick(&f->ctx, elapsed);
    return 1;
}

static const void *const tick_vtable[EventRecipient_event_method / 4 + 1] = {
    [EventRecipient_event_method / 4] = canvas_tick};

void rvx_canvas_start_tick(struct frame *f)
{
    if (!f->screen->canvas.tick || !f->screen->canvas.tick_ms)
        return;
    ticker.vtable = tick_vtable;
    ticking = f;
    tick_clock = (struct canvas_clock){NATIVE_CALL(Clock_GetMicroseconds)(),
                                       cfw_sleep_count, 0};
    arm_tick(f->screen->canvas.tick_ms);
}

void rvx_canvas_stop_tick(const struct frame *f)
{
    if (ticking == f)
        ticking = NULL;
}

static PATCH_ARM void draw(void *view, void *arg, const int32_t *clip)
{
    /* Canvas screens share the template's two views, the canvas and the strip
     * behind the title bar. A transition draws each screen through them in
     * turn, with the views bound to that screen's sources: the bound property
     * names the canvas. A popped canvas draws once more, into the copy that
     * slides out; after its `closed` only its background is painted. */
    int strip = RV_FIELD(view, View_id, u32) == core_template(CORE_TEMPLATE_CANVAS) + 2;
    struct frame *f = rvx_owner_of(RV_FIELD(view, View_property, u32));
    if (f && f->screen->kind != RV_SCREEN_KIND_CANVAS)
        f = NULL;
    int full = f && f->screen->canvas.full_screen;
    int leaving = f && !f->ctx.controller;
    int waiting = leaving && f == popped_canvas && popped_waiting;
    if (f && !leaving && !strip)
        f->view = view;
    if (!f || !f->screen->canvas.draw) {
        typedef void (*Draw)(void *, void *, const int32_t *);
        ((const Draw *)ADDR_View_vtable)[View_draw_method / 4](view, arg, clip);
        return;
    }
    u32 context[GraphicsContext_bytes / 4];
    int32_t bounds[4];
    osos_graphics_construct(context);
    osos_view_bind_graphics(view, context);
    osos_view_local_rect(view, bounds);
    /* A full-screen canvas draws through both views with its origin at the
     * screen's top; each view clips the drawing to its own rows. */
    if (full) {
        bounds[0] -= strip ? 0 : RVX_TITLE_BAR;
        bounds[2] = bounds[0] + RVX_SCREEN_HEIGHT;
    }
    rvx_begin_draw(context, bounds);
    struct frame *outer = rvx_drawing;
    rvx_drawing = f;
    rvx_paint_background(strip || full ? 0 : RVX_TITLE_BAR);
    if ((!strip || full) && (!leaving || waiting))
        f->screen->canvas.draw(&f->ctx, bounds[3] - bounds[1], bounds[2] - bounds[0]);
    rvx_end_draw();
    rvx_drawing = outer;
    /* The last call of the draw callback. A full-screen canvas pops as the
     * whole screen slides, which draws it twice; its `closed` waits for the
     * frame's retirement. */
    if (waiting && !strip && !full)
        canvas_closed();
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

void rvx_canvas_drawn(void)
{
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
    core_clone_set_style(layout, core_template(CORE_TEMPLATE_CANVAS),
                         InstanceStyle_StillLayer2, InstanceStyle_InPlace);
    return layout;
}

void rvx_slide_end(u32 slides)
{
    if (!slides)
        return;
    uint16_t *saved = &RV_FIELD(NATIVE_CALL(UI_GetLayoutManager)(),
                                LayoutManager_saved_transition, uint16_t);
    if (*saved == Transition_ScreenPush)
        *saved = Transition_Standard;
    if (slides != 1)
        core_clone_set_style(slides, core_template(CORE_TEMPLATE_CANVAS),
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
    if (!f || !f->covered || f->leaving)
        return result;
    f->covered = 0;
    if (f->screen->canvas.uncovered)
        f->screen->canvas.uncovered(&f->ctx);
    if (rvx_frame_of(controller) != f || f->leaving || f->covered)
        return result;
    if (f->push_wait == PUSH_RESUME) {
        ticker.vtable = tick_vtable;
        ticking = f;
        arm_tick(1);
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
    if (f && f->screen->kind == RV_SCREEN_KIND_CANVAS && f->screen->canvas.input) {
        struct input in = {RV_INPUT_HOLD, 0, !!locked};
        f->screen->canvas.input(&f->ctx, &in);
    }
    return result;
}

static const struct rvx_hook hold_hook = {RV_SITE_SystemUI_HandleHoldChange_call,
                                          (u32)hold_changed, 0, 0, 0};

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
    RV_FIELD(ADDR_GLAlbumArtView_vtable, View_leave_layer_method, uintptr_t) =
        (uintptr_t)cover_leaves;
    osos_register_view_factory(CORE_VIEW_CANVAS, create_view);
    osos_ui_register_controllers(osos_controller_registry(), CORE_CANVAS_FACTORY, NULL,
                                 create_controller);
    rvx_bind_core(&hold_hook);
}
