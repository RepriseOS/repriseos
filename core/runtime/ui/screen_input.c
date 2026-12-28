/* SPDX-License-Identifier: GPL-3.0-only */
/* The wheel and the buttons on slider, canvas and status screens. */

#include "screens.h"
#include "osos.h"

/* Wheel motion per step, as the stock menu lists count it: their MenuView
 * overrides the accumulator's threshold with 4 for an ordinary row height and
 * raises the multiplier ceiling to 32. */
enum { WHEEL_THRESHOLD = 4, WHEEL_INTERVAL = 350, WHEEL_MAX_MULTIPLIER = 32 };
static u32 wheel[WheelAccumulator_bytes / 4];
/* The buttons whose press the screen on top consumed, so their release is its
 * too, and the screen that saw them. */
static uint8_t pressed;
static const struct frame *pressed_frame;

void rvx_input_reset(void)
{
    /* The constructor registers the accumulator in a system-wide list.
     * All screens share this one, so only reset motion on subsequent opens. */
    static uint8_t wheel_ready;
    if (wheel_ready) {
        osos_wheel_accumulator_reset(wheel);
    } else {
        osos_wheel_accumulator_init(wheel, WHEEL_THRESHOLD, 1, WHEEL_INTERVAL);
        typedef void (*SetMax)(void *, int);
        ((SetMax)ADDR_WheelAccumulator_SetMaxMultiplier)(wheel, WHEEL_MAX_MULTIPLIER);
        wheel_ready = 1;
    }
}

void rvx_input_forget(const struct frame *f)
{
    if (pressed_frame == f)
        pressed_frame = NULL;
}

/* 1 when the value changed. */
static int slide(struct frame *f, int steps)
{
    const struct screen *s = f->screen;
    int value = rvx_shown_value(f->ctx.self, s->choice.key);
    int last = (int)s->choice.count - 1;
    if (last < 0)
        return 0;
    value = value < 0 ? 0 : value > last ? last : value;
    int next = value + steps < 0 ? 0 : value + steps > last ? last : value + steps;
    if (next == value)
        return 0;
    rvx_set_int(f->ctx.self, s->choice.key, next);
    return 1;
}

/* The centre button of a headphone remote and the volume keys of a headphone
 * remote or an accessory reach an extension built for API 2.40. */
static int key_of(const Pkg *p, u32 key)
{
    int remote = p->manifest->minimum_api >= ((RVX_API_MAJOR << 16) | 40);
    switch (key) {
    case UIKey_Center:
        return RV_BUTTON_CENTER;
    case UIKey_Menu:
        return RV_BUTTON_MENU;
    case UIKey_Previous:
        return RV_BUTTON_PREVIOUS;
    case UIKey_Next:
        return RV_BUTTON_NEXT;
    case UIKey_Play:
        return RV_BUTTON_PLAY;
    case UIKey_MikeyCenter:
        return remote ? RV_BUTTON_REMOTE_CENTER : -1;
    case UIKey_MikeyVolumeUp:
    case UIKey_RemoteVolumeUp:
    case UIKey_AudioVolumeUp:
        return remote ? RV_BUTTON_VOLUME_UP : -1;
    case UIKey_MikeyVolumeDown:
    case UIKey_RemoteVolumeDown:
    case UIKey_AudioVolumeDown:
        return remote ? RV_BUTTON_VOLUME_DOWN : -1;
    default:
        return -1;
    }
}

/* 1 when the screen consumed the event; what it leaves goes to Apple's
 * handler, which runs the layout's bindings (Menu pops). A release goes where
 * its press went. */
