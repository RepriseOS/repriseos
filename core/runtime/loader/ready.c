/* SPDX-License-Identifier: GPL-3.0-only */

/* The end of Apple's start. Extensions load inside Apple's preferences load.
 * The App, the player, the volume and the library follow, all before
 * UI_RunMessageLoop. The loop sets its timer's period once, before it takes
 * the first message, and every screen, timer and post comes from a message. */

#include "runtime/internal.h"
#include "runtime/hooks/core_sites.h"
#include "rv_api.h"

static uint8_t ready;

int rvx_ready(void)
{
    return ready;
}

static u32 loop_starts(void *timer, u32 period_ms, const void *next)
{
    u32 result = rvx_next(next, (u32)timer, period_ms, 0, 0, 0, 0);
    if (ready)
        return result;
    ready = 1;
    for (Pkg *p = rvx_packages; p; p = p->next) {
        const struct rvx_descriptor *d = p->state == 2 ? p->modules[0].desc : NULL;
        if (!d || !d->ready)
            continue;
        u32 outer = rvx_enter(p);
        d->ready();
        rvx_leave(outer);
    }
    rvx_controls_ready();
    rvx_menus_ask(NULL);
    return result;
}

RVX_BOOT void rvx_ready_bind(void)
{
    RVX_BOOT_DATA static const struct rvx_hook hook = {
        RV_CORE_SITE_UI_RunMessageLoop_SetPeriod_call, (u32)loop_starts, 0,
        RV_HOOK_MODE_FILTER, 0};
    rvx_bind_core(&hook);
}
