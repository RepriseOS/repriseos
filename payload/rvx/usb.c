/* SPDX-License-Identifier: GPL-3.0-only */
#include "internal.h"
#include "osos.h"
#include "patch.h"
#include "../../rvx-sdk/rv_usb.h"
#include "../../rvx-sdk/rv_sites.h"
#include "../../rvx-sdk/osos-2.0.5.h"

/* Two gates. USB Debug's holder refuses the disk client's yield, so the
 * storage arbiter keeps the disk local and Apple posts no request. The
 * picker lets the yield post Apple's request and holds
 * App_HandleDiskModeRequest until the choice; the host waits for the disk
 * meanwhile. Disk runs the held request. The yield runs on the storage task
 * and reads only `holder`; the rest runs on the UI task. */
enum { READY, REQUESTED, ASKING, DISK, CHARGE, FUNCTION };
/* A host that answers no more while the cable stays powered: the session
 * stays invalid for this many polls. Shorter waits, after a restart or
 * while macOS asks to allow the accessory, keep the connection. */
enum { GONE_POLLS = 300 };
static Pkg *volatile picker, *volatile holder;
static uint8_t state, held;
static uint16_t missing;
static void (*notify)(void *arg, enum rv_usb_event event);
static void *notify_arg;
static struct rv_timer *poll;

#include "core_sites.h"

static void update(void *arg);

static PATCH_ARM u32 disk_yield(void *client, const void *next)
{
    return holder ? 0 : rvx_next(next, (u32)client, 0, 0, 0, 0, 0);
}

/* The cable's 100 ms watch runs from the request until the cable is out.
 * While Apple's disk mode still runs, as after a cable pulled without eject,
 * its request goes to Apple: a screen over the disk-mode screen meets closed
 * fonts, and the disk-mode controller it uncovers faults. */
static PATCH_ARM u32 disk_request(void *app, const void *next)
{
    if (RV_FIELD(app, App_disk_mode_state, uint8_t) != DiskModeState_Idle)
        return rvx_next(next, (u32)app, 0, 0, 0, 0, 0);
    if (picker && state == READY) {
        if (!poll)
            poll = rv_timer_start((rv_extension_handle)picker, 100, 1, update, NULL);
        if (!poll) /* no memory: Apple's disk mode */
            return rvx_next(next, (u32)app, 0, 0, 0, 0, 0);
        state = REQUESTED;
        missing = 0;
    }
    int hold = picker && state != DISK;
    held |= hold;
    return hold ? 0 : rvx_next(next, (u32)app, 0, 0, 0, 0, 0);
}

static const struct rvx_hook gates[] = {
    {RV_SITE_DiskClient_Yield_slot, (u32)disk_yield, 0, RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_App_HandleDiskModeRequest_call, (u32)disk_request, 0, RV_HOOK_MODE_FILTER, 0},
};

/* A held request leaves the yield's posted flag set, which stops Apple
 * from posting the next connection's request. */
static void drop_held(void)
{
    if (held)
        RV_FIELD(ADDR_DiskClient, DiskClient_request_posted, uint8_t) = 0;
    held = 0;
}

static void stop_poll(void)
{
    if (poll)
        rv_timer_stop((rv_extension_handle)picker, poll);
    poll = NULL;
}

static int acquire(void)
{
    /* Extensions load before Apple creates the App: no disk mode then. */
    void *app = *(void **)ADDR_App;
    if (app && RV_FIELD(app, App_disk_mode_state, uint8_t) != DiskModeState_Idle)
        return CONFLICT;
    if (picker || holder)
        return OK;
    int result = rvx_bind_core(gates);
    if (result == OK && (result = rvx_bind_core(gates + 1)) != OK)
        rvx_unbind_core(gates);
    return result;
}

static void release(void)
{
    if (!picker && !holder) {
        rvx_unbind_core(gates + 1);
        rvx_unbind_core(gates);
    }
}

int rv_usb_hold_disk(rv_extension_handle self, int hold)
{
    Pkg *p = (Pkg *)self;
    if (!p)
        return BAD_ARGUMENT;
    if (holder && holder != p)
        return ALREADY_BOUND;
    if (hold) {
        int result = acquire();
        if (result != OK)
            return result;
        holder = p;
    } else if (holder) {
        holder = NULL;
        release();
    }
    return OK;
}

