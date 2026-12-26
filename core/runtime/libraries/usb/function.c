/* SPDX-License-Identifier: GPL-3.0-only */

/* A USB function an extension hosts in place of the disk (rv_usb.h). While
 * the picker selects it, one USB device loop runs with the core's interface
 * object in place of the disk's:
 *
 * - Descriptors: the core serves the device, configuration, other-speed and
 *   string descriptors from the function's blob, with Apple's VID and PID.
 * - Requests: GET_STATUS, GET_CONFIGURATION, GET_INTERFACE and SET_INTERFACE
 *   stay in the core. The other standard interface requests without a data
 *   stage stall. The function's
 *   `control` gets the other IN requests, class and vendor requests without
 *   a data stage, and class requests with a data stage to interface 0. It
 *   runs on Apple's USB device task.
 * - Iso OUT: Apple's controller driver arms an iso OUT endpoint for one
 *   packet and drops the received length. A core interrupt handler (irq.c)
 *   runs before Apple's. It takes each packet of endpoint 2, reads its
 *   length from DOEPTSIZ, copies the frames into the function's ring and
 *   arms the next buffer.
 * - Transfers: a worker task submits bulk and interrupt transfers without
 *   waiting and polls for their end while any is in flight. */

#include "function.h"

enum { METHODS = 12, WORKER_STACK = 0x2000, WORKER_LEVEL = 1 };

struct usb_function usb_function;

uint32_t rv_usb_capabilities(void)
{
    return RV_USB_CAPABILITY_FUNCTION | RV_USB_CAPABILITY_ISO_OUT;
}

/* Callbacks: `callers` counts those in the function's code under the lock,
 * and close waits for it to reach 0 after it took `fn` away. The callbacks
 * set no running marker: a crash in one is found by its address. */
PATCH_ARM const struct rv_usb_function *function_enter(void)
{
    u32 irq = cfw_rvx_lock();
    const struct rv_usb_function *fn = usb_function.fn;
    if (fn)
        usb_function.callers++;
    cfw_rvx_unlock(irq);
    return fn;
}

PATCH_ARM void function_leave(void)
{
    u32 irq = cfw_rvx_lock();
    usb_function.callers--;
    cfw_rvx_unlock(irq);
}

static PATCH_ARM int control(const struct rv_usb_setup *s, uint8_t *data)
{
    const struct rv_usb_function *fn = function_enter();
    if (!fn)
        return -1;
    int result = -1;
    if (fn->control)
        result = fn->control(usb_function.arg, s, data);
    function_leave();
    return result;
}

static PATCH_ARM void event(enum rv_usb_function_event e, u32 value)
{
    const struct rv_usb_function *fn = function_enter();
    if (!fn)
        return;
    if (fn->event)
        fn->event(usb_function.arg, e, value);
    function_leave();
}

/* The interface object Apple's device loop calls in place of the disk's */

/* The methods the function leaves alone answer 0: no endpoint of its own,
 * no read buffer, no alternate setting. */
static PATCH_ARM int none(void)
{
    return 0;
}

static PATCH_ARM int activate(void *self, int high_speed)
{
    (void)self;
    usb_function.high_speed = high_speed != 0;
    for (u32 i = 0; i < usb_function.endpoints; i++) {
        struct endpoint *e = usb_function.ep + i;
        /* The last argument at 1 turns on Apple's incomplete-iso handling
         * (USBController_ConfigureEndpoint): iso OUT takes 4 and leaves it
         * off, since the core takes those packets itself. Bulk and interrupt
         * take 0, as Apple's HID does. */
        u32 packet = e->max_packet;
        if (!high_speed && e->type == BULK)
            packet = 64;
        NATIVE_CALL(USB_ConfigureEndpoint)(usb_function.device, e->address, e->type,
                                           packet, 1, e->type == ISO ? 4 : 0);
        NATIVE_CALL(USB_EnableEndpoint)(usb_function.device, e->address);
    }
    for (u32 i = 0; i < RV_USB_INTERFACES; i++)
        usb_function.alternate[i] = 0;
    usb_function.configured = 1;
    event(RV_USB_FUNCTION_EVENT_ACTIVE, usb_function.high_speed);
    return 1;
}

