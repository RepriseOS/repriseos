/* SPDX-License-Identifier: GPL-3.0-only */
/* The moves of two canvases against a model of the two layers: where each layer is at the
 * start, on the way and at the end, in both directions, what a drawn move gets to paint,
 * and what shows without memory. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
/* The firmware's addresses fit 32 bits, the host's do not. */
#pragma GCC diagnostic ignored "-Waddress-of-packed-member"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/runtime/internal.h"
#include "../../../core/resident/patch.h"
#undef PATCH_ARM
#define PATCH_ARM
#include "../../../core/runtime/ui/screens.h"
#undef _Static_assert
#undef NATIVE_CALL
#define NATIVE_CALL(name) fake_##name
/* A record of the host has room for its pointers: every field lies at twice its offset. */
#undef RV_FIELD
#define RV_FIELD(base, offset, type)                                                   \
    (((struct __attribute__((packed)) { __typeof__(type) at; } *)((uint8_t *)(base) +  \
                                                                  2 * (offset)))       \
         ->at)

enum { ROWS = 220, STRIDE = 320, TOP = 20 };

struct bitmap_record {
    _Alignas(8) uint8_t bytes[256];
};

static struct window_record {
    _Alignas(8) uint8_t bytes[1024];
    struct bitmap_record first, second;
    u32 pixels[2][STRIDE * ROWS];
    int template, in, there;
} windows[2], root;

static uint8_t surfaces[256], display[1024];
static _Alignas(8) uint8_t manager[8192];
static struct bitmap_record timer;
static uint8_t *timer_list[1];
static u32 now_us, held, painted, entered;
static int no_copy, no_layer, freed;
static struct rv_move_frame last;
static u32 last_out[2];

static void bitmap_of(struct bitmap_record *b, u32 *pixels)
{
    RV_FIELD(b, Bitmap_pixels, u32 *) = pixels;
    RV_FIELD(b, Bitmap_stride, u32) = STRIDE * 4;
    RV_FIELD(b, Bitmap_bits_per_pixel, u32) = 32;
    int32_t bounds[4] = {TOP, 0, TOP + ROWS, 320};
    memcpy(&RV_FIELD(b, Bitmap_bounds, int32_t), bounds, sizeof bounds);
}

static void *fake_UI_GetRootView(void)
{
    return manager + 4096;
}

static uint8_t *fake_UI_GetCompositorLayer(void *compositor, u32 layer)
{
    if (!layer)
        return root.bytes;
    struct window_record *w = &windows[layer - 1];
    return w->there ? w->bytes : NULL;
}

static void fake_Scheduler_YieldOrDelay(u32 ms)
{
    now_us += ms * 1000;
}

static u32 fake_Clock_GetMicroseconds(void)
{
    return now_us;
}

static void fake_Window_SetOrigin(void *window, const int32_t *at)
{
    RV_FIELD(window, Window_origin_x, int32_t) = at[0];
    RV_FIELD(window, Window_origin_y, int32_t) = at[1];
}

static void fake_DataCache_CleanRange(const void *at, u32 bytes)
{
}

static void *fake_Runtime_OperatorNew(u32 bytes)
{
    if (bytes > 1024 && no_copy && !--no_copy)
        return NULL;
    held += bytes > 1024;
    return bytes > 1024 ? malloc(bytes) : timer.bytes;
}

static void fake_Runtime_OperatorDelete(void *at)
{
    held--;
    freed++;
    free(at);
}

static void fake_Window_CreateBackBitmap(void *window)
{
    struct window_record *w = window;
    bitmap_of(&w->second, w->pixels[1]);
    RV_FIELD(w, Window_back_bitmap, void *) = &w->second;
    (&RV_FIELD(w, Window_surfaces, uint8_t *))[1] = surfaces + 128;
}

static void *fake_UI_GetLayoutManager(void)
{
    return manager;
}

static void *fake_UI_ResolveTemplateView(void *m, u32 template, void *none)
{
    return (void *)(uintptr_t)template;
}

static void *fake_UI_CreateTransitionAnimation(void *m, void *none, void *w, u32 ms,
                                               int a, int b)
{
    return timer.bytes;
}

static void fake_AnimationEndAction_ConstructWithWindow(void *a, u32 id, void *view,
                                                        void *w, int kind)
{
    assert(((struct window_record *)w)->in == (kind == AnimationEndKind_DeleteWindow));
}

static void *fake_AnimationScheduler_Get(void)
{
    return NULL;
}