static void update(void *arg)
{
    (void)arg;
    if (state == READY || rvx_usb_restarting())
        return;
    if (rvx_usb_connected())
        missing = 0;
    else
        missing++;
    int cable = rvx_usb_cable_in();
    /* The function's device loop ends for good when the session drops. */
    int lost = state == FUNCTION && !rvx_usb_function_connected();
    /* A car that asked for the disk first and then selected HID: the
     * accessory session has the connection. */
    if (state != FUNCTION && state != DISK && rvx_usb_hid_active())
        lost = 1;
    if (!cable || lost || missing >= GONE_POLLS) {
        /* With the cable in, a function reconnects as Apple's. */
        missing = 0;
        if (state == FUNCTION)
            rvx_usb_function_disconnect(cable);
        drop_held();
        int delivered = state != REQUESTED;
        state = READY;
        stop_poll();
        if (delivered)
            notify(notify_arg, RV_USB_DISCONNECTED);
    } else if (state == REQUESTED && !missing) {
        state = ASKING;
        notify(notify_arg, RV_USB_COMPUTER);
    } else if (state == FUNCTION) {
        rvx_usb_function_tick();
    }
}

/* Ending the watch hands a waiting computer the disk, unless a holder keeps
 * it, and brings a function connection back as Apple's. */
int rv_usb_watch(rv_extension_handle self,
                 void (*event)(void *arg, enum rv_usb_event event), void *arg)
{
    Pkg *p = (Pkg *)self;
    if (!p)
        return BAD_ARGUMENT;
    if (picker && picker != p)
        return ALREADY_BOUND;
    if (!event) {
        if (picker) {
            void *app = *(void **)ADDR_App;
            int replay = held && !holder && app &&
                         (state == REQUESTED || state == ASKING);
            if (state == FUNCTION)
                rvx_usb_function_disconnect(1);
            stop_poll();
            picker = NULL;
            notify = NULL;
            state = READY;
            if (replay) {
                held = 0;
                NATIVE_CALL(App_HandleDiskModeRequest)(app);
            }
            drop_held();
            release();
        }
        return OK;
    }
    if (picker)
        return CONFLICT;
    int result = acquire();
    if (result != OK)
        return result;
    notify = event;
    notify_arg = arg;
    picker = p;
    return OK;
}

int rv_usb_select(rv_extension_handle self, enum rv_usb_mode mode)
{
    if (!self || picker != (Pkg *)self || state != ASKING || !rvx_usb_connected())
        return NOT_BOUND;
    if (mode == RV_USB_FUNCTION) {
        if (holder)
            return CONFLICT;
        int result = rvx_usb_function_connect();
        if (result == OK) {
            state = FUNCTION;
            drop_held();
        }
        return result;
    }
    if (mode != RV_USB_DISK && mode != RV_USB_CHARGE)
        return BAD_ARGUMENT;
    if (mode == RV_USB_DISK && holder)
        return CONFLICT;
    state = mode == RV_USB_DISK ? DISK : CHARGE;
    void *app = *(void **)ADDR_App;
    if (mode == RV_USB_DISK && held && app) {
        held = 0;
        NATIVE_CALL(App_HandleDiskModeRequest)(app);
    }
    return OK;
}

/* The function closes: its connection ends, and a computer it held asks the
 * picker again after the reconnect. */
void rvx_usb_function_ended(void)
{
    if (state != FUNCTION)
        return;
    rvx_usb_function_disconnect(1);
    state = READY;
    drop_held();
    stop_poll();
}

void rvx_usb_forget(Pkg *p, const struct rvx_module *m)
{
    if (p == picker &&
        (m == p->modules || (uintptr_t)notify - (uintptr_t)m->image < m->size ||
         (uintptr_t)notify_arg - (uintptr_t)m->image < m->size))
        rv_usb_watch((rv_extension_handle)p, NULL, NULL);
    if (p == holder && m == p->modules)
        rv_usb_hold_disk((rv_extension_handle)p, 0);
}
