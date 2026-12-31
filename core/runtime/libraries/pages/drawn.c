/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's screens drawn by the interface. Apple's controller stays on top and takes every
 * button. A template of the core covers each of its layouts. It draws nothing while the
 * interface cannot, and Apple's picture shows. */

#include "drawn.h"

static struct drawn_group *const groups[] = {&page_lock_group, &page_recording_group};
enum { GROUPS = sizeof groups / sizeof *groups };

struct state {
    const struct drawn_group *group; /* NULL: Apple's picture */
    u32 shown[DRAWN_STATE_WORDS];
};
/* `seen` is what the screen has: of the first draw, then of the last call for one. Apple
 * draws parts of its screens, so another draw does not count. */
static struct state state, seen;
/* `drawer` drew the screen in front. The panic handler reads it. */
static const Pkg *drawer;
/* The group whose canvas has the buttons: since the screen opened or its first draw, also
 * while the next one is to come. */
static const struct drawn_group *hears;
static uint8_t trial_ended;

static void draw(const struct context *ctx, int width, int height);
static struct screen canvas = {.kind = RV_SCREEN_KIND_CANVAS,
                               .canvas = {.draw = draw, .full_screen = 1}};
/* The frame of the drawing. It is on no stack. Its pictures stay while a drawn screen is
 * open. */
static struct frame frame = {.screen = &canvas};

static void draw(const struct context *ctx, int width, int height)
{
    (void)ctx;
    struct context own = {.self = frame.ctx.self, .arg = state.shown, .row = -1};
    u32 outer = rvx_enter(frame.ctx.self);
    state.group->skin->canvas.draw(&own, width, height);
    rvx_leave(outer);
}

/* The group of the screen of `controller`, NULL for any other, and its first layout. */
static struct drawn_group *group_of(void *controller, const struct drawn_layout **first)
{
    u32 screen = controller ? rvx_screen_id(controller) : 0;
    for (unsigned g = 0; screen && g < GROUPS; g++)
        for (unsigned i = 0; i < groups[g]->count; i++)
            if (groups[g]->layouts[i].screen == screen) {
                *first = groups[g]->layouts + i;
                return groups[g];
            }
    return NULL;
}

/* The group when the interface draws this screen: not on trial. */
static struct drawn_group *draws(void *controller)
{
    const struct drawn_layout *l;
    struct drawn_group *g = group_of(controller, &l);
    const Pkg *p = page_interface();
    if (!g || !g->skin || !p || !(g->kinds >> l->kind & 1) || pages_busy())
        return NULL;
    const struct rvx_trial_calls *trial = trial_ended ? NULL : rvx_trial_library(0);
    if (trial && !trial->on_trial(p))
        trial_ended = 1;
    return trial_ended ? g : NULL;
}

static void read(void *top, struct state *out)
{
    *out = (struct state){0};
    const struct drawn_group *g = draws(top);
    if (!g)
        return;
    u32 screen = rvx_screen_id(top),
        layout = RV_FIELD(NATIVE_CALL(UI_GetLayoutManager)(), LayoutManager_layout, u32);
    for (unsigned i = 0; i < g->count; i++)
        if (g->layouts[i].screen == screen && g->layouts[i].layout == layout) {
            g->read(top, g->layouts + i, out->shown);
            out->group = g;
            return;
        }
}

struct frame *page_drawn_frame(void)
{
    void *top = rvx_top_controller();
    read(top, &state);
    drawer = state.group ? page_interface() : NULL;
    if (!drawer)
        return NULL;
    hears = state.group;
    if (!seen.group)
        seen = state;
    if (state.group->complete)
        state.group->complete(top, state.shown);
    frame.ctx.self = (Pkg *)drawer;
    canvas.id = state.group->skin->id;
    canvas.canvas.background = state.group->skin->canvas.background;
    return &frame;
}

const Pkg *page_drawn_drawer(void)
{
    return drawer;
}

static int input(const struct context *ctx, const struct input *in)
{
    struct context own = {.self = ctx->self, .arg = state.shown, .row = -1};
    u32 outer = rvx_enter(ctx->self);
    int taken = state.group->skin->canvas.input(&own, in);
    rvx_leave(outer);
    return taken;
}