static void to_layer(void *m, void *view, u32 layer, int in, int zero)
{
    struct window_record *w = &windows[layer - 1];
    memset(w->bytes, 0, sizeof w->bytes);
    w->template = (int)(uintptr_t)view;
    w->in = in;
    w->there = no_layer != (int)layer;
    bitmap_of(&w->first, w->pixels[0]);
    for (int i = 0; i < STRIDE * ROWS; i++)
        w->pixels[0][i] = (u32)w->template;
    RV_FIELD(w, Window_bitmap, void *) = &w->first;
    RV_FIELD(w, Window_draw_bitmap, void *) = &w->first;
    RV_FIELD(w, Window_surface, uint8_t *) = surfaces;
    (&RV_FIELD(w, Window_surfaces, uint8_t *))[0] = surfaces;
}

#undef ADDR_UI_MoveViewToLayer
#define ADDR_UI_MoveViewToLayer to_layer

static void add_moves(void *scheduler, void *moves)
{
}

static void set_end(void *scheduler, u32 id, u32 function)
{
}

static void append_id(void *ids, const u32 *id)
{
}

#undef ADDR_AnimationScheduler_Add
#define ADDR_AnimationScheduler_Add add_moves
#undef ADDR_AnimationScheduler_SetEndFunction
#define ADDR_AnimationScheduler_SetEndFunction set_end
#undef ADDR_U32Vector_Append
#define ADDR_U32Vector_Append append_id
static Pkg owner;

u32 rvx_enter(const Pkg *p)
{
    entered += p == &owner;
    return 7;
}

void rvx_leave(u32 outer)
{
    assert(outer == 7);
}

static int wanted, all_redrawn;
static void *redrawn;
static int32_t redrawn_top, redrawn_rows, still[4];
static int stills;

int rvx_build_wanted_glyphs(void)
{
    int built = wanted;
    wanted = 0;
    return built;
}

static void fake_Window_Redraw(void *window, const int32_t *rect)
{
    redrawn = window;
    redrawn_top = rect[0];
    redrawn_rows = rect[2] - rect[0];
}

static void invalidate_rect(const int32_t *rect)
{
    memcpy(still, rect, sizeof still);
    stills++;
}

#define osos_ui_invalidate() (void)all_redrawn++
#define osos_ui_invalidate_rect invalidate_rect
#include "../../../core/runtime/ui/layers.c"
#define section(name) unused /* Mach-O names sections another way */
const struct rvx_library_export rvx_library_exports[1];
#include "../../../core/runtime/libraries/moves/moves.c"

static int no_library;

const struct rvx_moves_calls *rvx_moves_library(void)
{
    return no_library ? NULL : &calls;
}

/* A screen loads the library for a move Apple's slide does not have, and slides
 * without it. */
static void choices(void)
{
    static const struct rv_move plain = {0}, slow = {.ms = 500};
    struct screen s = {.kind = RV_SCREEN_KIND_CANVAS};
    assert(!rvx_layers_wanted(&s));
    s.move = &plain;
    assert(!rvx_layers_wanted(&s));
    s.move = &slow;
    assert(rvx_layers_wanted(&s));
    s.move = NULL;
    s.transition = RV_TRANSITION_REVEAL;
    assert(!rvx_layers_wanted(&s));
    s.transition = RV_TRANSITION_COVER;
    assert(rvx_layers_wanted(&s));
    for (no_library = 0; no_library < 2; no_library++) {
        struct frame f = {.screen = &s, .move = slow};
        rvx_layers_choose(&f, RV_TRANSITION_COVER);
        assert(f.transition ==
               (no_library ? RV_TRANSITION_SLIDE : RV_TRANSITION_COVER));
        assert(f.move.ms == (no_library ? 0 : 500));
        rvx_layers_choose(&f, RV_TRANSITION_INSTANT);
        assert(f.transition == RV_TRANSITION_INSTANT);
        rvx_layers_choose(&f, RV_TRANSITION_DRAWN); /* without `draw` */
        assert(f.transition == RV_TRANSITION_SLIDE);
        rvx_layers_choose(&f, RV_TRANSITION_REVEAL); /* not declared */
        assert(f.transition == RV_TRANSITION_SLIDE);
    }
    no_library = 0;
}

/* As ui/moves.c calls the library. */
static void rvx_layers_pass(const void *layers, int starts, int top, int bottom)
{
    if (rvx_layers.runs)
        calls.pass(layers, starts, top, bottom);
}

static int rvx_layers_paint(u32 to)
{
    return rvx_layers.runs && calls.paints(to);
}

enum { ABOVE = 11, BELOW = 22 };

