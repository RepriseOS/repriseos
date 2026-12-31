/* SPDX-License-Identifier: GPL-3.0-only */
/* The wheel and the buttons on slider, canvas and status screens. */

#include "screens.h"
#include "pages.h"
#include "osos.h"

/* Wheel motion per step, as the stock menu lists count it: their MenuView
 * overrides the accumulator's threshold with 4 for an ordinary row height and
 * raises the multiplier ceiling to 32. */
enum { WHEEL_THRESHOLD = 4, WHEEL_INTERVAL = 350, WHEEL_MAX_MULTIPLIER = 32 };
static u32 wheel[WheelAccumulator_bytes / 4];
/* The buttons whose press the screen on top saw and those of them it consumed, so
 * their release is its too, and the screen. */
static uint8_t seen, pressed;
static const struct frame *pressed_frame;
/* The canvas the last button event went to, and when. NULL for Menu: a held Menu
 * makes Apple's Navigator_PopToMainScreen push a controller over the Main menu,
 * which covers a canvas that opened nothing. */
static const struct frame *button_frame;
static u32 button_us;
/* A screen that opens within this time of a button opened by it: a canvas may
 * play an animation first. */
enum { OPENED_BY_BUTTON_US = 2000000 };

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
    if (button_frame == f)
        button_frame = NULL;
}

void rvx_input_covered(const struct frame *f)
{
    Pkg *p = f->root || f->page ? rvx_drawer(f) : NULL;
    if (p && button_frame == f &&
        NATIVE_CALL(Clock_GetMicroseconds)() - button_us < OPENED_BY_BUTTON_US)
        p->used = 1;
    if (pressed_frame == f)
        pressed_frame = NULL;
}

