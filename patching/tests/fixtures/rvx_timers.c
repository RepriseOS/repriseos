/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#define _Static_assert(...)
#include "../../../payload/rvx/internal.h"
#undef NATIVE_CALL
#define NATIVE_CALL(name) name
#include "../../../payload/rvx/timers.h"
#undef _Static_assert

static unsigned starts, stops;

int Timer_IsRunning(void *timer)
{
    return *(u32 *)timer == EventTimer_Running;
}

void Timer_Stop(void *timer)
{
    assert(Timer_IsRunning(timer));
    *(u32 *)timer = EventTimer_Stopped;
    stops++;
}

void Timer_Start(void *timer)
{
    assert(!Timer_IsRunning(timer));
    *(u32 *)timer = EventTimer_Running;
    starts++;
}

static void tick(void *arg)
{
    (void)arg;
    assert(0);
}

int main(void)
{
    struct rvx_timer retired = {.retiring = 2};
    struct rvx_timer queued = {.callback = tick, .next = &retired};
    struct rvx_timer once = {.callback = tick, .next = &queued};
    struct rvx_timer minute = {.callback = tick, .repeat = 1};
    Pkg second = {.timers = &once};
    Pkg first = {.timers = &minute, .next = &second};
    u32 grace = EventTimer_Running;
    minute.native[0] = once.native[0] = retired.native[0] = EventTimer_Running;
    queued.native[0] = EventTimer_Expired;
    resume_timers(&first, &grace);
    assert(starts == 3 && stops == 3 && Timer_IsRunning(&grace));
    assert(Timer_IsRunning(minute.native) && Timer_IsRunning(once.native));
    assert(queued.native[0] == EventTimer_Expired && retired.retiring == 2);
    resume_timers(&first, NULL);
    assert(starts == 5 && stops == 5);
    return 0;
}
