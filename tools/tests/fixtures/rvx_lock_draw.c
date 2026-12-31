/* SPDX-License-Identifier: GPL-3.0-only */
/* Apple's lock screens drawn by an interface: the template over each layout, what the
 * canvas gets, when Apple's picture shows and how screens above come and go. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* The firmware's addresses fit 32 bits, the host's do not. */
#pragma GCC diagnostic ignored "-Wpragmas"
#pragma GCC diagnostic ignored "-Wunknown-warning-option"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#pragma GCC diagnostic ignored "-Wint-to-void-pointer-cast"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wvoid-pointer-to-int-cast"
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/resident/patch.h"
#undef PATCH_ARM
#define PATCH_ARM
#include "../../../core/runtime/internal.h"
#include "../../../core/runtime/ui/native/native_ui.h"
#undef _Static_assert
#undef NATIVE_CALL
#define NATIVE_CALL(name) host_##name

enum { TEMPLATE = 0x7000, FIRST_SLYT = 0x100, FIRST_SSIN = 0x50, WORDS = 8, DEPTH = 3 };

/* Resources in the firmware's format. */
static struct {
    u32 type, id, bytes;
    uint8_t data[256];
} resources[96];
static unsigned resource_count;

static const void *host_resource(void *bank, u32 type, u32 id, u32 *bytes)
{
    for (unsigned i = 0; i < resource_count; i++)
        if (resources[i].type == type && resources[i].id == id) {
            *bytes = resources[i].bytes;
            return resources[i].data;
        }
    return NULL;
}

static void host_set(void *bank, u32 type, u32 id, const void *data, u32 bytes)
{
    unsigned i = 0;
    while (i < resource_count && (resources[i].type != type || resources[i].id != id))
        i++;
    if (i == resource_count)
        resource_count++;
    assert(i < sizeof resources / sizeof *resources && bytes <= sizeof resources->data);
    resources[i].type = type;
    resources[i].id = id;
    resources[i].bytes = bytes;
    memcpy(resources[i].data, data, bytes);
}

#define osos_resource_get host_resource
#define native_set(type, id, data, bytes) host_set(NULL, type, id, data, bytes)
static int allocations_left = 1000;
static void *host_alloc(u32 bytes)
{
    return allocations_left-- > 0 ? malloc(bytes) : NULL;
}
#define osos_import_alloc host_alloc
#define osos_import_free free

static _Alignas(8) uint8_t layout_manager[0x100], selection[8], app[App_disk_mode_state + 1];
static void *app_pointer = app;
#undef ADDR_App
#define ADDR_App (&app_pointer)
static void *host_UI_GetLayoutManager(void) { return layout_manager; }
/* For a function of the header no test calls. */
static void *host_ScreenDefinition_GetOrInsertLayout(void *d, u32 layout) { return NULL; }
static void host_Controller_AssignEventMap(void *c, void *events) {}
static void host_UI_ClearLayoutEventTables(void *layout) {}
static u32 focused, picked;
static int no_text;
static void *host_UI_GetSelectionModel(void) { return selection; }
static void *host_ScreenLockService_Get(void) { return app; }
static u32 host_ScreenLockService_GetFocusedDigit(void *s) { return focused; }
static const char *typed[4] = {"0", "0", "0", "0"};
static int host_ScreenLockService_GetProperty(void *s, u32 type, u32 property,
                                              uintptr_t *out)
{
    assert(type == Resource_String && property - Property_ScreenLockDigit0 < 4);
    *out = (uintptr_t)typed[property - Property_ScreenLockDigit0];
    return !no_text;
}
#undef RV_METHOD
#define RV_METHOD(object, slot, type) ((type)host_index)
static int host_index(void *model) { return (int)picked; }

