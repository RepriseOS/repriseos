/* SPDX-License-Identifier: GPL-3.0-only */
/* The core's timers against a fake of Apple's: a 32-bit microsecond clock that
 * a sleep restarts, and a queue whose events arrive after they are posted. */
#include <assert.h>
#include <string.h>
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/resident/patch.h"
#include "../../../core/runtime/internal.h"
#include "../../../rvx-sdk/rv_api.h"
#undef _Static_assert
#undef PATCH_ARM
#define PATCH_ARM
#undef NATIVE_CALL
#define NATIVE_CALL(name) name
#include "../../../core/runtime/services/ui_timer.c"

enum { CLOCKS = 4 };

static uint32_t now_us, rtc_s = 1000000;

static struct {
    void *native, *recipient;
    int running;
    uint32_t queued;
} native[CLOCKS];

static int find(void *timer)
{
    for (int i = 0; i < CLOCKS; i++)
        if (native[i].native == timer)
            return i;
    assert(0);
    return 0;
}

void UI_InitializeEventTimer(void *recipient, void *timer, uint32_t argument,
                             void *queue)
{
    assert(argument && !queue);
    int i = 0;
    while (native[i].native)
        i++;
    assert(i < CLOCKS);
    native[i].native = timer;
    native[i].recipient = recipient;
}

void Timer_SetPeriod(void *timer, uint32_t ms)
{
    assert(ms && ms <= INT32_MAX / 1000);
    native[find(timer)].running = 0;
    RV_FIELD(timer, EventTimer_period_ms, uint32_t) = ms;
}

void Timer_Start(void *timer)
{
    native[find(timer)].running = 1;
    RV_FIELD(timer, EventTimer_deadline_us, uint32_t) =
        now_us + RV_FIELD(timer, EventTimer_period_ms, uint32_t) * 1000;
}

void Timer_Stop(void *timer)
{
    native[find(timer)].running = 0;
}

int Timer_IsRunning(void *timer)
{
    return native[find(timer)].running;
}

uint32_t Clock_GetMicroseconds(void)
{
    return now_us;
}

int RTC_ReadDateTime(struct DateTime *out)
{
    memcpy(out, &rtc_s, sizeof rtc_s);
    return 1;
}

int DateTime_ToUnixSeconds(const void *date, int unused)
{
    uint32_t s;
    assert(!unused);
    memcpy(&s, date, sizeof s);
    return (int)s;
}

/* Expired timers post their event. */
static void expire(void)
{
    for (int i = 0; i < CLOCKS; i++)
        if (native[i].running &&
            (int32_t)(RV_FIELD(native[i].native, EventTimer_deadline_us, uint32_t) -
                      now_us) <= 0) {
            native[i].running = 0;
            native[i].queued++;
        }
}

static void deliver(void)
{
    uint32_t message[] = {0, Event_Timer};
    for (int i = 0; i < CLOCKS; i++)
        for (; native[i].queued; native[i].queued--)
            assert(event(native[i].recipient, (uint8_t *)message) == 1);
}

static void pass(uint32_t ms)
{
    while (ms) {
        uint32_t step = ms < 1000 ? ms : 1000;
        now_us += step * 1000;
        ms -= step;
        expire();
        deliver();
    }
}

static void sleep_for(uint32_t seconds_asleep)
{
    rvx_ui_timers_sleep();
    for (int i = 0; i < CLOCKS; i++)
        assert(!native[i].running);
    now_us = 0;
    rtc_s += seconds_asleep;
    rvx_ui_timers_wake();
}

static int fired;

static void count(struct rvx_ui_timer *t)
{
    assert(!t->armed);
    fired++;
}

/* Another task starts a timer after the timers were held for the sleep. */
static void test_late_start(void)
{
    static struct rvx_ui_timer late = {.fired = count};
    rvx_ui_timer_init(&late);
    fired = 0;
    now_us = 900000000;
    rvx_ui_timers_sleep();
    rvx_ui_timer_start(&late, 1);
    now_us = 0;
    rtc_s += 60;
    rvx_ui_timers_wake();
    pass(2);
    assert(fired == 1 && !late.armed);
}