static PATCH_ARM void deactivate(void *self)
{
    (void)self;
    u32 irq = cfw_rvx_lock();
    usb_function.streaming = 0;
    usb_function.generation++;
    cfw_rvx_unlock(irq);
    if (usb_function.configured)
        for (u32 i = 0; i < usb_function.endpoints; i++)
            NATIVE_CALL(USB_ReleaseEndpoint)(usb_function.device,
                                             usb_function.ep[i].address);
    usb_function.configured = 0;
    if (usb_function.work)
        NATIVE_CALL(Semaphore_Post)(usb_function.work);
    event(RV_USB_FUNCTION_EVENT_INACTIVE, 0);
}

/* Class writes with a data stage reach interface 0. */
static PATCH_ARM void *write_buffer(void *self, const struct rv_usb_setup *s)
{
    (void)self;
    if (!usb_function.fn || (s->type & 0x60) != 0x20 || !s->length ||
        s->length > RV_USB_CONTROL_OUT_BYTES)
        return NULL;
    return RV_FIELD(usb_function.device, USBDevice_ep0_buffer, void *);
}

static PATCH_ARM int write_control(void *self, const struct rv_usb_setup *s, u32 bytes)
{
    uint8_t *buf = write_buffer(self, s);
    return buf && bytes == s->length && control(s, buf) >= 0 ? 0 : -1;
}

static const void *methods[METHODS];
static const void *const *const interface = methods;

static void fill_methods(void)
{
    for (u32 i = 0; i < METHODS; i++)
        methods[i] = (const void *)none;
    methods[USBInterface_activate_method / 4] = (const void *)activate;
    methods[USBInterface_deactivate_method / 4] = (const void *)deactivate;
    methods[USBInterface_write_buffer_method / 4] = (const void *)write_buffer;
    methods[USBInterface_control_write_method / 4] = (const void *)write_control;
}

/* Hooks on Apple's device loop */

/* Replace the disk interface for this device loop only. Apple's
 * SET_CONFIGURATION and reset paths keep owning its lifetime. The receive
 * buffers outlive the loop: the controller may write them until it ends. */
static PATCH_ARM u32 run(uint8_t *usb, const void *next)
{
    void **interfaces = (void **)(usb + USBDevice_interfaces);
    void *disk = interfaces[0];
    u32 count = RV_FIELD(usb, USBDevice_configuration_count, u32);
    u32 irq = cfw_rvx_lock();
    int mine = usb_function.pending && count == 2;
    usb_function.pending = 0;
    if (mine) {
        usb_function.device = usb;
        usb_function.active = 1;
    }
    cfw_rvx_unlock(irq);
    if (!mine)
        return rvx_next(next, (u32)usb, 0, 0, 0, 0, 0);
    interfaces[0] = (void *)&interface;
    RV_FIELD(usb, USBDevice_configuration_count, u32) = 1;
    u32 result = rvx_next(next, (u32)usb, 0, 0, 0, 0, 0);
    interfaces[0] = disk;
    RV_FIELD(usb, USBDevice_configuration_count, u32) = count;
    int was_configured = usb_function.configured;
    irq = cfw_rvx_lock();
    usb_function.configured = usb_function.streaming = usb_function.active = 0;
    void *raw = usb_function.release_rx ? usb_function.raw_rx : NULL;
    if (raw) {
        usb_function.raw_rx = NULL;
        usb_function.rx = NULL;
        usb_function.release_rx = 0;
    }
    cfw_rvx_unlock(irq);
    if (was_configured)
        event(RV_USB_FUNCTION_EVENT_INACTIVE, 0);
    if (usb_function.work)
        NATIVE_CALL(Semaphore_Post)(usb_function.work);
    if (raw)
        osos_import_free(raw);
    return result;
}

