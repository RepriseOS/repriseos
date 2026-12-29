/* SPDX-License-Identifier: GPL-3.0-only */
#include "dark.h"
#include "ui_timer.h"
#include "runtime/internal.h"
#include "osos.h"
#include "rv_api.h"

/* The state changes on the UI task. */
static uint8_t dark;
static volatile uint8_t watching;

static uint8_t backlight(void)
{
    return *(const volatile uint8_t *)ADDR_Backlight_state;
}

static int always_off(void)
{
    typedef u32 (*Get)(void *, u32, u32);
    void *service = NATIVE_CALL(PreferencesService_Get)();
    return service && RV_METHOD(service, Preferences_get_method,
                                Get)(service, Preference_BacklightTimer,
                                     Service_Preferences) == BacklightTimer_AlwaysOff;
}

static void settle(struct rvx_ui_timer *timer)
{
    (void)timer;
    uint8_t now = backlight() == BacklightState_Off && !always_off();
    if (now == dark)
        return;
    dark = now;
    rvx_timers_dark(now);
    rvx_events_dark(now);
}

static struct rvx_ui_timer dark_timer = {.fired = settle};

static void moved(void)
{
    if (backlight() == BacklightState_Off) {
        rvx_ui_timer_start(&dark_timer, RVX_DARK_MS);
    } else {
        rvx_ui_timer_stop(&dark_timer);
        settle(&dark_timer);
    }
}

void rvx_backlight_moved(void)
{
    if (watching)
        rvx_post_core(RVX_CORE_POST_DARK, moved);
}

void rvx_dark_watch(void)
{
    if (watching)
        return;
    rvx_ui_timer_init(&dark_timer);
    watching = 1;
    if (backlight() == BacklightState_Off)
        rvx_ui_timer_start(&dark_timer, RVX_DARK_MS);
}

int rvx_is_dark(void)
{
    return dark;
}
