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
#include "rvx_libraries.inc"

static void update(void *arg);

/* The function an extension opened, when the core library usb is loaded. */
static const struct rvx_usb_function_calls *function(void)
{
    const struct rvx_library *l = rvx_library_at(RVX_LIBRARY_USB);
    return l ? l->calls : NULL;
}

int rvx_usb_function_connected(void)
{
    const struct rvx_usb_function_calls *c = function();
    return c && c->connected();
}

static void function_disconnect(int reconnect)
{
    const struct rvx_usb_function_calls *c = function();
    if (c)
        c->disconnect(reconnect);
}

/* The USB connection and its restart, for the picker and for an accessory
 * session. */
enum {
    HID_INTERFACE = 3,
    /* The USB role manager's role of the USB device task. */
    USB_ROLE = 1,
};

volatile uint8_t rvx_usb_keep_switch;
u32 rvx_usb_keep_us;

static void *device(void)
{
    return RV_FIELD((uint8_t *)ADDR_USBDeviceState, USBDeviceState_device, void *);
}

int rvx_usb_hid_active(void)
{
    void *usb = device();
    void *hid = usb ? RV_FIELD(usb, USBDevice_interfaces + 4 * HID_INTERFACE, void *) : NULL;
    return hid && RV_FIELD(hid, USBHID_active, uint8_t);
}

/* The USB device task: the role 1 client of the USB role manager. */
static void *device_task(void)
{
    void *manager = *(void *const *)ADDR_USBRoleManager_instance;
    void **clients = manager ? RV_FIELD(manager, USBRoleManager_clients, void **) : NULL;
    void *task = clients ? clients[USB_ROLE] : NULL;
    return task && *(const u32 *)task == ADDR_USBDeviceTask_vtable ? task : NULL;
}

/* The role manager holds the USB role: a cable is in. It leaves the role
 * when the cable goes, and keeps it while the device task restarts or a
 * host has yet to enumerate the iPod. */
int rvx_usb_cable_in(void)
{
    void *manager = *(void *const *)ADDR_USBRoleManager_instance;
    return manager && RV_FIELD(manager, USBRoleManager_role, uint8_t) == USB_ROLE;
}

/* The USB role and a valid session on the controller. */
int rvx_usb_connected(void)
{
    void *usb = device();
    return usb && rvx_usb_cable_in() &&
           NATIVE_CALL(USBController_IsSessionValid)(RV_FIELD(usb, USBDevice_controller, void *));
}

static PATCH_ARM u32 restart_event(void *self, const uint8_t *event);
static const void *const restart_vtable[EventRecipient_event_method / 4 + 1] = {
    [EventRecipient_event_method / 4] = restart_event};

static struct {
    const void *vtable;
} restart_recipient = {restart_vtable};

static u32 restart_timer[EventTimer_bytes / 4];
static uint8_t restart_timer_ready;
static volatile uint8_t restart_pending;
/* The flag of the accessory session that asked for the restart. */
static volatile uint8_t *volatile session_restarting;

int rvx_usb_stop_connection(volatile uint8_t *restarting)
{
    void *task = device_task();
    if (!task || !(restarting ? rvx_usb_connected() : rvx_usb_cable_in()))
        return 0;
    u32 irq = cfw_rvx_lock();
    int taken = !restart_pending;
    restart_pending = 1;
    cfw_rvx_unlock(irq);
    if (!taken)
        return 0;
    if (restarting) {
        *restarting = 1;
        session_restarting = restarting;
    }
    NATIVE_CALL(USBDeviceTask_RequestStop)(task);
    return 1;
}

/* A cable pulled since the stop left the USB role, and the next plug starts
 * the task. `restart_pending` clears last: the start would undo a stop that
 * came before it. */
void rvx_usb_start_connection(void)
{
    void *task = device_task();
    if (task && rvx_usb_cable_in()) {
        /* A stop asked of a loop that had already ended would end this one. */
        *(volatile uint8_t *)(ADDR_USBDeviceState + USBDeviceState_stop_requested) = 0;
        rvx_usb_keep_us = NATIVE_CALL(Clock_GetMicroseconds)();
        rvx_usb_keep_switch = 1;
        NATIVE_CALL(USBDeviceTask_Start)(task);
    }
    volatile uint8_t *restarting = session_restarting;
    session_restarting = NULL;
    if (restarting)
        *restarting = 0;
    restart_pending = 0;
}

static PATCH_ARM u32 restart_event(void *self, const uint8_t *event)
{
    (void)self;
    if (!event || RV_FIELD(event, Event_kind, u32) != Event_Timer)
        return 0;
    rvx_usb_start_connection();
    return 1;
}

int rvx_usb_restart(volatile uint8_t *restarting)
{
    if (!restart_timer_ready) {
        NATIVE_CALL(UI_InitializeEventTimer)(&restart_recipient, restart_timer,
                                             RVX_USB_RESTART_MS, NULL);
        NATIVE_CALL(Timer_SetPeriod)(restart_timer, RVX_USB_RESTART_MS);
        restart_timer_ready = 1;
    }
    if (!rvx_usb_stop_connection(restarting))
        return 0;
    NATIVE_CALL(Timer_Start)(restart_timer);
    return 1;
}

/* A restart for the USB picker, while the iPod holds the disk: a connection
 * no host has configured, or one a computer holds, starts again so the host
 * reads the descriptors. A HID connection stays with the accessory session. */
int rvx_usb_restart_local(void)
{
    void *app = *(void **)ADDR_App;
    if (!app || RV_FIELD(app, App_disk_mode_state, uint8_t) != DiskModeState_Idle ||
        rvx_usb_hid_active())
        return 0;
    return rvx_usb_restart(NULL);
}

int rvx_usb_restarting(void)
{
    return restart_pending;
}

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
            function_disconnect(cable);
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
        const struct rvx_usb_function_calls *c = function();
        if (c)
            c->tick();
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
                function_disconnect(1);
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
        const struct rvx_usb_function_calls *c = function();
        int result = c ? c->connect() : NOT_FOUND;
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
    function_disconnect(1);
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