#include "../../../core/runtime/ui/native/native_resources.c"
#undef RV_FIELD
#define FIELD_u32 uint32_t
#define FIELD_uint8_t uint8_t
#define FIELD_uint16_t uint16_t
#define FIELD_void void
#define RV_FIELD(base, offset, type)                                                   \
    (((struct __attribute__((packed)) { FIELD_##type at; } *)                          \
      ((uint8_t *)(base) + (offset)))->at)
#pragma GCC diagnostic ignored "-Waddress-of-packed-member"
/* rvx_recording_draw.c tests the other screens. */
#include "../../../core/runtime/libraries/pages/drawn.h"
struct drawn_group page_recording_group;
void page_list_pass(void) {}
void page_radio_pass(void) {}
void page_home_pass(void) {}
void page_view_idle(void) {}
static uint8_t backlight = BacklightState_On;
#undef ADDR_Backlight_state
#define ADDR_Backlight_state (&backlight)
#include "../../../core/runtime/libraries/pages/drawn.c"
#include "../../../core/runtime/libraries/pages/lock.c"

#define layouts lock_layouts
enum { LAYOUTS = sizeof lock_layouts / sizeof *lock_layouts };

void *rvx_bank;
struct frame *rvx_drawing;

/* The stack of Apple's screens, from the top down. */
static _Alignas(8) uint8_t controllers[DEPTH][0x100];
static u32 screens_of[DEPTH];
static uint8_t definitions[DEPTH][0x100];
static void show(u32 top, u32 below, u32 layout)
{
    const u32 ids[DEPTH] = {top, below, RES_MainMenus_Main_Screen};
    for (int i = 0; i < DEPTH; i++) {
        void *next = i + 1 < DEPTH ? controllers[i + 1] : NULL;
        screens_of[i] = ids[i];
        memcpy(controllers[i] + ScreenController_below, &next, sizeof next);
    }
    RV_FIELD(layout_manager, LayoutManager_layout, u32) = layout;
}
static int on_top = 1;
void *rvx_top_controller(void) { return on_top ? controllers[0] : NULL; }
u32 rvx_screen_id(void *c)
{
    return screens_of[((uint8_t *)c - controllers[0]) / sizeof controllers[0]];
}
uint8_t *apple_definition(void *c)
{
    return definitions[((uint8_t *)c - controllers[0]) / sizeof controllers[0]];
}
const void *apple_resource(u32 type, u32 id)
{
    u32 bytes;
    return host_resource(NULL, type, id, &bytes);
}

static int template_fails;
uint32_t core_template(enum core_template which)
{
    assert(which == CORE_TEMPLATE_DRAWN);
    return template_fails ? 0 : TEMPLATE;
}
static unsigned styles;
void core_clone_set_style(uint32_t layout, uint32_t template, int16_t enter, int16_t leave)
{
    assert(template == TEMPLATE && enter == InstanceStyle_InPlace && leave == enter);
    styles++;
}

static Pkg interface, other;
static const Pkg *holds;
const Pkg *page_interface(void) { return holds; }
int page_bind_hooks(void) { return RV_OK; }
static int started;
int rvx_ready(void) { return started; }
static int tried;
static int on_trial(const Pkg *p) { return p == &interface && tried; }
static const struct rvx_trial_calls trial_calls = {.on_trial = on_trial};
static int trial_missing;
const struct rvx_trial_calls *rvx_trial_library(int load_it)
{
    return trial_missing ? NULL : &trial_calls;
}
u32 rvx_enter(const Pkg *p)
{
    assert(p == &interface);
    return 7;
}
void rvx_leave(u32 outer) { assert(outer == 7); }
static struct cached_bitmap picture;
static unsigned retries;
void rvx_clear_cached_bitmaps(struct cached_bitmap **list) { *list = NULL; }
void rvx_forget_missing_bitmaps(struct cached_bitmap **list) { retries++; }
static unsigned redraws;
void rvx_invalidate(const int32_t *r)
{
    assert(!r[0] && !r[1] && r[2] == RVX_SCREEN_HEIGHT && r[3] == RVX_SCREEN_WIDTH);
    redraws++;
}

static struct rv_lock_screen got;
static unsigned draws_seen;
static void lock_draw(const struct context *ctx, int width, int height)
{
    assert(ctx->self == &interface && !ctx->controller && width == 320 && height == 240);
    got = *(const struct rv_lock_screen *)ctx->arg;
    draws_seen++;
    assert(rv_interface_lock_set((rv_extension_handle)&interface, NULL, 0) == RV_BAD_CONTEXT);
}
/* The buttons of a drawn screen. */
static int takes, closes, inputs;
static int lock_input(const struct context *ctx, const struct input *in)
{
    assert(ctx->self == &interface && !ctx->controller && in->button == RV_BUTTON_NEXT);
    assert(((const struct rv_lock_screen *)ctx->arg)->kind == RV_LOCK_KIND_IPOD);
    inputs++;
    if (closes)
        on_top = 0;
    return takes;
}
static int resets;
void rvx_input_reset(void) { resets++; }
void rvx_input_forget(const struct frame *f) { assert(f->screen->canvas.draw); }
int rvx_screen_input(struct frame *f, u32 kind, void *event)
{
    const struct input in = {.kind = RV_INPUT_KIND_PRESS, .button = RV_BUTTON_NEXT};
    assert(kind == InputEvent_ButtonDown && !f->ctx.controller);
    assert(f->screen->canvas.menu_long_press && !f->screen->canvas.wheel_motion);
    return f->screen->canvas.input(&f->ctx, &in);
}
static const struct screen buttons = {.id = "buttons",
                                      .kind = RV_SCREEN_KIND_CANVAS,
                                      .canvas = {.draw = lock_draw,
                                                 .input = lock_input,
                                                 .full_screen = 1,
                                                 .menu_long_press = 1}};
static const struct screen declared = {
    .id = "lock", .kind = RV_SCREEN_KIND_CANVAS, .canvas = {.draw = lock_draw, .full_screen = 1}};
const struct screen *page_canvas_of(const Pkg *p, const char *id)
{
    return !strcmp(id, declared.id) ? &declared : !strcmp(id, buttons.id) ? &buttons : NULL;
}

/* A list of one block, or of two instances whose second is `template`. */
static u32 list_of(uint8_t *out, const u32 *a, const u32 *b, u32 words)
{
    struct core_writer w = {out, 0};
    core_write_word(&w, b ? 2 : 1);
    for (const u32 *each = a; each; each = each == a ? b : NULL) {
        u32 begin = core_write_block_begin(&w, 3);
        core_write_bytes(&w, each, words * 4);
        core_write_block_end(&w, begin);
    }
    return w.at;
}

static void apple_layouts(void)
{
    uint8_t out[256];
    for (u32 i = 0; i < LAYOUTS; i++) {
        const u32 ssin = FIRST_SSIN + i;
        u32 first[WORDS] = {0}, second[WORDS] = {0};
        first[SsinInstance_template / 4] = RES_StatusBar_Template;
        second[SsinInstance_template / 4] = RES_FullScreenImage_Template;
        second[SsinInstance_layout_events_id / 4] = 0x99;
        host_set(NULL, Resource_SLyt, layouts[i].layout, out, list_of(out, &ssin, NULL, 1));
        host_set(NULL, Resource_SSin, ssin, out, list_of(out, first, second, WORDS));
    }
}

static int set(const char *id, u32 kinds)
{
    return rv_interface_lock_set((rv_extension_handle)&interface, id, kinds);
}

static void test_results(void)
{
    assert(set("lock", RV_LOCKS_ALL) == RV_NOT_FOUND); /* it draws no pages */
    holds = &other;
    assert(set("lock", RV_LOCKS_ALL) == RV_NOT_FOUND && set(NULL, 0) == RV_NOT_FOUND);
    holds = &interface;
    assert(set("lock", 0) == RV_BAD_ARGUMENT);
    assert(set("lock", RV_LOCKS_ALL + 1) == RV_BAD_ARGUMENT);
    assert(set("none", RV_LOCKS_ALL) == RV_NOT_FOUND);
    assert(set("lock", RV_LOCKS_ALL) == RV_NOT_READY);
    started = 1;
    template_fails = 1;
    assert(set("lock", RV_LOCKS_ALL) == RV_NO_MEMORY && !styles);
    template_fails = 0;
    allocations_left = 4; /* the memory ends at the fifth layout */
    assert(set("lock", RV_LOCKS_ALL) == RV_NO_MEMORY && styles == 4);
    show(RES_LockediPod_Screen, 0, RES_LockediPod_Default_Layout);
    assert(!page_drawn_frame());
    allocations_left = 1000;
    assert(set("lock", RV_LOCKS_ALL) == RV_OK);
    assert(set("lock", RV_LOCKS_ALL) == RV_OK);
}

/* One more instance in each layout, the others unchanged. */
static void test_layouts(void)
{
    assert(LAYOUTS == 15 && styles == LAYOUTS);
    for (u32 i = 0; i < LAYOUTS; i++) {
        u32 bytes;
        struct core_block b;
        const void *all = host_resource(NULL, Resource_SSin, FIRST_SSIN + i, &bytes);
        assert(core_blocks_count(all) == 3 && bytes == 4 + 3 * (8 + WORDS * 4));
        const u32 templates[] = {RES_StatusBar_Template, RES_FullScreenImage_Template,
                                 TEMPLATE};
        for (u32 n = 0; n < 3; n++) {
            assert(core_block_at(all, n, &b) && b.kind == 3 && b.bytes == WORDS * 4);
            assert(core_word_at(b.data, SsinInstance_template) == templates[n]);
        }
        /* The firmware reads both of the views' lists. */
        u32 views = core_word_at(b.data, SsinInstance_layout_events_id);
        const void *names = host_resource(NULL, Resource_VLyt, views, &bytes);
        assert(names && bytes == 4 && !core_blocks_count(names));
        names = host_resource(NULL, Resource_TEVT, views, &bytes);
        assert(names && bytes == 4 && !core_blocks_count(names));
    }
}

static int drawn_now(void)
{
    struct frame *f = page_drawn_frame();
    if (!f)
        return 0;
    assert(!f->page && f->ctx.self == &interface && f->screen->canvas.full_screen);
    rvx_drawing = f;
    f->screen->canvas.draw(&f->ctx, 320, 240);
    rvx_drawing = NULL;
    return 1;
}

static void test_state(void)
{
    static const u32 screen_of[] = {
        [RV_LOCK_KIND_IPOD] = RES_LockediPod_Screen,
        [RV_LOCK_KIND_CODE] = RES_Lock_Screen,
        [RV_LOCK_KIND_QUESTION] = RES_LockConfirmation_Screen,
        [RV_LOCK_KIND_VOLUME] = RES_VolumeLimitLock_Screen,
    };
    typed[0] = "1", typed[1] = "2", typed[2] = "3", typed[3] = "4";
    focused = 2;
    picked = 5;
    for (u32 i = 0; i < LAYOUTS; i++) {
        show(screen_of[layouts[i].kind], 0, layouts[i].layout);
        assert(drawn_now() && got.kind == layouts[i].kind && got.step == layouts[i].step);
        int digits = got.step >= RV_LOCK_STEP_ENTER && got.step <= RV_LOCK_STEP_CONFIRM;
        for (int d = 0; d < 4; d++)
            assert(got.digits[d] == (digits ? d + 1 : 0));
        assert(got.selected == (digits ? 2 : got.step == RV_LOCK_STEP_CHOOSE ? 1 : -1));
        show(screen_of[(layouts[i].kind + 1) % 4], 0, layouts[i].layout);
        assert(!drawn_now()); /* the layout of another screen */
    }
    show(RES_LockConfirmation_Screen, 0, RES_LockConfirmation_Lock_Layout);
    picked = 0;
    assert(drawn_now() && !got.selected);
    show(RES_LockediPod_Screen, 0, RES_LockediPod_Unlock_Layout);
    no_text = 1;
    assert(drawn_now() && !got.digits[0] && !got.digits[3]);
    no_text = 0;
}

/* Apple's picture shows. */
static void test_refuses(void)
{
    show(RES_LockediPod_Screen, 0, RES_LockediPod_Locked_Layout);
    assert(drawn_now() && page_drawn_drawer() == &interface);
    app[App_disk_mode_state] = DiskModeState_Idle + 1;
    assert(!drawn_now() && !page_drawn_drawer());
    app[App_disk_mode_state] = DiskModeState_Idle;
    assert(set("lock", RV_LOCK_BIT(RV_LOCK_KIND_CODE)) == RV_OK && !drawn_now());
    assert(set("lock", RV_LOCKS_ALL) == RV_OK);
    tried = 1;
    assert(!drawn_now());
    trial_missing = 1;
    assert(!drawn_now());
    trial_missing = tried = 0;
    assert(drawn_now());
    show(RES_ChargingMode_Screen, RES_LockediPod_Screen, RES_LockediPod_Locked_Layout);
    assert(!drawn_now());
    show(RES_LockediPod_Screen, 0, 0x1234);
    assert(!drawn_now());
}

static void test_pass(void)
{
    uint16_t *saved = rvx_saved_transition();
    show(RES_LockediPod_Screen, 0, RES_LockediPod_Unlock_Layout);
    *saved = Transition_Standard;
    page_drawn_pass();
    assert(drawn_now());
    redraws = 0;
    page_drawn_pass();
    assert(!redraws && *saved == Transition_Instant); /* for a screen that comes over it */

    /* The first draw of an opened screen is a whole one. A later one can be a part. */
    seen.group = NULL;
    assert(drawn_now());
    page_drawn_pass();
    assert(!redraws);
    typed[2] = "8";
    assert(drawn_now());
    page_drawn_pass();
    assert(redraws == 1 && drawn_now());
    page_drawn_pass();
    assert(redraws == 1);

    /* The dark display does not change. */
    typed[2] = "3";
    backlight = BacklightState_Off;
    page_drawn_pass();
    assert(redraws == 1);
    backlight = BacklightState_On;
    page_drawn_pass();
    assert(redraws == 2 && drawn_now());
    redraws = 0;

    typed[3] = "9";
    page_drawn_pass();
    assert(redraws == 1 && drawn_now() && got.digits[3] == 9);
    page_drawn_pass();
    focused = 3;
    page_drawn_pass();
    assert(redraws == 2 && drawn_now() && got.selected == 3);

    /* One call for a draw, also when none comes. */
    focused = 1;
    for (int i = 0; i < 9; i++)
        page_drawn_pass();
    assert(redraws == 3 && !page_drawn_drawer() && drawn_now());
    redraws = 2;

    /* Below the charging screen it is not drawn, and comes back without a move. */
    show(RES_ChargingMode_Screen, RES_LockediPod_Screen, 0x1234);
    *saved = Transition_Standard;
    frame.bitmaps = &picture;
    retries = 0;
    page_drawn_pass();
    assert(!page_drawn_drawer() && *saved == Transition_Instant && frame.bitmaps);
    redraws = 2;
    show(RES_MainMenus_Main_Screen, 0, 0x1234);
    *saved = Transition_Standard;
    page_drawn_pass();
    assert(*saved == Transition_Standard && !frame.bitmaps && !retries);
    *saved = Transition_Hidden;
    show(RES_LockediPod_Screen, 0, RES_LockediPod_Locked_Layout);
    page_drawn_pass();
    assert(*saved == Transition_Hidden && redraws == 3 && retries == 1);
    on_top = 0;
    page_drawn_pass();
    on_top = 1;

    uint8_t *d = definitions[0];
    page_drawn_opens(controllers[0]);
    assert(RV_FIELD(d, ScreenDefinition_transition, uint16_t) == Transition_Instant);
    assert(*saved == Transition_Hidden);
    *saved = Transition_ScreenPush;
    page_drawn_opens(controllers[2]);
    assert(*saved == Transition_ScreenPush);
    page_drawn_opens(controllers[0]);
    assert(*saved == Transition_Instant);
    assert(!RV_FIELD(definitions[2], ScreenDefinition_transition, uint16_t));
}

static void test_gives_back(void)
{
    assert(drawn_now());
    redraws = 0;
    assert(set(NULL, 0) == RV_OK);
    assert(redraws == 1 && !page_drawn_drawer() && !drawn_now());
    page_drawn_pass();
    assert(redraws == 1);
    assert(set("lock", RV_LOCKS_ALL) == RV_OK && styles == LAYOUTS && drawn_now());
    holds = NULL;
    page_drawn_give_up();
    assert(redraws == 2 && !drawn_now());

    /* Its pictures go below another screen too. */
    holds = &interface;
    assert(set("lock", RV_LOCKS_ALL) == RV_OK && drawn_now());
    frame.bitmaps = &picture;
    show(RES_ChargingMode_Screen, RES_LockediPod_Screen, 0x1234);
    page_drawn_pass();
    assert(frame.bitmaps);
    page_drawn_give_up();
    assert(!frame.bitmaps);
}

static void test_text(void)
{
    char kept[6] = "";
    assert(!page_drawn_text(kept, sizeof kept, NULL) && !*kept);
    assert(page_drawn_text(kept, sizeof kept, "KEXP") && !strcmp(kept, "KEXP"));
    assert(!page_drawn_text(kept, sizeof kept, "KEXP"));
    assert(page_drawn_text(kept, sizeof kept, "KEX") && !strcmp(kept, "KEX"));
    assert(page_drawn_text(kept, sizeof kept, "12345") && !strcmp(kept, "12345"));
    assert(page_drawn_text(kept, sizeof kept, "1234\xc3\xa4") && !strcmp(kept, "1234"));
    assert(!page_drawn_text(kept, sizeof kept, "1234\xc3\xa4"));
    assert(page_drawn_text(kept, sizeof kept, NULL) && !*kept);
}

static void test_input(void)
{
    static uint8_t event[0x40];
    void *c = controllers[0];
    RV_FIELD(event, InputEvent_kind, u32) = InputEvent_ButtonDown;
    show(RES_LockediPod_Screen, 0, RES_LockediPod_Unlock_Layout);
    assert(set("lock", RV_LOCKS_ALL) == RV_OK && drawn_now());
    assert(!page_drawn_input(&page_lock_group, c, event)); /* it has no input */
    resets = 0;
    assert(set("buttons", RV_LOCKS_ALL) == RV_OK && resets == 1);
    assert(!page_drawn_input(&page_lock_group, c, event) && !inputs); /* not drawn yet */
    assert(drawn_now());
    assert(!page_drawn_input(&page_lock_group, c, event) && inputs == 1);
    takes = 1;
    /* The next draw is still to come. */
    typed[2] = "6";
    page_drawn_pass();
    assert(!page_drawn_drawer());
    assert(page_drawn_input(&page_lock_group, c, event) && inputs == 2);
    assert(!page_drawn_input(&page_recording_group, c, event));
    assert(!page_drawn_input(&page_lock_group, controllers[1], event) && inputs == 2);
    /* A callback that closed the screen took the button. */
    takes = 0, closes = 1;
    assert(page_drawn_input(&page_lock_group, c, event) && inputs == 3);
    on_top = 1, closes = 0;
    page_drawn_opens(c);
    assert(resets == 2);
    /* Before the first draw. */
    assert(!page_drawn_drawer() && page_drawn_input(&page_lock_group, c, event) == takes);
    assert(inputs == 4);
    assert(set(NULL, 0) == RV_OK);
}

int main(void)
{
    app[App_disk_mode_state] = DiskModeState_Idle;
    apple_layouts();
    test_results();
    test_layouts();
    test_state();
    test_refuses();
    test_pass();
    test_gives_back();
    test_text();
    assert(draws_seen);
    test_input();
    puts("PASS: lock screens of an interface");
    return 0;
}
