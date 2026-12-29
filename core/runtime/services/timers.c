/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/ui/screen.h"
#include "dark.h"
#include "ui_timer.h"
#include "osos.h"
#include "rv_api.h"
#include "resident/patch.h"

/* Extension timers. A stopped timer stays allocated for two grace ticks,
 * because an event it posted before the stop may still be in the queue; the
 * grace timer also handles deferred disk standby. A repeating timer rests while
 * the screen is dark, unless its package has the capability background. */
struct rvx_timer {
    struct rvx_ui_timer timer; /* first */
    struct rvx_timer *next;
    Pkg *pkg;
    void (*callback)(void *); /* NULL once stopped */
    void *arg;
    u32 repeat_ms;    /* 0 for a single call */
    uint8_t retiring; /* grace ticks left before it is freed */
    uint8_t rests;    /* waits while the screen is dark */
};

enum { GRACE_MS = 1000 };

static void grace_event(struct rvx_ui_timer *timer)
{
    int waiting = rvx_disk_idle_tick();
    for (Pkg *p = rvx_packages; p; p = p->next)
        for (struct rvx_timer **link = &p->timers; *link;) {
            struct rvx_timer *t = *link;
            if (t->retiring && --t->retiring == 0) {
                *link = t->next;
                rvx_ui_timer_forget(&t->timer);
                rvx_count_free(p, sizeof *t);
                osos_import_free(t);
                continue;
            }
            waiting |= t->retiring != 0;
            link = &t->next;
        }
    if (rvx_retire_frames())
        waiting = 1;
    rvx_unload_pending();
    if (waiting)
        rvx_ui_timer_arm(timer, GRACE_MS);
}

static struct rvx_ui_timer grace_timer = {.fired = grace_event};

void rvx_retire_later(void)
{
    rvx_ui_timer_arm(&grace_timer, GRACE_MS);
}

static void stop(Pkg *p, struct rvx_timer *t)
{
    if (!t)
        return;
    struct rvx_timer *it = p->timers;
    while (it && it != t)
        it = it->next;
    if (!it || t->retiring)
        return;
    rvx_ui_timer_stop(&t->timer);
    t->callback = NULL;
    t->retiring = 2;
    rvx_retire_later();
}

static void repeat(struct rvx_timer *t)
{
    if (!t->rests || !rvx_is_dark())
        rvx_ui_timer_start(&t->timer, t->repeat_ms);
}

void rvx_timers_dark(int dark)
{
    for (Pkg *p = rvx_packages; p; p = p->next)
        for (struct rvx_timer *t = p->timers; t; t = t->next) {
            if (!t->callback || !t->rests)
                continue;
            if (dark)
                rvx_ui_timer_stop(&t->timer);
            else
                repeat(t);
        }
}

/* A repeating timer is armed again before its callback runs, so the period
 * does not drift by the callback's time. */
static void fired(struct rvx_ui_timer *timer)
{
    struct rvx_timer *t = (struct rvx_timer *)timer;
    void (*callback)(void *) = t->callback;
    if (t->repeat_ms)
        repeat(t);
    else
        stop(t->pkg, t);
    callback(t->arg);
}

enum { ONCE, REPEATS, REPEATS_IN_DARK };

static struct rvx_timer *timer_start(Pkg *p, u32 ms, int kind, void (*cb)(void *),
                                     void *arg)
{
    if (!ms || !cb)
        return NULL;
    struct rvx_timer *t = osos_import_alloc(sizeof *t);
    if (!t)
        return NULL;
    rvx_count_alloc(p, sizeof *t);
    t->timer = (struct rvx_ui_timer){.fired = fired};
    t->pkg = p;
    t->callback = cb;
    t->arg = arg;
    t->repeat_ms = kind == ONCE ? 0 : ms;
    t->rests = kind == REPEATS && !p->background;
    t->retiring = 0;
    t->next = p->timers;
    p->timers = t;
    rvx_ui_timer_init(&t->timer);
    if (t->rests)
        rvx_dark_watch();
    if (t->repeat_ms)
        repeat(t);
    else
        rvx_ui_timer_start(&t->timer, ms);
    return t;
}

void rvx_stop_timers(Pkg *p, const struct rvx_module *m)
{
    for (struct rvx_timer *t = p->timers, *next; t; t = next) {
        next = t->next;
        if (t->callback &&
            (!m || (uintptr_t)t->callback - (uintptr_t)m->image < m->text))
            stop(p, t);
    }
}

struct rv_timer *rv_timer_start(rv_extension_handle self, uint32_t ms,
                                void (*callback)(void *arg), void *arg)
{
    return (struct rv_timer *)timer_start((Pkg *)self, ms, ONCE, callback, arg);
}

struct rv_timer *rv_timer_repeat(rv_extension_handle self, uint32_t ms,
                                 void (*callback)(void *arg), void *arg)
{
    return (struct rv_timer *)timer_start((Pkg *)self, ms, REPEATS, callback, arg);
}

struct rv_timer *rvx_timer_repeat_in_dark(Pkg *p, uint32_t ms, void (*callback)(void *arg),
                                          void *arg)
{
    return (struct rv_timer *)timer_start(p, ms, REPEATS_IN_DARK, callback, arg);
}

void rv_timer_stop(rv_extension_handle self, struct rv_timer **timer)
{
    stop((Pkg *)self, (struct rvx_timer *)*timer);
    *timer = NULL;
}
