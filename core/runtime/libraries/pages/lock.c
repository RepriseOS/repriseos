/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's lock screens drawn by the interface (rv_interface_lock_set). Apple's
 * controller stays on top and takes every button. A template of the core covers each of
 * its layouts. It draws nothing while the interface cannot, and Apple's picture shows. */

#include "apple.h"

static const struct {
    u32 layout;
    uint8_t kind, step;
} layouts[] = {
    {RES_LockediPod_Default_Layout, RV_LOCK_KIND_IPOD, RV_LOCK_STEP_LOCKED},
    {RES_LockediPod_Locked_Layout, RV_LOCK_KIND_IPOD, RV_LOCK_STEP_LOCKED},
    {RES_LockediPod_Unlock_Layout, RV_LOCK_KIND_IPOD, RV_LOCK_STEP_ENTER},
    {RES_LockediPod_Incorrect_Layout, RV_LOCK_KIND_IPOD, RV_LOCK_STEP_WRONG},
    {RES_LockConfirmation_Default_Layout, RV_LOCK_KIND_QUESTION, RV_LOCK_STEP_CHOOSE},
    {RES_LockConfirmation_Lock_Layout, RV_LOCK_KIND_QUESTION, RV_LOCK_STEP_CHOOSE},
    {RES_LockConfirmation_Passkey_Layout, RV_LOCK_KIND_QUESTION, RV_LOCK_STEP_CHOOSE},
    {RES_Lock_Screen_Default_Layout, RV_LOCK_KIND_CODE, RV_LOCK_STEP_ENTER},
    {RES_Lock_Screen_Enter_Layout, RV_LOCK_KIND_CODE, RV_LOCK_STEP_ENTER},
    {RES_Lock_Screen_New_Layout, RV_LOCK_KIND_CODE, RV_LOCK_STEP_NEW},
    {RES_Lock_Screen_Confirm_Layout, RV_LOCK_KIND_CODE, RV_LOCK_STEP_CONFIRM},
    {RES_Lock_Screen_Incorrect_Layout, RV_LOCK_KIND_CODE, RV_LOCK_STEP_WRONG},
    {RES_VolumeLimitLock_Screen_Locked, RV_LOCK_KIND_VOLUME, RV_LOCK_STEP_ENTER},
    {RES_VolumeLimitLock_Screen_Unlocked, RV_LOCK_KIND_VOLUME, RV_LOCK_STEP_NEW},
    {RES_VolumeLimitLock_Screen_Incorrect_Layout, RV_LOCK_KIND_VOLUME, RV_LOCK_STEP_WRONG},
};
enum { LAYOUTS = sizeof layouts / sizeof *layouts };

static const struct screen *skin;
static u32 kinds_drawn;
/* `seen` is what the last draw or the last call for one had, if `seen_drawn`. */
static struct rv_lock_screen state, seen;
static uint8_t seen_drawn;
/* `drawer` drew the lock screen in front. The panic handler reads it. */
static const Pkg *drawer;
static uint8_t trial_ended;

static void draw(const struct context *ctx, int width, int height);
static struct screen canvas = {.id = "lock",
                               .kind = RV_SCREEN_KIND_CANVAS,
                               .canvas = {.draw = draw, .full_screen = 1}};
/* The frame of the drawing. It is on no stack. Its pictures stay while a lock screen is
 * open. */
static struct frame frame = {.screen = &canvas};

static void draw(const struct context *ctx, int width, int height)
{
    (void)ctx;
    struct context own = {.self = frame.ctx.self, .arg = &state, .row = -1};
    u32 outer = rvx_enter(frame.ctx.self);
    skin->canvas.draw(&own, width, height);
    rvx_leave(outer);
}

/* enum rv_lock_kind of the lock screen of `controller`, -1 for any other. */
static int kind_of(void *controller)
{
    switch (controller ? rvx_screen_id(controller) : 0) {
    case RES_LockediPod_Screen:
        return RV_LOCK_KIND_IPOD;
    case RES_LockConfirmation_Screen:
        return RV_LOCK_KIND_QUESTION;
    case RES_Lock_Screen:
        return RV_LOCK_KIND_CODE;
    case RES_VolumeLimitLock_Screen:
        return RV_LOCK_KIND_VOLUME;
    default:
        return -1;
    }
}

/* The interface draws this lock screen, unless it is on trial. */
static int draws(void *controller)
{
    int kind = kind_of(controller);
    const Pkg *p = page_interface();
    if (!skin || !p || kind < 0 || !(kinds_drawn >> kind & 1) || pages_busy())
        return 0;
    const struct rvx_trial_calls *trial = trial_ended ? NULL : rvx_trial_library(0);
    if (trial && !trial->on_trial(p))
        trial_ended = 1;
    return trial_ended;
}

