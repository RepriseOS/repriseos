/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/ui/screen.h"
#include "ui_timer.h"
#include "resident/cfw.h"
#include "osos.h"
#include "rv_api.h"
#include "resident/patch.h"

/* Calls for the UI task (rv_ui_post). The queue and `post_armed` change under
 * cfw_rvx_lock. The task that sets `post_armed` starts the timer, and the
 * flag stays set until the timer's event has run the calls, so one task at a
 * time is in Timer_Start: TimeManager_Arm tests the timer's armed flag before
 * it takes its lock. Timer_Start takes Apple's timer locks with Lock_Acquire,
 * which may wait: any task, no interrupt handler. */
enum { POSTS = 8, POST_MS = 1 };

static struct post {
    Pkg *pkg;
    void (*callback)(void *);
    void *arg;
} posts[POSTS];

static u32 post_count;
static void (*core_calls[RVX_CORE_POSTS])(void);
static uint8_t post_armed;

/* Runs the calls that waited when the event arrived, the oldest first, each
 * out of the queue and outside the lock: a call may post again, itself too,
 * and that call runs on the next event. */
static void post_event(struct rvx_ui_timer *timer)
{
    for (u32 i = 0; i < RVX_CORE_POSTS; i++) {
        u32 irq = cfw_rvx_lock();
        void (*core)(void) = core_calls[i];
        core_calls[i] = NULL;
        cfw_rvx_unlock(irq);
        if (core)
            core();
    }
    u32 left = post_count;
    int more;
    for (;;) {
        struct post call = {0};
        u32 irq = cfw_rvx_lock();
        /* An unload inside a call may have dropped the rest. */
        if (!post_count)
            left = 0;
        more = post_count != 0;
        for (u32 i = 0; i < RVX_CORE_POSTS; i++)
            more |= core_calls[i] != NULL;
        if (left) {
            call = posts[0];
            post_count--;
            for (u32 i = 0; i < post_count; i++)
                posts[i] = posts[i + 1];
        } else {
            post_armed = more;
        }
        cfw_rvx_unlock(irq);
        if (!left)
            break;
        left--;
        u32 outer = rvx_enter(call.pkg);
        call.callback(call.arg);
        rvx_leave(outer);
    }
    if (more)
        rvx_ui_timer_start(timer, POST_MS);
}

static struct rvx_ui_timer post_timer = {.fired = post_event};

/* Binds the timer to the calling task's event queue: on the UI task, at boot,
 * where the extensions' own timers start too. */
RVX_BOOT void rvx_posts_bind(void)
{
    rvx_ui_timer_init(&post_timer);
}

int rv_ui_post(rv_extension_handle self, void (*callback)(void *arg), void *arg)
{
    Pkg *p = (Pkg *)self;
    if (!p || !callback)
        return BAD_ARGUMENT;
    int result = OK, start = 0;
    u32 irq = cfw_rvx_lock();
    u32 i = 0;
    while (i < post_count &&
           (posts[i].pkg != p || posts[i].callback != callback || posts[i].arg != arg))
        i++;
    if (i == POSTS)
        result = NO_MEMORY;
    else if (i == post_count)
        posts[post_count++] = (struct post){p, callback, arg};
    if (result == OK && !post_armed)
        start = post_armed = 1;
    cfw_rvx_unlock(irq);
    if (start)
        rvx_ui_timer_start(&post_timer, POST_MS);
    return result;
}

void rvx_post_core(enum rvx_core_post place, void (*call)(void))
{
    u32 irq = cfw_rvx_lock();
    core_calls[place] = call;
    int start = !post_armed;
    post_armed = 1;
    cfw_rvx_unlock(irq);
    if (start)
        rvx_ui_timer_start(&post_timer, POST_MS);
}

/* Drops `p`'s waiting calls whose callback or argument lies in `m`, or all of
 * them for NULL. */
void rvx_drop_posts(Pkg *p, const struct rvx_module *m)
{
    u32 irq = cfw_rvx_lock();
    u32 kept = 0;
    for (u32 i = 0; i < post_count; i++) {
        const struct post *c = posts + i;
        if (c->pkg == p &&
            (!m || (uintptr_t)c->callback - (uintptr_t)m->image < m->text ||
             (uintptr_t)c->arg - (uintptr_t)m->image < m->size))
            continue;
        posts[kept++] = *c;
    }
    post_count = kept;
    cfw_rvx_unlock(irq);
}