static int key_of(u32 key)
{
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
        return RV_BUTTON_REMOTE_CENTER;
    case UIKey_MikeyVolumeUp:
    case UIKey_RemoteVolumeUp:
    case UIKey_AudioVolumeUp:
        return RV_BUTTON_VOLUME_UP;
    case UIKey_MikeyVolumeDown:
    case UIKey_RemoteVolumeDown:
    case UIKey_AudioVolumeDown:
        return RV_BUTTON_VOLUME_DOWN;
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
        int whole = s->kind == RV_SCREEN_KIND_CANVAS && s->canvas.wheel_motion;
        if (!steps && !whole)
            return 1;
        /* One detent moves one step, as a stock list does, unless the wheel
         * turns fast enough to scroll by more. */
        if (steps && ((int (*)(void *, u32))ADDR_WheelAccumulator_IsSlowTurn)(wheel, speed))
            steps = steps > 0 ? 1 : -1;
        if (s->kind == RV_SCREEN_KIND_SLIDER) {
            if (rvx_slide(f, steps))
                ((void (*)(void))ADDR_Clicker_PlayClick)();
            return 1;
        }
        in.kind = RV_INPUT_KIND_WHEEL;
        in.delta = (int16_t)steps;
        if (whole) {
            in.motion = (int16_t)RV_FIELD(e, InputEvent_wheel_delta, int32_t);
            in.touched = (RV_FIELD(e, InputEvent_wheel_flags, u32) & WheelTouch_Down) != 0;
        }
    } else if (kind == InputEvent_ButtonDown || kind == InputEvent_ButtonUp ||
               kind == InputEvent_ButtonPressAndHold || kind == InputEvent_ButtonDoubleClick ||
               kind == InputEvent_ButtonDoubleClickAndHold ||
               kind == InputEvent_ButtonTripleClick) {
        int key = key_of(osos_button_ui_key(e));
        int clicks = kind == InputEvent_ButtonDoubleClick ||
                     kind == InputEvent_ButtonDoubleClickAndHold ||
                     kind == InputEvent_ButtonTripleClick;
        /* A drawn progress page keeps every button, as the stock one does. */
        if (f->page && f->page->kind == RV_SCREEN_KIND_PROGRESS &&
            (key < 0 || kind == InputEvent_ButtonPressAndHold || clicks))
            return 1;
        /* A held Menu is the system's way to the main menu. Only the remote's
         * centre button counts clicks. */
        if (key < 0 ||
            (kind == InputEvent_ButtonPressAndHold && key == RV_BUTTON_MENU &&
             !(s->kind == RV_SCREEN_KIND_CANVAS && s->canvas.menu_long_press)) ||
            (clicks && key != RV_BUTTON_REMOTE_CENTER))
            return 0;
        if (s->kind == RV_SCREEN_KIND_SLIDER) {
            if ((key != RV_BUTTON_PREVIOUS && key != RV_BUTTON_NEXT) ||
                kind == InputEvent_ButtonPressAndHold)
                return 0;
            if (kind == InputEvent_ButtonDown)
                rvx_slide(f, key == RV_BUTTON_NEXT ? 1 : -1);
            return 1;
        }
        in.kind = kind == InputEvent_ButtonDown           ? RV_INPUT_KIND_PRESS
                  : kind == InputEvent_ButtonPressAndHold ? RV_INPUT_KIND_LONG_PRESS
                  : kind == InputEvent_ButtonDoubleClick  ? RV_INPUT_KIND_DOUBLE_CLICK
                  : kind == InputEvent_ButtonDoubleClickAndHold
                      ? RV_INPUT_KIND_DOUBLE_CLICK_HOLD
                  : kind == InputEvent_ButtonTripleClick ? RV_INPUT_KIND_TRIPLE_CLICK
                                                         : RV_INPUT_KIND_RELEASE;
        in.button = (uint8_t)key;
        button_frame = key == RV_BUTTON_MENU ? NULL : f;
        button_us = NATIVE_CALL(Clock_GetMicroseconds)();
    } else {
        /* A second after press-and-hold the firmware reports the same button once
         * more. A canvas that took the held Menu leaves here: Apple's binding of
         * press-and-hold goes to the Main menu. The canvas in place of the Main
         * menu stays. */
        if (kind == InputEvent_ButtonLongPressAndHold &&
            s->kind == RV_SCREEN_KIND_CANVAS && !f->root && !f->menu_kept &&
            !(f->page && f->page->kind == RV_SCREEN_KIND_PROGRESS) &&
            key_of(osos_button_ui_key(e)) == RV_BUTTON_MENU)
            RV_FIELD(e, InputEvent_kind, u32) = InputEvent_ButtonPressAndHold;
        return 0;
    }
    uint8_t bit = (uint8_t)(1u << in.button);
    if (in.kind != RV_INPUT_KIND_WHEEL && f != pressed_frame) {
        seen = pressed = 0;
        pressed_frame = f;
    }
    int unseen = !(seen & bit);
    if (in.kind == RV_INPUT_KIND_PRESS)
        seen |= bit;
    else if (in.kind != RV_INPUT_KIND_WHEEL)
        seen &= ~bit; /* no release follows a long press */
    /* The press went to another screen. Apple's volume moves until it gets the
     * release. */
    if (in.kind == RV_INPUT_KIND_RELEASE && unseen && in.button != RV_BUTTON_MENU &&
        in.button != RV_BUTTON_REMOTE_CENTER)
        return in.button != RV_BUTTON_VOLUME_UP && in.button != RV_BUTTON_VOLUME_DOWN;
    void *controller = f->ctx.controller;
    int consumed = s->kind == RV_SCREEN_KIND_STATUS ?
                   s->status.input && s->status.input(&f->ctx, &in) :
                   s->kind == RV_SCREEN_KIND_CANVAS && s->canvas.input &&
                   s->canvas.input(&f->ctx, &in);
    if (!consumed && f->stock_screen && !f->page &&
        (!controller || rvx_frame_of(controller) == f)) {
        const struct rvx_pages_calls *pages = rvx_pages_library();
        consumed = pages && pages->view_input(f, &in);
    }
    /* The callback closed the screen. A drawn screen of Apple's has no controller. */
    if (controller && rvx_frame_of(controller) != f)
        return 1;
    if (in.kind == RV_INPUT_KIND_WHEEL && !in.delta)
        return 1;
    /* Apple acts on the release of the remote's centre button, so the
     * callback decides for each of its events. */
    if ((in.kind != RV_INPUT_KIND_PRESS && in.kind != RV_INPUT_KIND_RELEASE) ||
        in.button == RV_BUTTON_REMOTE_CENTER)
        return consumed;
    int kept = f->root && in.button == RV_BUTTON_MENU;
    if (in.kind == RV_INPUT_KIND_PRESS) {
        pressed = consumed ? pressed | bit : pressed & ~bit;
        return consumed || kept;
    }
    consumed = (pressed & bit) != 0;
    pressed &= ~bit;
    if (!consumed && f->control &&
        (in.button == RV_BUTTON_CENTER || in.button == RV_BUTTON_MENU)) {
        rvx_controls_page_left(f, in.button == RV_BUTTON_MENU);
        return 1;
    }
    return consumed || kept;
}
