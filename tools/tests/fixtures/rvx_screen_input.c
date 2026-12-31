/* SPDX-License-Identifier: GPL-3.0-only */
/* What a canvas gets of the wheel and of a held Menu. */
#include <assert.h>
#include <string.h>
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/resident/patch.h"
#undef PATCH_ARM
#define PATCH_ARM
#include "../../../core/runtime/internal.h"
#include "../../../core/runtime/ui/screens.h"
#include "../../../core/runtime/ui/pages.h"
#undef _Static_assert

static int turned, slow, calls, answer;
static struct input last;
static struct frame *open_frame;
static uint32_t speed_of(void *e) { (void)e; return 0; }
static int is_slow(void *w, uint32_t s) { (void)w; (void)s; return slow; }
static void click(void) {}
static uint32_t clock_us(void) { return 0; }
static void set_max(void *w, int m) { (void)w; (void)m; }
#undef ADDR_WheelEvent_GetSpeed
#define ADDR_WheelEvent_GetSpeed speed_of
#undef ADDR_WheelAccumulator_IsSlowTurn
#define ADDR_WheelAccumulator_IsSlowTurn is_slow
#undef ADDR_WheelAccumulator_SetMaxMultiplier
#define ADDR_WheelAccumulator_SetMaxMultiplier set_max
#undef ADDR_Clock_GetMicroseconds
#define ADDR_Clock_GetMicroseconds clock_us
#undef ADDR_Clicker_PlayClick
#define ADDR_Clicker_PlayClick click
#define osos_wheel_accumulator_reset(w) ((void)(w))
#define osos_wheel_accumulator_init(w, t, m, i) ((void)(w))
#define osos_wheel_decode(e) ((void)(e))
#define osos_wheel_accumulator_step(w, d, s) ((void)(w), (void)(d), (void)(s), turned)
#define osos_button_ui_key(e) (((uint32_t *)(e))[7])
#include "../../../core/runtime/ui/screen_input.c"

struct frame *rvx_frame_of(void *c) { return c ? open_frame : NULL; }
int rvx_slide(struct frame *f, int steps) { (void)f, (void)steps; return 0; }
static int left, went_back;
void rvx_controls_page_left(struct frame *f, int back)
{
    assert(f->control);
    left++;
    went_back = back;
}
static int viewed, view_answer;
static int view_input(struct frame *f, const struct input *in)
{
    (void)f, (void)in;
    viewed++;
    return view_answer;
}
const struct rvx_pages_calls *rvx_pages_library(void)
{
    static const struct rvx_pages_calls pages = {.view_input = view_input};
    return &pages;
}
int rvx_set_int(Pkg *p, uint16_t k, int32_t v) { (void)p; (void)k; (void)v; return 0; }

static int input(const struct context *ctx, const struct input *in)
{
    (void)ctx;
    calls++;
    last = *in;
    return answer;
}

static struct screen canvas = {.kind = RV_SCREEN_KIND_CANVAS, .canvas = {.input = input}};
static struct frame frame = {.screen = &canvas};

static int send(uint32_t kind, uint32_t key, int32_t motion, uint32_t flags, uint32_t *after)
{
    uint32_t e[8] = {0};
    e[InputEvent_kind / 4] = kind;
    if (kind == InputEvent_Wheel) {
        e[InputEvent_wheel_delta / 4] = (uint32_t)motion;
        e[InputEvent_wheel_flags / 4] = flags;
    }
    e[7] = key;
    calls = 0;
    memset(&last, 0, sizeof last);
    int result = rvx_screen_input(&frame, kind, e);
    if (after)
        *after = e[InputEvent_kind / 4];
    return result;
}