static void draw(const struct rv_move_frame *f)
{
    last = *f;
    assert(rvx_layers.painting);
    assert(*f->below == BELOW && *f->above == ABOVE);
    last_out[painted++ & 1] = (u32)f->out;
    assert(rvx_layers_paint((u32)f->out)); /* the fake canvas starts at row 0 */
    rvx_layers_pass(display, 0, TOP, 0);   /* a pass inside `draw` paints nothing */
    f->out[0] = 99;
}

static void open_move(uint8_t transition, struct rv_move move, int entering)
{
    struct frame f = {.transition = transition, .move = move, .drawer = &owner};
    f.ctx.self = &owner;
    now_us += 1000000;
    painted = entered = 0;
    calls.begin(&f, entering, ABOVE, BELOW, ROWS);
}

/* Where the canvas of `template` is. */
static int is_at(int template, int x, int y)
{
    for (int i = 0; i < 2; i++)
        if (windows[i].template == template)
            return RV_FIELD(&windows[i], Window_origin_x, int32_t) == x &&
                   RV_FIELD(&windows[i], Window_origin_y, int32_t) == y;
    return 0;
}

static void one_pass(int starts)
{
    rvx_layers_pass(display, starts, TOP, 0);
}

/* The move from its start to its end: `above` starts at (ax, ay), `below` ends at (bx, by). */
static void whole_move(uint8_t transition, struct rv_move move, int ax, int ay, int bx,
                       int by, int front)
{
#define FAR(v) ((v) * MOST / WHOLE)
    for (int entering = 1; entering >= 0; entering--) {
        open_move(transition, move, entering);
        assert(windows[0].template == front);
        for (int starts = 2; starts--;) {
            if (starts)
                one_pass(1);
            assert(entering ? is_at(ABOVE, FAR(ax), FAR(ay)) && is_at(BELOW, 0, 0)
                            : is_at(ABOVE, 0, 0) && is_at(BELOW, FAR(bx), FAR(by)));
        }
        one_pass(0);
        now_us += 5000000;
        one_pass(0);
        assert(!entering ? is_at(ABOVE, FAR(ax), FAR(ay)) && is_at(BELOW, 0, 0)
                         : is_at(ABOVE, 0, 0) && is_at(BELOW, FAR(bx), FAR(by)));
        calls.end();
    }
}

