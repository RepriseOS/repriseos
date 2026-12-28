/* SPDX-License-Identifier: GPL-3.0-only */
#include "ui_timer.h"
#include "resident/patch.h"
#include "runtime/internal.h"
#include "rv_api.h"

/* Timer_Start stores a deadline in the 32-bit microsecond clock, and
 * TimeManager compares it as a signed distance: a period above 35 minutes
 * fires at once. Longer ones run in parts. */
enum { PART_MS = 30 * 60 * 1000 };

/* Every bound timer. Changes on the UI task. */
static struct rvx_ui_timer *timers;
static uint32_t slept_from;

static void start_part(struct rvx_ui_timer *t, uint32_t ms)
{
    uint32_t part = ms < PART_MS ? ms : PART_MS;
    t->left_ms = ms - part;
    t->part_ms = part;
    t->held = 0;
    t->armed = 1;
    NATIVE_CALL(Timer_SetPeriod)(t->native, part ? part : 1);
    NATIVE_CALL(Timer_Start)(t->native);
}

static PATCH_ARM uint32_t event(struct rvx_ui_timer *t, const uint8_t *event)
{
    if (!event || RV_FIELD(event, Event_kind, uint32_t) != Event_Timer)
        return 0;
    /* Posted before a stop, or before the start that runs now. */
    if (!t->armed || NATIVE_CALL(Timer_IsRunning)(t->native))
        return 1;
    if (t->left_ms) {
        start_part(t, t->left_ms);
        return 1;
    }
    t->armed = 0;
    t->fired(t);
    return 1;
}

static const void *const vtable[EventRecipient_event_method / 4 + 1] = {
    [EventRecipient_event_method / 4] = event};

void rvx_ui_timer_init(struct rvx_ui_timer *t)
{
    if (t->vtable)
        return;
    t->vtable = vtable;
    NATIVE_CALL(UI_InitializeEventTimer)(t, t->native, 1, NULL);
    t->next = timers;
    timers = t;
}

void rvx_ui_timer_start(struct rvx_ui_timer *t, uint32_t ms)
{
    rvx_ui_timer_init(t);
    start_part(t, ms);
}

void rvx_ui_timer_arm(struct rvx_ui_timer *t, uint32_t ms)
{
    if (!t->armed)
        rvx_ui_timer_start(t, ms);
}

void rvx_ui_timer_stop(struct rvx_ui_timer *t)
{
    if (!t->armed)
        return;
    t->armed = 0;
    t->held = 0;
    NATIVE_CALL(Timer_Stop)(t->native);
}

void rvx_ui_timer_forget(struct rvx_ui_timer *t)
{
    rvx_ui_timer_stop(t);
    for (struct rvx_ui_timer **link = &timers; *link; link = &(*link)->next)
        if (*link == t) {
            *link = t->next;
            return;
        }
}

uint32_t rvx_rtc_seconds(void)
{
    uint8_t date[DateTime_bytes] __attribute__((aligned(4))) = {0};
    NATIVE_CALL(RTC_ReadDateTime)((struct DateTime *)date);
    return (uint32_t)NATIVE_CALL(DateTime_ToUnixSeconds)(date, 0);
}

static uint32_t part_left_ms(const struct rvx_ui_timer *t)
{
    int32_t us = (int32_t)(RV_FIELD(t->native, EventTimer_deadline_us, uint32_t) -
                           NATIVE_CALL(Clock_GetMicroseconds)());
    return us > 0 ? (uint32_t)us / 1000 : 0;
}

/* A requested sleep starts the microsecond clock again at 0, and Apple moves
 * no deadline: a timer left running fires at once or late by all the time the
 * iPod was on. A timer that has expired keeps its event in the queue. One with a
 * part to come is held too, for the time asleep to count. */
void rvx_ui_timers_sleep(void)
{
    slept_from = rvx_rtc_seconds();
    for (struct rvx_ui_timer *t = timers; t; t = t->next) {
        int running = NATIVE_CALL(Timer_IsRunning)(t->native);
        if (!t->armed || (!running && !t->left_ms))
            continue;
        /* A task inside Timer_Start may not have written the deadline yet. */
        uint32_t left = running ? part_left_ms(t) : 0;
        t->left_ms += left < t->part_ms ? left : t->part_ms;
        t->held = 1;
        NATIVE_CALL(Timer_Stop)(t->native);
    }
}

/* The time asleep counts, so an overdue timer fires now. Another task can start a
 * timer between rvx_ui_timers_sleep and the sleep: its deadline is on the old clock. */
void rvx_ui_timers_wake(void)
{
    uint32_t now = rvx_rtc_seconds();
    uint32_t slept = now > slept_from ? now - slept_from : 0;
    for (struct rvx_ui_timer *t = timers; t; t = t->next)
        if (t->held)
            start_part(t, t->left_ms / 1000 >= slept ? t->left_ms - slept * 1000 : 0);
        else if (t->armed && NATIVE_CALL(Timer_IsRunning)(t->native) &&
                 part_left_ms(t) > t->part_ms)
            start_part(t, t->left_ms + t->part_ms);
}