/* Reads what Apple's screen shows: 0 for one the interface does not draw. */
static int read(struct rv_lock_screen *out)
{
    void *top = rvx_top_controller();
    if (!draws(top))
        return 0;
    u32 layout = RV_FIELD(NATIVE_CALL(UI_GetLayoutManager)(), LayoutManager_layout, u32);
    unsigned i = 0;
    while (i < LAYOUTS && layouts[i].layout != layout)
        i++;
    if (i == LAYOUTS || layouts[i].kind != kind_of(top))
        return 0;
    *out = (struct rv_lock_screen){
        .kind = layouts[i].kind, .step = layouts[i].step, .selected = -1};
    if (out->step == RV_LOCK_STEP_CHOOSE) {
        void *model = NATIVE_CALL(UI_GetSelectionModel)();
        out->selected = RV_METHOD(model, SelectionModel_current_index_method,
                                  int (*)(void *))(model) != 0;
    } else if (out->step != RV_LOCK_STEP_LOCKED && out->step != RV_LOCK_STEP_WRONG) {
        void *service = NATIVE_CALL(ScreenLockService_Get)();
        for (unsigned d = 0; d < 4; d++) {
            uintptr_t text = 0;
            if (NATIVE_CALL(ScreenLockService_GetProperty)(
                    service, Resource_String, Property_ScreenLockDigit0 + d, &text) &&
                text)
                out->digits[d] = (uint8_t)(*(const char *)text - '0') % 10;
        }
        out->selected = (int8_t)NATIVE_CALL(ScreenLockService_GetFocusedDigit)(service);
    }
    return 1;
}

struct frame *page_lock_frame(void)
{
    drawer = read(&state) ? page_interface() : NULL;
    seen = state;
    seen_drawn = drawer != NULL;
    if (!drawer)
        return NULL;
    frame.ctx.self = (Pkg *)drawer;
    canvas.canvas.background = skin->canvas.background;
    return &frame;
}

const Pkg *page_lock_drawer(void)
{
    return drawer;
}

static void redraw(void)
{
    rvx_invalidate((const int32_t[]){0, 0, RVX_SCREEN_HEIGHT, RVX_SCREEN_WIDTH});
}

static int same(const struct rv_lock_screen *a, const struct rv_lock_screen *b)
{
    for (unsigned i = 0; i < sizeof *a; i++)
        if (((const uint8_t *)a)[i] != ((const uint8_t *)b)[i])
            return 0;
    return 1;
}

/* Apple tells of some of the changes only. */
void page_lock_pass(void)
{
    void *top = skin ? rvx_top_controller() : NULL;
    if (!top) {
        drawer = NULL;
        seen_drawn = 0;
        return;
    }
    /* A screen slides over a lock screen, and off it again, on Apple's layers, which
     * lie above the drawing. */
    if (draws(top) || draws(RV_FIELD(top, ScreenController_below, void *))) {
        uint16_t *saved = rvx_saved_transition();
        if (*saved == Transition_Standard)
            *saved = Transition_Instant;
    } else {
        page_lock_forget_bitmaps();
    }
    struct rv_lock_screen now;
    int draws_now = read(&now);
    if (draws_now == seen_drawn && (!draws_now || same(&now, &seen)))
        return;
    /* A picture that did not load gets another try. */
    if (!seen_drawn)
        rvx_forget_missing_bitmaps(&frame.bitmaps);
    /* The draw sets `drawer` again. None comes on a screen that opened before the
     * layouts had the template. */
    drawer = NULL;
    seen = now;
    seen_drawn = (uint8_t)draws_now;
    if (kind_of(top) >= 0)
        redraw();
}

void page_lock_opens(void *controller)
{
    uint8_t *d = draws(controller) ? apple_definition(controller) : NULL;
    if (d && !RV_FIELD(d, ScreenDefinition_transition, uint16_t))
        RV_FIELD(d, ScreenDefinition_transition, uint16_t) = Transition_Instant;
}

void page_lock_forget_bitmaps(void)
{
    rvx_clear_cached_bitmaps(&frame.bitmaps);
}

void page_lock_give_up(void)
{
    if (!skin)
        return;
    skin = NULL;
    page_lock_forget_bitmaps();
    if (drawer)
        redraw();
    drawer = NULL;
    seen_drawn = 0;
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
static int install(void)
{
    static const u32 none;
    static u32 views;
    static uint8_t covered;
    struct core_block first;
    u32 template = core_template(CORE_TEMPLATE_LOCK);
    if (template && !views && (views = core_resource_take(1))) {
        native_set(Resource_VLyt, views, &none, sizeof none);
        native_set(Resource_TEVT, views, &none, sizeof none);
    }
    if (!template || !views || !background(&first))
        return RV_NO_MEMORY;
    while (covered < LAYOUTS && cover(layouts[covered].layout, template, views, &first))
        covered++;
    return covered == LAYOUTS ? RV_OK : RV_NO_MEMORY;
}

int rv_interface_lock_set(rv_extension_handle self, const char *screen, uint32_t kinds)
{
    Pkg *p = (Pkg *)self;
    if (rvx_drawing)
        return RV_BAD_CONTEXT;
    if (!p || page_interface() != p)
        return RV_NOT_FOUND;
    if (!screen) {
        page_lock_give_up();
        return RV_OK;
    }
    if (!kinds || kinds & ~(u32)RV_LOCKS_ALL)
        return RV_BAD_ARGUMENT;
    const struct screen *s = page_canvas_of(p, screen);
    if (!s)
        return RV_NOT_FOUND;
    /* Apple's templates come after the extensions. */
    if (!rvx_ready())
        return RV_NOT_READY;
    int result = page_bind_hooks();
    if (result == RV_OK)
        result = install();
    if (result != RV_OK)
        return result;
    page_lock_give_up();
    skin = s;
    kinds_drawn = kinds;
    trial_ended = 0;
    return RV_OK;
}
