/* SPDX-License-Identifier: GPL-3.0-only */
/* Extension timers while the screen is dark: a fake backlight and fake timers of
 * the core, which fire when the time passes. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/resident/patch.h"
#include "../../../core/runtime/ui/screen.h"
#include "../../../rvx-sdk/rv_api.h"
#undef _Static_assert
#undef NATIVE_CALL
#define NATIVE_CALL(name) name
#define osos_import_alloc(bytes) calloc(1, bytes)
#define osos_import_free free

static uint8_t light = BacklightState_On;
static uint32_t light_setting = BacklightTimer_AlwaysOff + 1;
#undef ADDR_Backlight_state
#define ADDR_Backlight_state (&light)

static uint32_t get_setting(void *service, uint32_t key, uint32_t from)
{
    assert(service && key == Preference_BacklightTimer && from == Service_Preferences);
    return light_setting;
}

#undef RV_METHOD
#define RV_METHOD(object, method, type) ((void)(object), (type)get_setting)

void *PreferencesService_Get(void)
{
    static int service;
    return &service;
}

#include "../../../core/runtime/services/dark.c"
#include "../../../core/runtime/services/timers.c"

Pkg *rvx_packages;
static struct rvx_ui_timer *clocks;
static void (*posted)(void);
static int event_dark, event_calls;

void rvx_ui_timer_init(struct rvx_ui_timer *t)
{
    if (t->vtable)
        return;
    t->vtable = t;
    t->next = clocks;
    clocks = t;
}

void rvx_ui_timer_start(struct rvx_ui_timer *t, uint32_t ms)
{
    rvx_ui_timer_init(t);
    t->left_ms = ms;
    t->armed = 1;
}

void rvx_ui_timer_arm(struct rvx_ui_timer *t, uint32_t ms)
{
    if (!t->armed)
        rvx_ui_timer_start(t, ms);
}

void rvx_ui_timer_stop(struct rvx_ui_timer *t)
{
    t->armed = 0;
}

void rvx_ui_timer_forget(struct rvx_ui_timer *t)
{
    t->armed = 0;
    for (struct rvx_ui_timer **link = &clocks; *link; link = &(*link)->next)
        if (*link == t) {
            *link = t->next;
            return;
        }
}

void rvx_post_core(enum rvx_core_post place, void (*call)(void))
{
    assert(place == RVX_CORE_POST_DARK);
    posted = call;
}

void rvx_events_dark(int now)
{
    event_dark = now;
    event_calls++;
}

int rvx_disk_idle_tick(void)
{
    return 0;
}

int rvx_retire_frames(void)
{
    return 0;
}

void rvx_unload_pending(void)
{
}

void rvx_count_alloc(Pkg *p, u32 bytes)
{
    (void)p, (void)bytes;
}

void rvx_count_free(Pkg *p, u32 bytes)
{
    (void)p, (void)bytes;
}

/* A callback may free any timer, so the search starts again after each. */
static struct rvx_ui_timer *due(void)
{
    for (struct rvx_ui_timer *t = clocks; t; t = t->next)
        if (t->armed && !t->left_ms)
            return t;
    return NULL;
}

static void pass(uint32_t ms)
{
    if (posted) {
        void (*call)(void) = posted;
        posted = NULL;
        call();
    }
    while (ms--) {
        for (struct rvx_ui_timer *t = clocks; t; t = t->next)
            if (t->armed)
                t->left_ms--;
        for (struct rvx_ui_timer *t; (t = due());) {
            t->armed = 0;
            t->fired(t);
        }
    }
}

static void backlight_to(uint8_t state)
{
    light = state;
    rvx_backlight_moved();
    pass(0);
}

static void count(void *arg)
{
    ++*(int *)arg;
}

int main(void)
{
    static Pkg front, back;
    static int seconds, always, once;
    rv_extension_handle self = (rv_extension_handle)&front;
    front.next = &back;
    back.background = 1;
    rvx_packages = &front;

    /* Nobody asked: the backlight is not followed. */
    backlight_to(BacklightState_Off);
    assert(!posted && !clocks);
    backlight_to(BacklightState_On);

    struct rv_timer *a = rv_timer_repeat(self, 1000, count, &seconds);
    struct rv_timer *b = rv_timer_repeat((rv_extension_handle)&back, 1000, count, &always);
    pass(3000);
    assert(seconds == 3 && always == 3);

    /* Dark after ten seconds, not before. */
    backlight_to(BacklightState_Off);
    pass(5000);
    backlight_to(BacklightState_On);
    backlight_to(BacklightState_Off);
    pass(9999);
    assert(!rvx_is_dark() && seconds == 17);
    pass(1);
    assert(rvx_is_dark() && event_dark == 1 && event_calls == 1);
    int before = seconds;
    pass(60000);
    assert(seconds == before && always >= 77);

    /* A single call comes in the dark. A repeating one waits from its start. */
    static int late, core;
    struct rv_timer *d = rvx_timer_repeat_in_dark(&front, 1000, count, &core);
    rv_timer_start(self, 500, count, &once);
    struct rv_timer *c = rv_timer_repeat(self, 100, count, &late);
    assert(c);
    pass(5000);
    assert(once == 1 && !late && core == 5);
    rv_timer_stop(self, &d);

    /* Stopped in the dark, it stays stopped. */
    rv_timer_stop(self, &a);
    assert(!a);
    backlight_to(BacklightState_On);
    assert(!rvx_is_dark() && !event_dark && event_calls == 2);
    pass(1000);
    assert(seconds == before && late == 10 && once == 1);

    /* With Always Off the iPod is in use without a light. */
    light_setting = BacklightTimer_AlwaysOff;
    backlight_to(BacklightState_Off);
    pass(20000);
    assert(!rvx_is_dark() && late == 210);

    /* Set to Always Off in the dark, the state follows the setting. */
    light_setting = BacklightTimer_AlwaysOff + 1;
    rvx_backlight_moved();
    pass(10000);
    assert(rvx_is_dark());
    light_setting = BacklightTimer_AlwaysOff;
    rvx_backlight_moved();
    pass(10000);
    assert(!rvx_is_dark());

    rv_timer_stop(self, &c);
    rv_timer_stop((rv_extension_handle)&back, &b);
    pass(5000);
    assert(!front.timers && !back.timers);
    return 0;
}
