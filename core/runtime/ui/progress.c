/* SPDX-License-Identifier: GPL-3.0-only */

/* Progress screens run on a plain resource screen controller (native_layout.c)
 * with the frame's copy of its vtable. Apple's global events would pop the
 * screen on Menu and act on playback for Previous, Next and Play-Pause, so
 * every button event stays here: Menu's release reaches the declaration's
 * cancel, the rest nothing. The spinner is Apple's sync arrows, whose frame
 * advances on each read of DiskModeProperty_SyncArrows. On the stock screen
 * DiskModeController's timer notifies them; here a runtime timer runs every
 * 250 ms while a progress screen, or a status screen with keep_awake or a
 * bar, is open. On the progress screen on top it notifies the arrows and the
 * bar. For every open screen with keep_awake, covered ones too, it restarts
 * the idle timer. For RV_KEEP_AWAKE_BACKLIGHT_ON on the screen on top it
 * restarts the backlight timer. A progress or status screen
 * with a detail and a bar shows the detail until the bar reports a maximum.
 * The timer then switches layouts in place, as Apple's navigator.SwitchLayout
 * action does. */

#include "runtime/ui/native/native_ui.h"
#include "osos.h"
#include "resident/patch.h"

enum { FRAME_MS = 250 };

typedef void (*TimerOp)(void *);
typedef void (*TimerInit)(void *, void *, u32, void *);

static struct {
    const void *vtable;
} ticker;

static u32 tick_timer[EventTimer_bytes / 4];
static uint8_t tick_ready, tick_armed;

static struct frame *frame_of(void *controller)
{
    for (struct frame *f = rvx_top; f; f = f->parent)
        if (f->ctx.controller == controller)
            return f;
    return NULL;
}

int rvx_progress_ticks(const struct screen *d)
{
    return d->kind == RV_SCREEN_KIND_PROGRESS ||
           (d->kind == RV_SCREEN_KIND_STATUS &&
            (d->status.keep_awake || (CORE_PROGRESS_DETAIL(d) && d->status.bar)));
}

static uint8_t keep_awake(const struct screen *d)
{
    return d->kind == RV_SCREEN_KIND_STATUS ? d->status.keep_awake
                                            : d->progress.keep_awake;
}

/* The newest open screen the timer serves, not counting one being popped. */
static struct frame *top_progress(void)
{
    for (struct frame *f = rvx_top; f; f = f->parent)
        if (!f->leaving && rvx_progress_ticks(f->screen))
            return f;
    return NULL;
}

/* Puts `f`'s controller on the layout its bar asks for, when it is on top. */
void rvx_follow_bar(struct frame *f)
{
    void *nav = NATIVE_CALL(Navigator_Get)();
    if (!nav || RV_FIELD(nav, Navigator_top_controller, void *) != f->ctx.controller)
        return;
    u32 value = 0, maximum = 0;
    f->screen->progress.bar(&f->ctx, &value, &maximum);
    uint8_t bar = maximum != 0;
    if (bar == f->bar_layout)
        return;
    f->bar_layout = bar;
    typedef void (*SwitchLayout)(void *, u32, u32, u32);
    ((SwitchLayout)osos_method(f->ctx.controller,
                               ScreenController_switch_layout_method))(
        f->ctx.controller, f->native->id + (bar ? CORE_PROGRESS_BAR_LAYOUT : 1), 0, 1);
}

static void arm(void)
{
    if (!tick_ready) {
        ((TimerInit)ADDR_UI_InitializeEventTimer)(&ticker, tick_timer, FRAME_MS, NULL);
        ((void (*)(void *, u32))ADDR_Timer_SetPeriod)(tick_timer, FRAME_MS);
        tick_ready = 1;
    }
    if (!tick_armed) {
        ((TimerOp)ADDR_Timer_Start)(tick_timer);
        tick_armed = 1;
    }
}

/* One frame of the spinner; the timer stays off once no progress screen is
 * open. */
static PATCH_ARM u32 tick(void *self, const uint8_t *event)
{
    (void)self;
    if (!event || RV_FIELD(event, Event_kind, u32) != Event_Timer)
        return 0;
    tick_armed = 0;
    struct frame *f = top_progress();
    if (!f)
        return 1;
    arm();
    void *nav = NATIVE_CALL(Navigator_Get)();
    void *top = nav ? RV_FIELD(nav, Navigator_top_controller, void *) : NULL;
    /* Every open screen with keep_awake holds the idle timer, a covered one
     * too. Only the screen on top holds the backlight. */
    int awake = 0, light = 0;
    for (struct frame *g = f; g; g = g->parent) {
        if (g->leaving || !rvx_progress_ticks(g->screen))
            continue;
        uint8_t keep = keep_awake(g->screen);
        awake |= keep;
        light |= keep == RV_KEEP_AWAKE_BACKLIGHT_ON && g->ctx.controller == top;
    }
    void *power = awake ? NATIVE_CALL(PowerController_Get)() : NULL;
    if (power) {
        /* Restarting a running timer keeps it from expiring: the backlight
         * stays on and the idle timer never sleeps. */
        uint8_t *timer = (uint8_t *)power + PowerController_backlight_timer;
        if (light && NATIVE_CALL(Timer_IsRunning)(timer))
            NATIVE_CALL(Timer_Start)(timer);
        timer = (uint8_t *)power + PowerController_idle_timer;
        if (NATIVE_CALL(Timer_IsRunning)(timer))
            NATIVE_CALL(Timer_Start)(timer);
    }
    /* A covered screen leaves the sync arrows to the screen over it. */
    if (!top || top != f->ctx.controller)
        return 1;
    const struct screen *d = f->screen;
    if (d->kind == RV_SCREEN_KIND_STATUS) {
        if (CORE_PROGRESS_DETAIL(d) && d->status.bar)
            rvx_follow_bar(f);
        return 1;
    }
    void *model = *(void **)ADDR_DiskModeModel_Instance;
    if (model)
        NATIVE_CALL(DiskModeModel_NotifySyncArrows)(model);
    if (CORE_PROGRESS_DETAIL(d) && d->progress.bar)
        rvx_follow_bar(f);
    if (d->progress.bar)
        rvx_native_notify(CORE_SCREEN_ROWS(f->native) + 2);
    return 1;
}

static const void *const tick_vtable[EventRecipient_event_method / 4 + 1] = {
    [EventRecipient_event_method / 4] = tick};

static PATCH_ARM int event(void *controller, void *e)
{
    struct frame *f = frame_of(controller);
    u32 kind = RV_FIELD(e, InputEvent_kind, u32);
    if (!f)
        return osos_controller_handle_event(controller, e);
    if (kind < InputEvent_ButtonDown || kind > InputEvent_ButtonUp) {
        typedef int (*Event)(void *, void *);
        return ((Event)f->native_methods[ScreenController_event_method / 4])(controller,
                                                                             e);
    }
    if (kind != InputEvent_ButtonUp || osos_button_ui_key(e) != UIKey_Menu ||
        !f->screen->progress.cancel)
        return 1;
    if (f->screen->progress.cancel(&f->ctx) && frame_of(controller) == f)
        NATIVE_CALL(ScreenController_PopSelf)(controller, 0x10);
    return 1;
}

void rvx_progress_attach(struct frame *f)
{
    if (f->screen->kind == RV_SCREEN_KIND_PROGRESS)
        f->stock_methods[3 + ScreenController_event_method / 4] = (uintptr_t)event;
    ticker.vtable = tick_vtable;
    arm();
}