int main(void)
{
    choices();
    memset(surfaces, 1, sizeof surfaces);
    timer_list[0] = timer.bytes;
    (&RV_FIELD(manager, LayoutManager_pending_timers, uint8_t **))[0] = timer_list;
    (&RV_FIELD(manager, LayoutManager_pending_timers, uint8_t **))[1] = timer_list + 1;
    RV_FIELD(root.bytes, Window_display, void *) = display;

    /* Apple's slide stays Apple's until the declaration changes something. */
    const struct rv_move plain = {0}, bottom = {.from = RV_EDGE_BOTTOM};
    assert(!rvx_layers_move(RV_TRANSITION_SLIDE, &plain));
    assert(!rvx_layers_move(RV_TRANSITION_REVEAL, &bottom));
    assert(rvx_layers_move(RV_TRANSITION_SLIDE, &bottom));
    assert(rvx_layers_move(RV_TRANSITION_COVER, &plain));

    whole_move(RV_TRANSITION_SLIDE, bottom, 0, ROWS, 0, -ROWS, ABOVE);
    whole_move(RV_TRANSITION_COVER, plain, 320, 0, 0, 0, ABOVE);
    whole_move(RV_TRANSITION_COVER, (struct rv_move){.from = RV_EDGE_LEFT}, -320, 0, 0,
               0, ABOVE);
    whole_move(RV_TRANSITION_COVER, (struct rv_move){.from = RV_EDGE_TOP}, 0, -ROWS, 0,
               0, ABOVE);
    whole_move(RV_TRANSITION_UNCOVER, plain, 0, 0, -320, 0, BELOW);
    whole_move(RV_TRANSITION_PARALLAX, plain, 320, 0, -105, 0, ABOVE);
    whole_move(
        RV_TRANSITION_OFFSETS,
        (struct rv_move){.above = {50, -100}, .below = {0, 25}, .below_in_front = 1},
        160, -ROWS, 0, 55, BELOW);

    /* The duration, and half of it with each curve. */
    open_move(RV_TRANSITION_COVER, (struct rv_move){.ms = 9999}, 1);
    assert(RV_FIELD(timer.bytes, AnimationTimer_duration_ms, u32) == LONGEST_MS);
    open_move(RV_TRANSITION_COVER, plain, 1);
    assert(RV_FIELD(timer.bytes, AnimationTimer_duration_ms, u32) == APPLE_MS);
    static const int halfway[] = {80, 160, 240, 160};
    for (uint8_t curve = RV_CURVE_EASE_OUT; curve <= RV_CURVE_LINEAR; curve++) {
        open_move(RV_TRANSITION_COVER, (struct rv_move){.curve = curve, .ms = 1000}, 1);
        one_pass(0);
        now_us += (500 - PASS_MS) * 1000;
        one_pass(0);
        assert(is_at(ABOVE, halfway[curve], 0));
    }

    /* New characters: the given window draws again, once, and the rows of the root that
     * stay still. Without a layer the whole root does. */
    rvx_layers_complete_text(windows[0].bytes, 0, 0);
    assert(!redrawn && !all_redrawn);
    wanted = 1;
    rvx_layers_complete_text(windows[0].bytes, 0, 0);
    assert(redrawn == windows[0].bytes && redrawn_top == TOP && redrawn_rows == ROWS);
    assert(!all_redrawn && !stills);
    redrawn = NULL;
    rvx_layers_complete_text(windows[0].bytes, TOP, 24);
    assert(!redrawn && !stills);
    wanted = 1;
    rvx_layers_complete_text(windows[0].bytes, TOP, 0);
    assert(redrawn && stills == 1 && !still[0] && still[2] == TOP && still[3] == 320);
    wanted = 1;
    rvx_layers_complete_text(windows[0].bytes, 0, 24);
    assert(stills == 2 && still[0] == 240 - 24 && still[2] == 240);
    redrawn = NULL;
    wanted = 1;
    rvx_layers_complete_text(root.bytes, TOP, 0);
    wanted = 1;
    rvx_layers_complete_text(NULL, TOP, 0);
    assert(!redrawn && all_redrawn == 2 && stills == 2);

    /* A drawn move: outside until the first picture, then one bitmap after the other. */
    const struct rv_move drawn = {.draw = draw, .ms = 1000};
    open_move(RV_TRANSITION_DRAWN, drawn, 1);
    one_pass(1);
    assert(is_at(ABOVE, 321 * MOST / WHOLE, 0) && is_at(BELOW, 0, 0) && !painted);
    one_pass(0);
    assert(painted == 1 && entered == 1 && is_at(ABOVE, 0, 0) && held == 1);
    assert(last.width == 320 && last.height == ROWS && last.stride == STRIDE &&
           !last.top);
    assert(last.progress < 64 && last.move->ms == 1000);
    assert(RV_FIELD(&windows[0], Window_redraw_held, uint8_t) &&
           RV_FIELD(&windows[1], Window_redraw_held, uint8_t));
    assert(rvx_layers.runs && !rvx_layers.painting);
    now_us += 5000000;
    one_pass(0);
    assert(painted == 2 && last.progress == WHOLE && last_out[0] != last_out[1]);
    /* It ends with the canvas itself, not with the picture `draw` left. */
    calls.end();
    assert(!held && *RV_FIELD(rvx_shown_bitmap(windows[0].bytes), Bitmap_pixels,
                              u32 *) == ABOVE);
    one_pass(0);
    assert(painted == 2 && !rvx_layers_paint(last_out[1]));

    /* On the way back the canvas above is there until the first picture. */
    open_move(RV_TRANSITION_DRAWN, drawn, 0);
    one_pass(1);
    assert(is_at(ABOVE, 0, 0) && !painted);
    one_pass(0);
    assert(painted == 1 && last.progress > WHOLE - 64);
    /* The window went with another move. */
    windows[0].there = 0;
    one_pass(0);
    assert(painted == 1 && !held);

    /* Rows that stay still at the bottom are not in the picture. */
    open_move(RV_TRANSITION_DRAWN, drawn, 1);
    rvx_layers_pass(display, 0, TOP, 24);
    assert(last.height == ROWS - 24);
    calls.end();

    /* Without memory for the copy, or for a layer, the canvas it goes to shows. */
    for (int fails = 1; fails <= 2; fails++) {
        no_copy = fails; /* the copy, then the second bitmap */
        open_move(RV_TRANSITION_DRAWN, drawn, 1);
        one_pass(0);
        assert(!painted && is_at(ABOVE, 0, 0) && !held && !rvx_layers.runs);
        assert(!RV_FIELD(&windows[0], Window_redraw_held, uint8_t));
    }
    no_copy = 1;
    open_move(RV_TRANSITION_DRAWN, drawn, 0);
    one_pass(0);
    assert(!painted && is_at(ABOVE, 321 * MOST / WHOLE, 0) && is_at(BELOW, 0, 0));
    no_layer = 2;
    open_move(RV_TRANSITION_SLIDE, bottom, 1);
    one_pass(0);
    assert(is_at(ABOVE, 0, 0));
    assert(!held && idle());
    return 0;
}