static PATCH_ARM u32 read_request(uint8_t *usb, u32 *length, const void *next)
{
    if (!usb_function.active)
        return rvx_next(next, (u32)usb, (u32)length, 0, 0, 0, 0);
    const struct rv_usb_setup *s = (const struct rv_usb_setup *)(usb + USBDevice_setup);
    uint8_t *buf = RV_FIELD(usb, USBDevice_descriptor_buffer, uint8_t *);
    if (!buf || !usb_function.fn)
        return 0;
    int bytes = 0;
    u32 kind = s->value >> 8, index = s->value & 255;
    int descriptor = s->type == 0x80 && s->request == 6;
    if (descriptor && (kind == 2 || kind == 7)) {
        if (index)
            return 0;
        int high = NATIVE_CALL(USBController_IsHighSpeed)();
        bytes = function_configuration(buf, kind == 7 ? !high : high, kind);
    } else if (descriptor && kind == 3 && index >= RV_USB_STRING_FIRST) {
        if (index >= RV_USB_STRING_FIRST + (u32)usb_function.fn->string_count)
            return 0;
        bytes =
            function_string(buf, usb_function.fn->strings[index - RV_USB_STRING_FIRST]);
    } else if (descriptor && (kind == 1 || kind == 3 || kind == 6)) {
        /* Apple's descriptors with the function's class, one configuration,
         * the product string and a letter on the serial. The whole string is
         * built when the host asks for its length byte only. */
        u32 apple = 255;
        if (!NATIVE_CALL(USB_HandleGetDescriptor)(usb, &apple))
            return 0;
        bytes = apple;
        if (kind == 1 || kind == 6) {
            if (usb_function.has_iad) {
                buf[4] = 0xef;
                buf[5] = 2;
                buf[6] = 1;
            }
            buf[kind == 1 ? 17 : 8] = 1;
        } else if (index == 2 && usb_function.fn->product) {
            bytes = function_string(buf, usb_function.fn->product);
        } else if (index == 3 && usb_function.fn->serial_suffix && bytes >= 2 &&
                   bytes <= 252) {
            buf[bytes++] = (uint8_t)usb_function.fn->serial_suffix;
            buf[bytes++] = 0;
            buf[0] = bytes;
        }
    } else if (s->request == 0 && s->type >= 0x80 && s->type <= 0x82) {
        buf[0] = buf[1] = 0;
        bytes = 2;
    } else if (s->type == 0x80 && s->request == 8) {
        buf[0] = usb_function.configured;
        bytes = 1;
    } else if (s->type == 0x81 && s->request == 10) {
        if (!usb_function.configured || s->index >= usb_function.interfaces)
            return 0;
        buf[0] = usb_function.alternate[s->index];
        bytes = 1;
    } else if (usb_function.configured && (s->type & 0x7f) != 0) {
        bytes = control(s, buf);
        /* USB Debug and Apple answer the vendor reads the function leaves. */
        if (bytes < 0 && s->type == 0xc0)
            return rvx_next(next, (u32)usb, (u32)length, 0, 0, 0, 0);
        if (bytes > RV_USB_CONTROL_IN_BYTES)
            bytes = RV_USB_CONTROL_IN_BYTES;
    }
    if (bytes <= 0)
        return 0;
    *length = (u32)bytes < s->length ? (u32)bytes : s->length;
    return (u32)buf;
}

static PATCH_ARM void set_interface(u32 number, u32 alternate)
{
    u32 irq = cfw_rvx_lock();
    usb_function.alternate[number] = alternate;
    if (number == usb_function.iso_interface) {
        int on = usb_function.iso_alternates >> alternate & 1;
        if (on && !usb_function.streaming && usb_function.fn && usb_function.rx &&
            !usb_function.release_rx) {
            iso_start();
        } else if (!on && usb_function.streaming) {
            usb_function.streaming = 0;
            iso_disarm();
        }
    }
    cfw_rvx_unlock(irq);
    event(RV_USB_FUNCTION_EVENT_ALTERNATE, number | alternate << 8);
}