int rvx_screen_input(struct frame *f, u32 kind, void *e)
{
    const struct screen *s = f->screen;
    struct input in = {0};
    if (kind == InputEvent_Wheel) {
        u32 speed = ((u32(*)(void *))ADDR_WheelEvent_GetSpeed)(e);
        osos_wheel_decode(e);
        int steps = osos_wheel_accumulator_step(
            wheel, RV_FIELD(e, InputEvent_wheel_delta, int32_t), speed);
        if (!steps)
            return 1;
        /* One detent moves one step, as a stock list does, unless the wheel
         * turns fast enough to scroll by more. */
        if (((int (*)(void *, u32))ADDR_WheelAccumulator_IsSlowTurn)(wheel, speed))
            steps = steps > 0 ? 1 : -1;
        if (s->kind == RV_SCREEN_KIND_SLIDER) {
            if (slide(f, steps))
                ((void (*)(void))ADDR_Clicker_PlayClick)();
            return 1;
        }
        in.kind = RV_INPUT_WHEEL;
        in.delta = (int16_t)steps;
    } else if (kind == InputEvent_ButtonDown || kind == InputEvent_ButtonUp ||
               kind == InputEvent_ButtonPressAndHold || kind == InputEvent_ButtonDoubleClick ||
               kind == InputEvent_ButtonDoubleClickAndHold ||
               kind == InputEvent_ButtonTripleClick) {
        int key = key_of(f->ctx.self, osos_button_ui_key(e));
        int clicks = kind == InputEvent_ButtonDoubleClick ||
                     kind == InputEvent_ButtonDoubleClickAndHold ||
                     kind == InputEvent_ButtonTripleClick;
        /* A held Menu is the system's way to the main menu. Only the remote's
         * centre button counts clicks. */
        if (key < 0 || (kind == InputEvent_ButtonPressAndHold && key == RV_BUTTON_MENU) ||
            (clicks && key != RV_BUTTON_REMOTE_CENTER))
            return 0;
        if (s->kind == RV_SCREEN_KIND_SLIDER) {
            if ((key != RV_BUTTON_PREVIOUS && key != RV_BUTTON_NEXT) ||
                kind == InputEvent_ButtonPressAndHold)
                return 0;
            if (kind == InputEvent_ButtonDown)
                slide(f, key == RV_BUTTON_NEXT ? 1 : -1);
            return 1;
        }
        in.kind = kind == InputEvent_ButtonDown                 ? RV_INPUT_PRESS
                  : kind == InputEvent_ButtonPressAndHold       ? RV_INPUT_LONG_PRESS
                  : kind == InputEvent_ButtonDoubleClick        ? RV_INPUT_DOUBLE_CLICK
                  : kind == InputEvent_ButtonDoubleClickAndHold ? RV_INPUT_DOUBLE_CLICK_HOLD
                  : kind == InputEvent_ButtonTripleClick        ? RV_INPUT_TRIPLE_CLICK
                                                                : RV_INPUT_RELEASE;
        in.button = (uint8_t)key;
    } else {
        return 0;
    }
    void *controller = f->ctx.controller;
    int consumed = s->kind == RV_SCREEN_KIND_STATUS ?
                   s->status.input && s->status.input(&f->ctx, &in) :
                   s->kind == RV_SCREEN_KIND_CANVAS && s->canvas.input &&
                   s->canvas.input(&f->ctx, &in);
    if (rvx_frame_of(controller) != f) /* the callback closed the screen */
        return 1;
    /* Apple acts on the release of the remote's centre button, so the
     * callback decides for each of its events. */
    if ((in.kind != RV_INPUT_PRESS && in.kind != RV_INPUT_RELEASE) ||
        in.button == RV_BUTTON_REMOTE_CENTER)
        return consumed;
    uint8_t bit = (uint8_t)(1u << in.button);
    if (f != pressed_frame) {
        pressed = 0;
        pressed_frame = f;
    }
    if (in.kind == RV_INPUT_PRESS) {
        pressed = consumed ? pressed | bit : pressed & ~bit;
        return consumed;
    }
    consumed = (pressed & bit) != 0;
    pressed &= ~bit;
    return consumed;
}