int page_drawn_input(struct drawn_group *g, void *controller, void *event)
{
    if (hears != g || controller != rvx_top_controller())
        return 0;
    read(controller, &state);
    if (state.group != g || !g->skin->canvas.input)
        return 0;
    if (g->complete)
        g->complete(controller, state.shown);
    frame.ctx.self = (Pkg *)page_interface();
    canvas.canvas.input = input;
    canvas.canvas.wheel_motion = g->skin->canvas.wheel_motion;
    canvas.canvas.menu_long_press = g->skin->canvas.menu_long_press;
    int taken = rvx_screen_input(&frame, RV_FIELD(event, InputEvent_kind, u32), event);
    return taken || rvx_top_controller() != controller;
}

static void redraw(void)
{
    rvx_invalidate((const int32_t[]){0, 0, RVX_SCREEN_HEIGHT, RVX_SCREEN_WIDTH});
}

static int same(const struct state *a, const struct state *b)
{
    for (unsigned i = 0; i < DRAWN_STATE_WORDS; i++)
        if (a->shown[i] != b->shown[i])
            return 0;
    return 1;
}

static int any_drawn(void)
{
    for (unsigned g = 0; g < GROUPS; g++)
        if (groups[g]->skin)
            return 1;
    return 0;
}

/* Apple tells of some of the changes only. */
void page_drawn_pass(void)
{
    page_list_pass();
    page_radio_pass();
    page_home_pass();
    page_view_idle();
    void *top = any_drawn() ? rvx_top_controller() : NULL;
    if (!top) {
        drawer = NULL;
        hears = NULL;
        seen.group = NULL;
        return;
    }
    /* A screen slides over a drawn screen, and off it again, on Apple's layers, which
     * lie above the drawing. */
    if (draws(top) || draws(RV_FIELD(top, ScreenController_below, void *))) {
        uint16_t *saved = rvx_saved_transition();
        if (*saved == Transition_Standard)
            *saved = Transition_Instant;
    } else {
        page_drawn_forget_bitmaps();
    }
    static struct state now;
    read(top, &now);
    if (now.group != hears)
        hears = NULL;
    if (now.group == seen.group &&
        (!now.group || same(&now, &seen) ||
         *(const volatile uint8_t *)ADDR_Backlight_state == BacklightState_Off))
        return;
    /* A picture that did not load gets another try. */
    if (!seen.group)
        rvx_forget_missing_bitmaps(&frame.bitmaps);
    /* The draw sets `drawer` again. None comes on a screen that opened before the
     * layouts had the template. */
    drawer = NULL;
    seen = now;
    const struct drawn_layout *l;
    if (group_of(top, &l))
        redraw();
}

void page_drawn_opens(void *controller)
{
    uint8_t *d = draws(controller) ? apple_definition(controller) : NULL;
    if (!d)
        return;
    /* A button can come before the first draw. */
    const struct drawn_layout *l;
    hears = group_of(controller, &l);
    rvx_input_forget(&frame);
    rvx_input_reset();
    if (!RV_FIELD(d, ScreenDefinition_transition, uint16_t))
        RV_FIELD(d, ScreenDefinition_transition, uint16_t) = Transition_Instant;
    /* That of a canvas below, which counts before the screen's own. */
    uint16_t *saved = rvx_saved_transition();
    if (*saved == Transition_ScreenPush)
        *saved = Transition_Instant;
}

void page_drawn_forget_bitmaps(void)
{
    rvx_clear_cached_bitmaps(&frame.bitmaps);
}

static void give_back(struct drawn_group *g)
{
    if (!g->skin)
        return;
    g->skin = NULL;
    if (hears == g)
        hears = NULL;
    /* Those of a screen below the one on top too. */
    page_drawn_forget_bitmaps();
    if (seen.group != g)
        return;
    if (drawer)
        redraw();
    drawer = NULL;
    seen.group = NULL;
}

void page_drawn_give_up(void)
{
    for (unsigned g = 0; g < GROUPS; g++)
        give_back(groups[g]);
}

