/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "internal.h"
#include "../../rvx-sdk/osos-2.0.5.h"

/* Extension timers: each is its own recipient, a native timer and the
 * callback. A stopped timer stays allocated for two grace ticks, because an
 * event it posted before the stop may still be in the queue; the grace timer
 * also handles deferred disk standby. */
struct rvx_timer {
    const void *vtable; /* the recipient's: only the event slot */
    u32 native[EventTimer_bytes / 4];
    struct rvx_timer *next;
    Pkg *pkg;
    void (*callback)(void *); /* NULL once stopped */
    void *arg;
    uint8_t repeat, retiring; /* grace ticks left before it is freed */
};

/* Hibernate resets the microsecond clock used by Timer_Start. Restart
 * running timers in place, leaving queued expiries for the UI task. */
static inline void resume_timer(void *timer)
{
    if (NATIVE_CALL(Timer_IsRunning)(timer)) {
        NATIVE_CALL(Timer_Stop)(timer);
        NATIVE_CALL(Timer_Start)(timer);
    }
}

static inline void resume_timers(Pkg *packages, void *grace)
{
    for (Pkg *p = packages; p; p = p->next)
        for (struct rvx_timer *t = p->timers; t; t = t->next)
            if (t->callback)
                resume_timer(t->native);
    if (grace)
        resume_timer(grace);
}