/* Requests without a data stage. SET_INTERFACE stays here and the other
 * standard interface requests stall. Apple's own vendor command (0x40, the
 * charge level) and the standard device and endpoint requests go to Apple,
 * the class and vendor requests to `control`. */
static PATCH_ARM u32 no_data(uint8_t *usb, const void *next)
{
    const struct rv_usb_setup *s = (const struct rv_usb_setup *)(usb + USBDevice_setup);
    u32 recipient = s->type & 0x1f, kind = s->type & 0x60;
    if (!usb_function.active || (kind == 0 && recipient != 1) ||
        (s->type == 0x40 && s->request == 0x40))
        return rvx_next(next, (u32)usb, 0, 0, 0, 0, 0);
    if (!usb_function.configured || !usb_function.fn)
        return 0;
    if (kind == 0) {
        if (s->request != 11 || s->index >= usb_function.interfaces ||
            s->value > usb_function.max_alternate[s->index])
            return 0;
        set_interface(s->index, s->value);
        return 1;
    }
    return control(s, NULL) >= 0;
}

static const struct rvx_hook hooks[] = {
    {RV_CORE_SITE_USB_RunDeviceLoop_call, (u32)run, 0, RV_HOOK_MODE_FILTER, 0},
    {RV_SITE_USB_DispatchControlRead_call, (u32)read_request, 0, RV_HOOK_MODE_FILTER,
     0},
    {RV_SITE_USB_DispatchNoDataRequest_call, (u32)no_data, 0, RV_HOOK_MODE_FILTER, 0},
};
static unsigned bound;

/* Connection, for usb.c */

/* A cable that came out ends the device loop by itself. With the cable in,
 * `reconnect` starts Apple's loop, after a running function loop or once
 * that has ended. The hooks of a running loop stay bound and pass through;
 * the next connect reuses them. */
static void function_disconnect(int reconnect)
{
    u32 irq = cfw_rvx_lock();
    usb_function.pending = 0;
    usb_function.streaming = 0;
    int active = usb_function.active;
    void *raw = NULL;
    if (active) {
        iso_disarm();
        usb_function.release_rx = 1;
    } else {
        raw = usb_function.raw_rx;
        usb_function.raw_rx = NULL;
        usb_function.rx = NULL;
    }
    cfw_rvx_unlock(irq);
    rvx_irq_detach(USB_Interrupt);
    if (!active) {
        if (raw)
            osos_import_free(raw);
        while (bound)
            rvx_unbind_core(hooks + --bound);
    }
    if (reconnect)
        rvx_usb_restart_local();
}

static int function_connect(void)
{
    if (!usb_function.fn)
        return NOT_FOUND;
    if (usb_function.active || usb_function.pending)
        return CONFLICT;
    if (!usb_function.work && !(usb_function.work = NATIVE_CALL(Semaphore_Create)()))
        return NO_MEMORY;
    if (!usb_function.task &&
        !(usb_function.task = NATIVE_CALL(Process_SpawnLevel)(
              "RVXUSB", function_worker, WORKER_STACK, WORKER_LEVEL)))
        return NO_MEMORY;
    fill_methods();
    while (bound < sizeof hooks / sizeof hooks[0]) {
        if (rvx_bind_core(hooks + bound) != OK) {
            function_disconnect(0);
            return CONFLICT;
        }
        ++bound;
    }
    if (usb_function.iso_interface != 0xff) {
        /* No loop runs: buffers a loop left behind may suit another packet
         * size. */
        usb_function.release_rx = 0;
        if (usb_function.raw_rx)
            osos_import_free(usb_function.raw_rx);
        usb_function.raw_rx = osos_import_alloc(2 * RX_STRIDE + 32);
        int result = usb_function.raw_rx
                         ? rvx_irq_attach(USB_Interrupt, iso_interrupt)
                         : NO_MEMORY;
        if (result != OK) {
            function_disconnect(0);
            return result;
        }
        usb_function.rx = (uint8_t *)(((u32)usb_function.raw_rx + 31) & ~31u);
    }
    usb_function.pending = 1;
    if (rvx_usb_restart_local())
        return OK;
    function_disconnect(0);
    return CONFLICT;
}

