/* SPDX-License-Identifier: GPL-3.0-only */
/* rv_ui_tick_set against a fake timer and clock. */
#include <assert.h>
/* The firmware's addresses fit 32 bits, the host's do not. */
#pragma GCC diagnostic ignored "-Wpragmas"
#pragma GCC diagnostic ignored "-Wunknown-warning-option"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#pragma GCC diagnostic ignored "-Wint-to-void-pointer-cast"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wvoid-pointer-to-int-cast"
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/resident/patch.h"
#undef PATCH_ARM
#define PATCH_ARM
#include "../../../core/runtime/internal.h"
#undef _Static_assert
static uint32_t lcd_off;
static uint8_t backlight = BacklightState_On;
#undef NATIVE_CALL
#define NATIVE_CALL(name) name
#undef ADDR_Lcd_powered_off
#define ADDR_Lcd_powered_off &lcd_off
#undef ADDR_Backlight_state
#define ADDR_Backlight_state &backlight
/* The hook's initializer takes the address of its function as a word. */
enum { hold_changed };
#define hold_changed(...) hold_change(__VA_ARGS__)
#define rvx_next(next, a, ...) ((void)(next), (void)(a), 0)
#pragma GCC diagnostic ignored "-Wunknown-attributes"
#pragma GCC diagnostic ignored "-Wattributes"
#include "../../../core/runtime/ui/canvas.c"

volatile u32 reprise_sleep_count;
struct frame *rvx_drawing;
static struct frame *shown;
static uint32_t now_us, due_ms, starts;
static int armed;

uint32_t Clock_GetMicroseconds(void) { return now_us; }
struct frame *rvx_shown(void) { return shown; }
void rvx_ui_timer_start(struct rvx_ui_timer *t, uint32_t ms)
{
    assert(t == &tick_timer && ms);
    starts++;
    armed = 1;
    due_ms = now_us / 1000 + ms;
}

/* What the rest of canvas.c calls. */
uint32_t core_template_built(enum core_template which) { (void)which; return 0; }
const struct rvx_pages_calls *rvx_pages_library(void) { return NULL; }
void *UI_GetLayoutManager(void) { return NULL; }
void GLAlbumArtView_LeaveOwnLayer(void *view, uint32_t kind) { (void)view, (void)kind; }
void core_clone_set_style(uint32_t l, uint32_t t, int16_t e, int16_t x)
{
    (void)l, (void)t, (void)e, (void)x;
}
void rvx_advance_push(struct frame *f, void *c, enum push_milestone m)
{
    (void)f, (void)c, (void)m;
}
void rvx_begin_draw(void *c, const int32_t *b) { (void)c, (void)b; }
void rvx_end_draw(void) {}
int rvx_bind_core(const struct rvx_hook *h) { (void)h; return OK; }
void rvx_forget_missing_bitmaps(struct cached_bitmap **l) { (void)l; }
void rvx_pop_later(struct frame *f) { (void)f; }
struct frame *rvx_frame_of(void *c) { (void)c; return shown; }
void rvx_paint_background(int y) { (void)y; }
u32 rvx_screen_deactivate(void *c, u32 leaving) { (void)c, (void)leaving; return 0; }
u32 rvx_screen_destroy(void *c, u32 mode) { (void)c, (void)mode; return 0; }
int rvx_screen_event(void *c, void *e) { (void)c, (void)e; return 0; }
void *rvx_top_controller(void) { return shown; }
struct canvases rvx_canvases;
void rvx_canvas_show_layout(void *c, u32 l, int entering, int pushes, u32 reason)
{
    (void)c, (void)l, (void)entering, (void)pushes, (void)reason;
}
int core_canvas_slot(uint32_t layout) { (void)layout; return -1; }
void rvx_moves_bind(void) {}
int rvx_build_wanted_glyphs(void) { return 0; }
uint32_t core_canvas_template(int slot) { (void)slot; return 0; }
uint32_t core_canvas_built(int slot) { (void)slot; return 0; }

static int moving;
int rvx_layers_run(void) { return moving; }
static int ticks, set_in_tick = -1;
static uint32_t elapsed_ms;
static struct input last;
static Pkg own, other;
#define OWN ((rv_extension_handle)&own)

static void tick(const struct context *ctx, u32 elapsed)
{
    (void)ctx;
    ticks++;
    elapsed_ms = elapsed;
    if (set_in_tick >= 0)
        assert(rv_ui_tick_set(OWN, (uint32_t)set_in_tick) == RV_OK);
}

static int input(const struct context *ctx, const struct input *in)
{
    (void)ctx;
    last = *in;
    return 0;
}