/* The instances of `layout`, whose list has the id `*id`. */
static const void *instances(u32 layout, u32 *id, u32 *bytes)
{
    struct core_block list;
    const void *slyt = apple_resource(Resource_SLyt, layout);
    if (!slyt || core_blocks_count(slyt) != 1 || !core_block_at(slyt, 0, &list))
        return NULL;
    *id = core_word_at(list.data, 0);
    return osos_resource_get(rvx_bank, Resource_SSin, *id, bytes);
}

static int background(struct core_block *out)
{
    u32 id, bytes;
    const void *all = instances(RES_VolumeLimitLock_Screen_Locked, &id, &bytes);
    for (u32 i = 0; all && core_block_at(all, i, out); i++)
        if (core_word_at(out->data, SsinInstance_template) == RES_FullScreenImage_Template)
            return 1;
    return 0;
}

/* Adds `template` to `layout`, over Apple's. Its instance is a copy of `instance`, that of
 * Apple's full-screen background, with the empty list of `views`. */
static int cover(u32 layout, u32 template, u32 views, const struct core_block *instance)
{
    u32 id, bytes;
    const void *all = instances(layout, &id, &bytes);
    struct core_writer w = {all ? osos_import_alloc(bytes + instance->bytes + 8) : NULL, 0};
    if (!w.out)
        return 0;
    core_write_bytes(&w, all, bytes);
    core_write_word_at(&w, 0, core_blocks_count(all) + 1);
    u32 words[] = {SsinInstance_template, template, SsinInstance_layout_events_id, views};
    u32 begin = core_write_block_begin(&w, instance->kind);
    core_write_copy(&w, instance->data, instance->bytes, words, 2);
    core_write_block_end(&w, begin);
    native_set(Resource_SSin, id, w.out, w.at);
    osos_import_free(w.out);
    core_clone_set_style(layout, template, InstanceStyle_InPlace, InstanceStyle_InPlace);
    return 1;
}

/* Another call goes on after one that had no memory. */
static int install(struct drawn_group *g)
{
    static const u32 none;
    static u32 views;
    struct core_block first;
    u32 template = core_template(CORE_TEMPLATE_DRAWN);
    if (template && !views && (views = core_resource_take(1))) {
        native_set(Resource_VLyt, views, &none, sizeof none);
        native_set(Resource_TEVT, views, &none, sizeof none);
    }
    if (!template || !views || !background(&first))
        return RV_NO_MEMORY;
    while (g->covered < g->count &&
           cover(g->layouts[g->covered].layout, template, views, &first))
        g->covered++;
    return g->covered == g->count ? RV_OK : RV_NO_MEMORY;
}

int page_drawn_text(char *kept, u32 capacity, const char *now)
{
    u32 n = 0;
    now = now ? now : "";
    while (now[n] && n < capacity - 1)
        n++;
    while (now[n] && n && ((uint8_t)now[n] & 0xc0) == 0x80)
        n--;
    int changed = kept[n] != 0;
    kept[n] = 0;
    while (n--) {
        changed |= kept[n] != now[n];
        kept[n] = now[n];
    }
    return changed;
}

int page_drawn_set(struct drawn_group *g, Pkg *p, const char *screen, u32 kinds, u32 all)
{
    if (rvx_drawing)
        return RV_BAD_CONTEXT;
    if (!p || page_interface() != p)
        return RV_NOT_FOUND;
    if (!screen) {
        give_back(g);
        return RV_OK;
    }
    if (!kinds || kinds & ~all)
        return RV_BAD_ARGUMENT;
    const struct screen *s = page_canvas_of(p, screen);
    if (!s)
        return RV_NOT_FOUND;
    /* Apple's templates come after the extensions. */
    if (!rvx_ready())
        return RV_NOT_READY;
    int result = page_bind_hooks();
    if (result == RV_OK)
        result = install(g);
    if (result != RV_OK)
        return result;
    give_back(g);
    rvx_input_reset(); /* no screen of an extension may have opened yet */
    g->skin = s;
    g->kinds = kinds;
    trial_ended = 0;
    return RV_OK;
}