/* A part ends right before the sleep, and its event waits in the queue. */
static void test_part_ends(void)
{
    static struct rvx_ui_timer t = {.fired = count};
    fired = 0;
    rvx_ui_timer_start(&t, 3 * 60 * 60 * 1000);
    now_us += PART_MS * 1000;
    expire();
    assert(native[find(t.native)].queued == 1);
    sleep_for(2 * 60 * 60);
    deliver();
    pass(30 * 60 * 1000 - 1);
    assert(!fired);
    pass(1);
    assert(fired == 1);

    /* A deadline left from an earlier start does not lengthen the wait. */
    rvx_ui_timer_start(&t, 1);
    RV_FIELD(t.native, EventTimer_deadline_us, uint32_t) = now_us + 2000000000;
    sleep_for(0);
    pass(1);
    assert(fired == 2);
    rvx_ui_timer_forget(&t);
}

int main(void)
{
    static struct rvx_ui_timer a = {.fired = count}, b = {.fired = count};
    uint32_t other[] = {0, Event_Timer + 1};

    /* Once per start, across the wrap of the clock. */
    now_us = UINT32_MAX - 500000;
    rvx_ui_timer_start(&a, 2000);
    pass(1999);
    assert(!fired && a.armed);
    pass(1);
    assert(fired == 1 && !a.armed);
    pass(5000);
    assert(fired == 1);
    assert(!event(&a, (uint8_t *)other));

    /* arm leaves the running period, start begins a new one. */
    fired = 0;
    rvx_ui_timer_arm(&a, 2000);
    pass(1000);
    rvx_ui_timer_arm(&a, 2000);
    pass(1000);
    assert(fired == 1);
    rvx_ui_timer_start(&a, 2000);
    pass(1000);
    rvx_ui_timer_start(&a, 2000);
    pass(1999);
    assert(fired == 1);
    pass(1);
    assert(fired == 2);

    /* An event in the queue belongs to the start that posted it. */
    fired = 0;
    rvx_ui_timer_start(&a, 1000);
    now_us += 1000000;
    expire();
    rvx_ui_timer_stop(&a);
    deliver();
    assert(!fired);
    rvx_ui_timer_start(&a, 1000);
    now_us += 1000000;
    expire();
    rvx_ui_timer_start(&a, 1000);
    deliver();
    assert(!fired);
    pass(1000);
    assert(fired == 1);

    /* Longer than the clock can hold. */
    fired = 0;
    rvx_ui_timer_start(&a, 3 * 60 * 60 * 1000);
    pass(3 * 60 * 60 * 1000 - 1);
    assert(!fired);
    pass(1);
    assert(fired == 1);

    /* A sleep takes its own time from what is left. */
    fired = 0;
    now_us = 3000000000u;
    rvx_ui_timer_start(&a, 60 * 1000);
    rvx_ui_timer_start(&b, 2 * 60 * 60 * 1000);
    pass(10 * 1000);
    sleep_for(20);
    pass(30 * 1000 - 1);
    assert(!fired);
    pass(1);
    assert(fired == 1);
    sleep_for(60 * 60);
    pass(59 * 60 * 1000 - 1);
    assert(fired == 1);
    pass(1);
    assert(fired == 2);

    /* Overdue on wake, a clock set back, and a timer stopped before. */
    fired = 0;
    rvx_ui_timer_start(&a, 60 * 1000);
    rvx_ui_timer_start(&b, 60 * 1000);
    rvx_ui_timer_stop(&b);
    sleep_for(600);
    pass(1);
    assert(fired == 1);
    rvx_ui_timer_start(&a, 60 * 1000);
    sleep_for(-600u);
    pass(60 * 1000 - 1);
    assert(fired == 1);
    pass(1);
    assert(fired == 2);

    /* An event posted before the sleep arrives after it, once. */
    fired = 0;
    rvx_ui_timer_start(&a, 1000);
    now_us += 1000000;
    expire();
    sleep_for(5);
    deliver();
    pass(5000);
    assert(fired == 1);

    rvx_ui_timer_start(&a, 1000);
    rvx_ui_timer_forget(&a);
    assert(timers == &b && !b.next);
    rvx_ui_timer_forget(&b);
    assert(!timers);
    test_part_ends();
    test_late_start();
    return 0;
}
