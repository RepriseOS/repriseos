/* SPDX-License-Identifier: GPL-3.0-only */
/* Whether a button opened the screen that covers an interface's canvas: the
 * trial of an interface ends only then. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define _Static_assert(...)
#define REPRISE_PATCH_H
#define PATCH_ARM
#include "../../../rvx-sdk/osos-2.0.5.h"

static uint32_t now;
static uint32_t clock_us(void)
{
    return now;
}
static uint32_t pressed_key = UIKey_Center;
static uint32_t ui_key(void *event)
{
    (void)event;
    return pressed_key;
}
#undef ADDR_Clock_GetMicroseconds
#define ADDR_Clock_GetMicroseconds ((uintptr_t)clock_us)
#undef ADDR_ButtonEvent_GetUIKeyCode
#define ADDR_ButtonEvent_GetUIKeyCode ((uintptr_t)ui_key)
#include "../../../core/runtime/ui/screens.h"
#include "../../../core/runtime/ui/pages.h"
#undef _Static_assert

int rvx_slide(struct frame *f, int steps) { (void)f, (void)steps; return 0; }
int rvx_set_int(Pkg *p, uint16_t key, int32_t n)
{
    (void)p, (void)key, (void)n;
    return OK;
}
void rvx_controls_page_left(struct frame *f, int back) { (void)f, (void)back; }
const struct rvx_pages_calls *rvx_pages_library(void) { return NULL; }
struct frame *rvx_top;
struct frame *rvx_frame_of(void *controller)
{
    return rvx_top && rvx_top->ctx.controller == controller ? rvx_top : NULL;
}

#include "../../../core/runtime/ui/screen_input.c"

static int opens;
static int input(const struct context *ctx, const struct input *in)
{
    (void)ctx, (void)in;
    if (opens)
        rvx_input_covered(rvx_top);
    return 1;
}

static void press(struct frame *f)
{
    uint32_t event[64] = {0};
    RV_FIELD(event, InputEvent_kind, u32) = InputEvent_ButtonDown;
    rvx_screen_input(f, InputEvent_ButtonDown, event);
}

int main(void)
{
    Pkg p = {0}, other = {0};
    int controller;
    const struct screen canvas = {.kind = RV_SCREEN_KIND_CANVAS, .canvas.input = input};
    struct frame f = {.ctx = {.self = &p, .controller = &controller}, .screen = &canvas};
    rvx_top = &f;

    /* A canvas that is not the Main menu says nothing about the interface. */
    opens = 1;
    press(&f);
    assert(!p.used);

    /* The Main menu: an alarm or a lock screen covers it without a button. */
    f.root = 1;
    rvx_input_forget(&f);
    rvx_input_covered(&f);
    assert(!p.used);
    /* A button that opens nothing, then an alarm. */
    opens = 0;
    now = 0xfffffff0;
    press(&f);
    now += OPENED_BY_BUTTON_US;
    rvx_input_covered(&f);
    assert(!p.used);
    /* An animation runs before the screen opens, over the end of the clock. */
    now = 0xfffffff0;
    press(&f);
    now += OPENED_BY_BUTTON_US - 1;
    rvx_input_covered(&f);
    assert(p.used);
    p.used = 0;
    opens = 1;
    press(&f);
    assert(p.used);

    /* A held Menu pushes a controller of Apple's, also over a black canvas, and
     * also when another button came first. */
    p.used = 0;
    opens = 0;
    press(&f);
    pressed_key = UIKey_Menu;
    press(&f);
    now += 500000;
    uint32_t held[64] = {0};
    assert(!rvx_screen_input(&f, InputEvent_ButtonPressAndHold, held));
    rvx_input_covered(&f);
    assert(!p.used);
    pressed_key = UIKey_Center;
    opens = 1;

    /* A page of another extension counts for the one that draws it. */
    p.used = 0;
    f.root = 0;
    f.ctx.self = &other;
    f.page = &canvas;
    f.drawer = &p;
    press(&f);
    assert(p.used && !other.used);
    puts("PASS: a button opened a screen from an interface");
    return 0;
}
