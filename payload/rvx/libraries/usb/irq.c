/* SPDX-License-Identifier: GPL-3.0-only */

/* Core interrupt handlers. A core feature attaches a handler to one interrupt
 * number. Apple's dispatcher runs it in SVC mode with IRQs masked, and it calls
 * Apple's own when it wants to. Apple installs handlers through
 * InterruptController_SetHandler_thunk. USB installs its handler at every
 * controller start. While a handler is attached, the word that thunk jumps
 * through routes every install here. */

#include "../../internal.h"
#include "osos.h"
#include "patch.h"
#include "../../core_sites.h"
#include "../../../../rvx-sdk/rv_api.h"
#include "../../../../rvx-sdk/osos-2.0.5.h"

enum { SLOTS = 2, NUMBERS = 64 };

typedef void (*Handler)(void);

struct slot {
    u32 number;
    void (*core)(Handler apple);
    Handler apple; /* Apple's handler of `number`, NULL while none is installed */
};

static struct slot slots[SLOTS];

/* A slot detached while its runner was still in the table hands the
 * interrupt to Apple's handler. */
static PATCH_ARM void run(struct slot *s)
{
    void (*core)(Handler) = s->core;
    if (core)
        core(s->apple);
    else if (s->apple)
        s->apple();
}

static PATCH_ARM void run0(void)
{
    run(slots + 0);
}

static PATCH_ARM void run1(void)
{
    run(slots + 1);
}

static const Handler runners[SLOTS] = {run0, run1};

static Handler *table(void)
{
    uint8_t *controller = NATIVE_CALL(InterruptController_Get)();
    return (Handler *)(controller + InterruptController_handlers);
}

static PATCH_ARM void install(void *controller, u32 number, Handler handler)
{
    u32 irq = cfw_rvx_lock();
    for (unsigned i = 0; i < SLOTS; i++)
        if (slots[i].core && slots[i].number == number) {
            slots[i].apple = handler;
            if (handler)
                handler = runners[i];
            break;
        }
    NATIVE_CALL(InterruptController_SetHandler)(controller, number, handler);
    cfw_rvx_unlock(irq);
}

static const struct rvx_hook route = {
    RV_CORE_SITE_InterruptController_SetHandler_literal, (u32)install, 0, RV_HOOK_MODE_REPLACE, 0};

static unsigned attached;

/* `core` runs in SVC mode with IRQs masked: no heap, no UI, no waiting.
 * It gets Apple's handler, which it calls to keep Apple's work. UI task. */
int rvx_irq_attach(u32 number, void (*core)(Handler apple))
{
    if (number >= NUMBERS || !core)
        return BAD_ARGUMENT;
    struct slot *free = NULL;
    for (unsigned i = 0; i < SLOTS; i++) {
        if (slots[i].core && slots[i].number == number)
            return CONFLICT;
        if (!slots[i].core && !free)
            free = slots + i;
    }
    if (!free)
        return NO_MEMORY;
    if (!attached) {
        int result = rvx_bind_core(&route);
        if (result != OK)
            return result;
    }
    attached++;
    u32 irq = cfw_rvx_lock();
    Handler *entry = table() + number;
    free->number = number;
    free->apple = *entry;
    free->core = core;
    if (*entry)
        *entry = runners[free - slots];
    cfw_rvx_unlock(irq);
    return OK;
}

/* Puts Apple's handler back. UI task. */
void rvx_irq_detach(u32 number)
{
    for (unsigned i = 0; i < SLOTS; i++) {
        struct slot *s = slots + i;
        if (!s->core || s->number != number)
            continue;
        u32 irq = cfw_rvx_lock();
        Handler *entry = table() + number;
        if (*entry == runners[i])
            *entry = s->apple;
        s->core = NULL;
        cfw_rvx_unlock(irq);
        if (!--attached)
            rvx_unbind_core(&route);
        return;
    }
}