int main(void)
{
    uint32_t kind;
    frame.ctx.controller = &frame;
    open_frame = &frame;

    /* Without the fields: whole steps only, and a held Menu is Apple's. */
    assert(send(InputEvent_Wheel, 0, 2, WheelTouch_Down, NULL) == 1 && !calls);
    turned = 3;
    answer = 1;
    assert(send(InputEvent_Wheel, 0, 12, WheelTouch_Down, NULL) == 1 && calls == 1);
    assert(last.delta == 3 && !last.motion && !last.touched);
    assert(!send(InputEvent_ButtonPressAndHold, UIKey_Menu, 0, 0, &kind) && !calls);
    assert(kind == InputEvent_ButtonPressAndHold);

    canvas.canvas.wheel_motion = 1;
    turned = 0;
    slow = 1;
    answer = 0;
    assert(send(InputEvent_Wheel, 0, -2, WheelTouch_Down, NULL) == 1 && calls == 1);
    assert(last.kind == RV_INPUT_KIND_WHEEL && !last.delta && last.motion == -2 && last.touched);
    assert(send(InputEvent_Wheel, 0, 0, 0, NULL) == 1 && calls == 1);
    assert(!last.motion && !last.touched);
    turned = -5;
    assert(!send(InputEvent_Wheel, 0, -9, WheelTouch_Down, NULL) && last.delta == -1);

    canvas.canvas.menu_long_press = 1;
    answer = 1;
    assert(send(InputEvent_ButtonPressAndHold, UIKey_Menu, 0, 0, &kind) == 1 && calls == 1);
    assert(last.kind == RV_INPUT_KIND_LONG_PRESS && last.button == RV_BUTTON_MENU);
    answer = 0;
    assert(!send(InputEvent_ButtonPressAndHold, UIKey_Menu, 0, 0, NULL) && calls == 1);

    /* The way out runs without the callback, also on a canvas without the field. */
    answer = 1;
    for (int field = 0; field < 2; field++) {
        canvas.canvas.menu_long_press = (uint8_t)field;
        assert(!send(InputEvent_ButtonLongPressAndHold, UIKey_Menu, 0, 0, &kind));
        assert(kind == InputEvent_ButtonPressAndHold && !calls);
        assert(!send(InputEvent_ButtonLongPressAndHold, UIKey_Play, 0, 0, &kind));
        assert(kind == InputEvent_ButtonLongPressAndHold && !calls);
    }

    /* The canvas in place of the Main menu stays for a Menu held on. */
    frame.root = 1;
    assert(!send(InputEvent_ButtonLongPressAndHold, UIKey_Menu, 0, 0, &kind));
    assert(kind == InputEvent_ButtonLongPressAndHold && !calls);
    assert(send(InputEvent_ButtonPressAndHold, UIKey_Menu, 0, 0, NULL) == 1 && calls == 1);
    frame.root = 0;

    /* A release whose press went to another screen. */
    static const uint32_t keys[] = {UIKey_Center, UIKey_Play, UIKey_Previous, UIKey_Next};
    for (unsigned i = 0; i < 4; i++)
        for (answer = 0; answer < 2; answer++) {
            assert(send(InputEvent_ButtonUp, keys[i], 0, 0, NULL) == 1 && !calls);
            assert(send(InputEvent_ButtonDown, keys[i], 0, 0, NULL) == answer && calls == 1);
            assert(send(InputEvent_ButtonUp, keys[i], 0, 0, NULL) == answer && calls == 1);
            assert(last.kind == RV_INPUT_KIND_RELEASE);
            assert(send(InputEvent_ButtonDown, keys[i], 0, 0, NULL) == answer && calls == 1);
            assert(send(InputEvent_ButtonPressAndHold, keys[i], 0, 0, NULL) == answer);
            assert(calls == 1);
            /* Another screen took the button meanwhile. */
            struct frame above = {.screen = &canvas, .ctx.controller = &above};
            open_frame = &above;
            assert(rvx_screen_input(&above, InputEvent_ButtonDown,
                                    (uint32_t[8]){[7] = keys[i]}) == answer);
            open_frame = &frame;
            assert(send(InputEvent_ButtonUp, keys[i], 0, 0, NULL) == 1 && !calls);
        }
    answer = 0;
    assert(!send(InputEvent_ButtonUp, UIKey_Menu, 0, 0, NULL) && calls == 1);
    /* Apple's volume stops with it. */
    assert(!send(InputEvent_ButtonUp, UIKey_RemoteVolumeUp, 0, 0, NULL) && !calls);
    assert(!send(InputEvent_ButtonUp, UIKey_AudioVolumeDown, 0, 0, NULL) && !calls);
    /* No release followed the long press, and one of Apple's screens is no frame. */
    send(InputEvent_ButtonDown, UIKey_Center, 0, 0, NULL);
    send(InputEvent_ButtonPressAndHold, UIKey_Center, 0, 0, NULL);
    assert(send(InputEvent_ButtonUp, UIKey_Center, 0, 0, NULL) == 1 && !calls);
    send(InputEvent_ButtonDown, UIKey_Center, 0, 0, NULL);
    rvx_input_covered(&frame);
    assert(send(InputEvent_ButtonUp, UIKey_Center, 0, 0, NULL) == 1 && !calls);

    /* A drawn progress page keeps its buttons. */
    static const struct screen progress = {.kind = RV_SCREEN_KIND_PROGRESS};
    frame.page = &progress;
    assert(send(InputEvent_ButtonPressAndHold, UIKey_Menu, 0, 0, NULL) == 1 && !calls);
    assert(!send(InputEvent_ButtonLongPressAndHold, UIKey_Menu, 0, 0, &kind));
    assert(kind == InputEvent_ButtonLongPressAndHold && !calls);

    /* A page of Now Playing: the centre button and Menu leave it unless the canvas takes the
     * press or it is held. Another canvas stays. */
    frame.page = NULL;
    for (int page = 0; page < 2; page++)
        for (answer = 0; answer < 2; answer++) {
            frame.control = (uint16_t)page;
            left = 0;
            send(InputEvent_ButtonDown, UIKey_Center, 0, 0, NULL);
            assert(!left);
            assert(send(InputEvent_ButtonUp, UIKey_Center, 0, 0, NULL) == (page || answer));
            assert(left == (page && !answer));
            send(InputEvent_ButtonDown, UIKey_Center, 0, 0, NULL);
            send(InputEvent_ButtonPressAndHold, UIKey_Center, 0, 0, NULL);
            send(InputEvent_ButtonUp, UIKey_Center, 0, 0, NULL);
            send(InputEvent_ButtonDown, UIKey_Next, 0, 0, NULL);
            send(InputEvent_ButtonUp, UIKey_Next, 0, 0, NULL);
            assert(left == (page && !answer) && !went_back);
            send(InputEvent_ButtonDown, UIKey_Menu, 0, 0, NULL);
            send(InputEvent_ButtonUp, UIKey_Menu, 0, 0, NULL);
            assert(left == 2 * (page && !answer) && went_back == (page && !answer));
            went_back = 0;
        }
    frame.control = 0;

    /* In place of one of Apple's screens the view takes what the canvas leaves. */
    pressed_frame = NULL;
    frame.control = 0;
    frame.ctx.controller = &frame;
    open_frame = &frame;
    answer = 0, viewed = 0, view_answer = 1;
    assert(!send(InputEvent_ButtonDown, UIKey_Center, 0, 0, NULL) && !viewed);
    pressed_frame = NULL;
    frame.stock_screen = 1;
    assert(send(InputEvent_ButtonDown, UIKey_Center, 0, 0, NULL) == 1 && viewed == 1);
    assert(send(InputEvent_ButtonUp, UIKey_Center, 0, 0, NULL) == 1 && viewed == 2);
    answer = 1;
    assert(send(InputEvent_ButtonDown, UIKey_Center, 0, 0, NULL) == 1 && viewed == 2);
    frame.stock_screen = 0;
    return 0;
}