static int function_connected(void)
{
    return usb_function.active || usb_function.pending;
}

/* Opening and closing */

int rv_usb_open(rv_extension_handle self, const struct rv_usb_function *fn, void *arg)
{
    Pkg *p = (Pkg *)self;
    if (!p || !fn || fn->struct_size < sizeof *fn || !fn->descriptors ||
        !fn->descriptor_bytes || fn->descriptor_bytes > RV_USB_DESCRIPTOR_BYTES ||
        fn->string_count > RV_USB_STRINGS || (fn->string_count && !fn->strings) ||
        (fn->serial_suffix && (fn->serial_suffix < 'A' || fn->serial_suffix > 'Z')))
        return BAD_ARGUMENT;
    for (u32 i = 0; i < fn->string_count; i++)
        if (!fn->strings[i])
            return BAD_ARGUMENT;
    if (usb_function.owner)
        return usb_function.owner == p ? CONFLICT : ALREADY_BOUND;
    if (function_connected())
        return CONFLICT;
    if (!function_parse(fn))
        return BAD_ARGUMENT;
    usb_function.arg = arg;
    usb_function.owner = p;
    usb_function.fn = fn;
    return OK;
}

void rv_usb_close(rv_extension_handle self)
{
    if (!self || (Pkg *)self != usb_function.owner)
        return;
    rvx_usb_function_ended();
    u32 irq = cfw_rvx_lock();
    usb_function.fn = NULL;
    cfw_rvx_unlock(irq);
    while (usb_function.callers)
        NATIVE_CALL(Scheduler_YieldOrDelay)(1);
    /* The worker ends the queued transfers without `done`. */
    if (usb_function.work) {
        int queued = 1;
        while (queued) {
            NATIVE_CALL(Semaphore_Post)(usb_function.work);
            NATIVE_CALL(Scheduler_YieldOrDelay)(1);
            queued = 0;
            for (u32 i = 0; i < usb_function.endpoints; i++)
                queued |=
                    usb_function.ep[i].head != NULL || usb_function.ep[i].slot >= 0;
        }
    }
    usb_function.owner = NULL;
    usb_function.arg = NULL;
}

/* Closes the function when `m` holds it, its callbacks or its argument. */
static void function_forget(Pkg *p, const struct rvx_module *m)
{
    const struct rv_usb_function *fn = usb_function.fn;
    if (usb_function.owner != p || !fn)
        return;
    const void *refs[] = {fn, (const void *)fn->control, (const void *)fn->event,
                          usb_function.arg, fn->iso_ring};
    int inside = m == p->modules;
    for (u32 i = 0; i < 5; i++)
        inside |= refs[i] && (uintptr_t)refs[i] - (uintptr_t)m->image < m->size;
    if (inside)
        rv_usb_close((rv_extension_handle)p);
}

static int idle(void)
{
    return !usb_function.owner && !usb_function.task && !usb_function.work && !bound &&
           !usb_function.raw_rx;
}

static const struct rvx_usb_function_calls calls = {
    function_connect, function_connected, function_disconnect, iso_tick};

const struct rvx_library rvx_library __attribute__((used, section(".rvx.overlay"))) = {
    RVX_LIBRARY_MAGIC, rvx_library_exports, function_forget, idle, &calls};