static void pass(uint32_t ms)
{
    while (ms--) {
        now_us += 1000;
        if (armed && now_us / 1000 == due_ms) {
            armed = 0;
            canvas_tick(&tick_timer);
        }
    }
}

int main(void)
{
    static const struct screen screen = {
        .kind = RV_SCREEN_KIND_CANVAS,
        .canvas = {.tick = tick, .input = input, .tick_ms = 100}};
    static const struct screen still = {.kind = RV_SCREEN_KIND_CANVAS};
    static const struct screen list = {.kind = RV_SCREEN_KIND_LIST};
    static struct frame f = {.screen = &screen, .tick_ms = 100};
    f.ctx.self = &own;
    f.ctx.controller = &f;

    assert(rv_ui_tick_set(OWN, 10) == RV_NOT_FOUND);
    shown = &f;

    /* Before `settled` only the number changes, as while the canvas is covered and
     * while it waits for the display. */
    assert(rv_ui_tick_set(OWN, 50) == RV_OK && f.tick_ms == 50 && !starts);
    f.settled = f.covered = 1;
    assert(rv_ui_tick_set(OWN, 60) == RV_OK && f.tick_ms == 60 && !starts);
    f.covered = 0;
    f.push_wait = PUSH_RESUME;
    assert(rv_ui_tick_set(OWN, 40) == RV_OK && f.tick_ms == 40 && !starts);
    f.push_wait = 0;
    rvx_canvas_start_tick(&f);
    pass(39);
    assert(!ticks);
    pass(1);
    assert(ticks == 1 && elapsed_ms == 40);

    /* The same number changes nothing, another one starts a period of its own. */
    pass(30);
    starts = 0;
    assert(rv_ui_tick_set(OWN, 40) == RV_OK && !starts);
    pass(10);
    assert(ticks == 2);
    pass(30);
    assert(rv_ui_tick_set(OWN, 16) == RV_OK);
    pass(15);
    assert(ticks == 2);
    pass(1);
    assert(ticks == 3 && elapsed_ms == 16);
    own.smooth_motion = REPRISE_SWITCH_ON;
    assert(rv_ui_smooth_motion_active());

    /* A move between canvases has the fast rhythm without the switch, in the light. */
    own.smooth_motion = REPRISE_SWITCH_OFF;
    assert(!rv_ui_smooth_motion_active());
    moving = 1;
    assert(rv_ui_smooth_motion_active());
    backlight = BacklightState_Off;
    assert(!rv_ui_smooth_motion_active());
    backlight = BacklightState_On;
    moving = 0;
    own.smooth_motion = REPRISE_SWITCH_ON;

    /* 0 stops it. The event under way brings no tick and does not start again. */
    assert(rv_ui_tick_set(OWN, 0) == RV_OK && !rv_ui_smooth_motion_active());
    pass(1000);
    assert(ticks == 3 && !armed);
    f.covered = 1;
    f.covered = 0;
    rvx_canvas_start_tick(&f); /* as `uncovered` does */
    pass(1000);
    assert(ticks == 3 && !armed);
    assert(rv_ui_tick_set(OWN, 65535) == RV_OK);
    pass(65535);
    assert(ticks == 4 && elapsed_ms == 65535);

    /* From the tick itself. */
    assert(rv_ui_tick_set(OWN, 20) == RV_OK);
    set_in_tick = 30;
    pass(20);
    assert(ticks == 5);
    set_in_tick = 0;
    pass(29);
    assert(ticks == 5);
    pass(1);
    assert(ticks == 6 && elapsed_ms == 30);
    pass(1000);
    assert(ticks == 6 && !armed);

    /* Refused. */
    assert(rv_ui_tick_set(OWN, 65536) == RV_BAD_ARGUMENT && !f.tick_ms);
    assert(rv_ui_tick_set((rv_extension_handle)&other, 20) == RV_NOT_FOUND);
    f.ctx.leaving = 1;
    assert(rv_ui_tick_set(OWN, 20) == RV_NOT_FOUND);
    f.ctx.leaving = 0;
    f.screen = &still;
    assert(rv_ui_tick_set(OWN, 20) == RV_NOT_FOUND);
    f.screen = &list;
    assert(rv_ui_tick_set(OWN, 20) == RV_NOT_FOUND);

    /* The hold switch arrives with its position alone. */
    f.screen = &screen;
    last = (struct input){.motion = 9, .touched = 9};
    hold_change(0, 1, NULL);
    assert(last.kind == RV_INPUT_KIND_HOLD_SWITCH && last.delta == 1 && !last.motion &&
           !last.touched);
    return 0;
}
