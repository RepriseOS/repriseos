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

#include "../../internal.h"
#include "osos.h"
#include "patch.h"
#include "../../core_sites.h"
#include "../../../../rvx-sdk/rv_usb.h"
#include "../../../../rvx-sdk/rv_sites.h"
#include "../../../../rvx-sdk/osos-2.0.5.h"

enum {
    ENDPOINTS = 2, ISO = 1, BULK = 2, INTERRUPT = 3, METHODS = 12,
    /* Endpoint 2 OUT registers of the DWC2 controller. */
    DAINT = USBControllerRegisters_daint,
    DOEPCTL = USBControllerRegisters_doepctl0 + 2 * USBControllerRegisters_endpoint_stride,
    DOEPINT = USBControllerRegisters_doepint0 + 2 * USBControllerRegisters_endpoint_stride,
    DOEPTSIZ = USBControllerRegisters_doeptsiz0 + 2 * USBControllerRegisters_endpoint_stride,
    DOEPDMA = USBControllerRegisters_doepdma0 + 2 * USBControllerRegisters_endpoint_stride,
    XFER_DONE = 1, EP_DISABLED = 2,
    ISO_PACKET_MAX = 1023, /* the largest full-speed packet */
    WORKER_STACK = 0x2000, WORKER_LEVEL = 1,
    STALL_TICKS = 2, /* watchdog ticks without a packet before a restart */
};
#define EPENA (1u << 31)
#define EPDIS (1u << 30)
#define SETODD (1u << 29)
#define SETEVEN (1u << 28)
#define SNAK (1u << 27)
#define CNAK (1u << 26)
#define ODD_FRAME (1u << 16)
/* A receive buffer: one packet, in whole cache lines. */
#define RX_STRIDE ((f.iso_packet + 31u) & ~31u)
#define REG(offset) (*(volatile u32 *)(ADDR_USBController_Registers + (offset)))
#define BARRIER() __asm__ volatile("" ::: "memory")

struct endpoint {
    uint8_t address, type, interval;
    uint16_t max_packet;
    struct rv_usb_transfer *head, *tail;
    int slot;       /* Apple's slot of the transfer in flight, -1 for none */
    u32 generation; /* the configuration the transfer in flight went out on */
};

static struct {
    Pkg *owner;
    const struct rv_usb_function *fn;
    void *arg;
    struct endpoint ep[ENDPOINTS];
    uint8_t endpoints, interfaces, has_iad;
    uint8_t iso_interface;  /* the interface whose alternates carry iso OUT */
    uint8_t iso_alternates; /* bit n: alternate n carries it */
    uint8_t max_alternate[RV_USB_INTERFACES], alternate[RV_USB_INTERFACES];
    volatile uint8_t callers; /* callbacks running in the function's code */
    volatile uint8_t configured, pending, active, streaming, high_speed, release_rx;
    uint8_t armed, idle_ticks;
    uint16_t iso_packet;
    u32 parity;               /* SETEVEN or SETODD for the next packet */
    volatile u32 packets, last_packets;
    volatile u32 generation;  /* counts deactivations */
    uint8_t *device;
    uint8_t *rx; /* two RX_STRIDE buffers */
    void *raw_rx;
} f;

static void *worker_work, *worker_task;

uint32_t rv_usb_capabilities(void)
{
    return RV_USB_HAS_FUNCTION | RV_USB_HAS_ISO_OUT;
}

/* Callbacks: `callers` counts those in the function's code under the lock,
 * and close waits for it to reach 0 after it took `fn` away. The callbacks
 * set no running marker: a crash in one is found by its address. */
static PATCH_ARM const struct rv_usb_function *enter(void)
{
    u32 irq = cfw_rvx_lock();
    const struct rv_usb_function *fn = f.fn;
    if (fn)
        f.callers++;
    cfw_rvx_unlock(irq);
    return fn;
}

static PATCH_ARM void leave(void)
{
    u32 irq = cfw_rvx_lock();
    f.callers--;
    cfw_rvx_unlock(irq);
}

static PATCH_ARM int control(const struct rv_usb_setup *s, uint8_t *data)
{
    const struct rv_usb_function *fn = enter();
    if (!fn)
        return -1;
    int result = -1;
    if (fn->control)
        result = fn->control(f.arg, s, data);
    leave();
    return result;
}

static PATCH_ARM void event(enum rv_usb_function_event e, u32 value)
{
    const struct rv_usb_function *fn = enter();
    if (!fn)
        return;
    if (fn->event)
        fn->event(f.arg, e, value);
    leave();
}

/* Descriptors */

static struct endpoint *endpoint_of(u32 address)
{
    for (u32 i = 0; i < f.endpoints; i++)
        if (f.ep[i].address == address)
            return f.ep + i;
    return NULL;
}

static int string_ok(const struct rv_usb_function *fn, u32 index)
{
    return !index || (index >= RV_USB_STRING_FIRST &&
                      index < RV_USB_STRING_FIRST + (u32)fn->string_count);
}

/* Walks the blob once: the endpoints, the interfaces and their alternates,
 * and the interface that carries iso OUT. 0 for a blob outside the limits
 * of rv_usb.h. */
static int parse(const struct rv_usb_function *fn)
{
    const uint8_t *d = fn->descriptors;
    u32 bytes = fn->descriptor_bytes, interface = 0, alternate = 0;
    int seen_interface = 0;
    f.endpoints = f.interfaces = f.has_iad = 0;
    f.iso_interface = 0xff;
    f.iso_alternates = 0;
    for (u32 i = 0; i < RV_USB_INTERFACES; i++)
        f.max_alternate[i] = 0;
    for (u32 at = 0; at < bytes;) {
        u32 length = d[at];
        if (length < 2 || at + length > bytes)
            return 0;
        const uint8_t *x = d + at;
        u32 kind = x[1];
        if ((kind == 11 && length != 8) || (kind == 4 && length != 9) ||
            (kind == 5 && length != 7 && length != 9) || kind < 4 || kind == 6 ||
            kind == 7)
            return 0;
        if (kind == 11) {
            f.has_iad = 1;
            if (!string_ok(fn, x[7]))
                return 0;
        } else if (kind == 4) {
            interface = x[2];
            alternate = x[3];
            if (interface >= RV_USB_INTERFACES || alternate > 7 || !string_ok(fn, x[8]))
                return 0;
            seen_interface = 1;
            if (interface + 1u > f.interfaces)
                f.interfaces = interface + 1;
            if (alternate > f.max_alternate[interface])
                f.max_alternate[interface] = alternate;
        } else if (kind == 5) {
            u32 address = x[2], type = x[3] & 3, packet = x[4] | x[5] << 8;
            int fits = (address == RV_USB_EP_02 && type != 0) ||
                       (address == RV_USB_EP_83 && (type == BULK || type == INTERRUPT));
            u32 largest = type == BULK ? 512 : type == ISO ? ISO_PACKET_MAX : 64;
            if (!seen_interface || !fits || !packet || packet > largest ||
                (type == ISO && x[6] != 4))
                return 0;
            struct endpoint *e = endpoint_of(address);
            if (e && (e->type != type || e->max_packet != packet))
                return 0;
            if (!e) {
                e = f.ep + f.endpoints++;
                *e = (struct endpoint){address, type, x[6], packet, NULL, NULL, -1, 0};
            }
            if (type == ISO) {
                if (f.iso_interface != 0xff && f.iso_interface != interface)
                    return 0;
                f.iso_interface = interface;
                f.iso_alternates |= 1u << alternate;
                f.iso_packet = packet;
            }
        }
        at += length;
    }
    /* The USB interrupt writes through the ring. */
    const struct rv_pcm_ring *r = fn->iso_ring;
    return f.interfaces &&
           (f.iso_interface == 0xff || (r && r->frames && !(r->size & (r->size - 1)) &&
                                        r->size * 4 >= f.iso_packet));
}

/* The configuration descriptor at `high` speed, as `kind` (2 or 7). */
static PATCH_ARM u32 configuration(uint8_t *out, int high, u32 kind)
{
    u32 total = 9 + f.fn->descriptor_bytes;
    const uint8_t head[9] = {9, kind, total & 255, total >> 8, f.interfaces, 1, 0, 0x80, 250};
    for (u32 i = 0; i < 9; i++)
        out[i] = head[i];
    const uint8_t *d = f.fn->descriptors;
    for (u32 i = 0; i < f.fn->descriptor_bytes; i++)
        out[9 + i] = d[i];
    if (high)
        return total;
    for (u32 at = 9; at < total; at += out[at]) {
        uint8_t *x = out + at;
        if (x[1] != 5)
            continue;
        u32 type = x[3] & 3, n = x[6];
        if (type == BULK) {
            x[4] = 64;
            x[5] = 0;
        } else if (type == INTERRUPT) {
            u32 frames = n > 4 ? 1u << (n - 4) : 1;
            x[6] = frames > 255 ? 255 : frames;
        } else if (type == ISO) {
            x[6] = n > 4 ? n - 3 : 1;
        }
    }
    return total;
}

/* An ASCII string as a string descriptor. */
static PATCH_ARM u32 string(uint8_t *out, const char *text)
{
    u32 n = 0;
    while (text[n] && n < 126)
        n++;
    out[0] = 2 + 2 * n;
    out[1] = 3;
    for (u32 i = 0; i < n; i++) {
        out[2 + 2 * i] = (uint8_t)text[i];
        out[3 + 2 * i] = 0;
    }
    return out[0];
}

/* Iso OUT */

static PATCH_ARM void invalidate(const void *data, u32 bytes)
{
    for (u32 a = (u32)data & ~31u; a < (u32)data + bytes; a += 32)
        __asm__ volatile("mcr p15, 0, %0, c7, c6, 1" ::"r"(a) : "memory");
}

/* Writes the cache lines of `data` back, then drains the write buffer. */
static PATCH_ARM void clean(const void *data, u32 bytes)
{
    for (u32 a = (u32)data & ~31u; a < (u32)data + bytes; a += 32)
        __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" ::"r"(a) : "memory");
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" ::"r"(0) : "memory");
}

/* Arms the next receive buffer for frame parity `f.parity`. At high speed
 * the endpoint is served every eighth microframe and the host keeps its
 * phase, so the parity stays. At full speed it is served every frame, so
 * the parity alternates. The watchdog flips it when the host's phase is
 * the other one. */
static PATCH_ARM void arm(void)
{
    f.armed ^= 1;
    REG(DOEPDMA) = (u32)(f.rx + f.armed * RX_STRIDE) & 0x7fffffff;
    REG(DOEPTSIZ) = 1u << 19 | f.iso_packet;
    REG(DOEPCTL) |= EPENA | CNAK | f.parity;
}

static PATCH_ARM u32 other(u32 parity)
{
    return parity == SETEVEN ? SETODD : SETEVEN;
}

/* Disables endpoint 2 and waits a bounded while for the controller. */
static PATCH_ARM void disarm(void)
{
    if (!(REG(DOEPCTL) & EPENA))
        return;
    REG(DOEPCTL) |= EPDIS | SNAK;
    for (u32 i = 0; i < 1000 && (REG(DOEPCTL) & EPENA); i++)
        ;
    REG(DOEPINT) = EP_DISABLED;
}

/* A packet that finds the ring short of room is dropped whole. */
static PATCH_ARM void receive(u32 bytes)
{
    struct rv_pcm_ring *r = f.fn ? f.fn->iso_ring : NULL;
    if (!r)
        return;
    const uint32_t *frames = (const uint32_t *)(f.rx + f.armed * RX_STRIDE);
    invalidate(frames, bytes);
    u32 head = r->head, room = r->size - (head - r->tail), n = bytes / 4;
    if (n > room)
        return;
    for (u32 i = 0; i < n; i++)
        r->frames[(head + i) & (r->size - 1)] = frames[i];
    BARRIER();
    r->head = head + n;
}

/* Interrupt context, IRQs masked: takes endpoint 2's packet before Apple's
 * handler sees it. */
static PATCH_ARM void usb_interrupt(void (*apple)(void))
{
    if (f.streaming && (REG(DAINT) & 1u << (16 + 2))) {
        u32 status = REG(DOEPINT);
        REG(DOEPINT) = status;
        if (status & XFER_DONE) {
            f.packets++;
            receive(f.iso_packet - (REG(DOEPTSIZ) & 0x7ffff));
            if (!f.high_speed)
                f.parity = other(f.parity);
            arm();
        }
    }
    if (apple)
        apple();
}

/* UI task, every 100 ms of a function connection. An endpoint that lost its
 * interrupt, or that waits on the other frame parity, takes no packets:
 * after STALL_TICKS ticks without one the tick disables it and arms it for
 * the other parity. A disable the controller has yet to finish waits for
 * the next tick. */
static void function_tick(void)
{
    u32 irq = cfw_rvx_lock();
    if (f.streaming && f.rx && !(REG(DOEPINT) & XFER_DONE)) {
        if (f.packets != f.last_packets) {
            f.last_packets = f.packets;
            f.idle_ticks = 0;
        } else if (++f.idle_ticks >= STALL_TICKS) {
            disarm();
            if (!(REG(DOEPCTL) & EPENA) && !(REG(DOEPINT) & XFER_DONE)) {
                f.idle_ticks = 0;
                f.parity = other(f.parity);
                arm();
            }
        }
    }
    cfw_rvx_unlock(irq);
}

/* Transfers */

/* Ends the endpoint's first transfer. rv_usb_close may free it once the
 * queue is empty: the fields are set under the lock, and `done` runs only
 * while the function is open. */
static void finish(struct endpoint *e, int result, u32 actual)
{
    u32 irq = cfw_rvx_lock();
    struct rv_usb_transfer *t = e->head;
    void (*done)(struct rv_usb_transfer *) = NULL;
    if (t) {
        e->head = t->link;
        if (!e->head)
            e->tail = NULL;
        done = t->done;
        t->result = (int16_t)result;
        t->actual = (uint16_t)actual;
        t->busy = 0;
    }
    e->slot = -1;
    cfw_rvx_unlock(irq);
    if (!done)
        return;
    const struct rv_usb_function *fn = enter();
    if (!fn)
        return;
    done(t);
    leave();
}

/* Ends the queued transfers with RV_NOT_BOUND. While the configuration
 * lasts, one the controller still holds waits for its slot to clear:
 * deactivate's endpoint release aborts it. */
static void fail_all(void)
{
    const uint8_t *slots = (const uint8_t *)ADDR_USBEndpointSlots;
    for (u32 i = 0; i < f.endpoints; i++) {
        struct endpoint *e = f.ep + i;
        while (e->head || e->slot >= 0) {
            if (f.configured && e->slot >= 0 && e->generation == f.generation &&
                slots[e->slot * USBEndpointSlot_size + USBEndpointSlot_busy])
                break;
            finish(e, NOT_BOUND, 0);
        }
    }
}

static PATCH_ARM int worker_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    for (;;) {
        int work = 0;
        for (u32 i = 0; i < f.endpoints; i++)
            work |= f.ep[i].slot >= 0 || f.ep[i].head;
        if (work)
            NATIVE_CALL(Semaphore_WaitTimeout)(worker_work, 1);
        else
            NATIVE_CALL(Semaphore_Wait)(worker_work);
        if (!f.configured || !f.fn) {
            fail_all();
            continue;
        }
        u32 generation = f.generation;
        for (u32 i = 0; i < f.endpoints; i++) {
            struct endpoint *e = f.ep + i;
            struct rv_usb_transfer *t = e->head;
            if (!t)
                continue;
            int in = e->address & 0x80;
            if (e->slot < 0) {
                u32 slot = 0;
                if (in)
                    clean(t->data, t->bytes);
                else
                    invalidate(t->data, t->bytes);
                int result = NATIVE_CALL(USB_SubmitTransfer)(f.device, e->address, t->data,
                                                             t->bytes, &slot, 1);
                if (result < 0) {
                    finish(e, CONFLICT, 0);
                } else {
                    e->generation = generation;
                    e->slot = (int)slot;
                }
                continue;
            }
            if (e->generation != f.generation) {
                finish(e, NOT_BOUND, 0); /* a bus reset aborted it */
                continue;
            }
            const uint8_t *slots = (const uint8_t *)ADDR_USBEndpointSlots;
            if (slots[e->slot * USBEndpointSlot_size + USBEndpointSlot_busy])
                continue;
            u32 residual = 0;
            int status = NATIVE_CALL(USB_WaitTransfer)(f.device, e->slot, &residual);
            if (!in)
                invalidate(t->data, t->bytes);
            finish(e, status < 0 ? CONFLICT : OK,
                   t->bytes > residual ? t->bytes - residual : 0);
        }
    }
    return 0;
}

int rv_usb_submit(rv_extension_handle self, struct rv_usb_transfer *t)
{
    if (!self || (Pkg *)self != f.owner)
        return NOT_BOUND;
    struct endpoint *e = t ? endpoint_of(t->endpoint) : NULL;
    int out = e && !(e->address & 0x80);
    /* The controller writes whole packets: a shorter OUT buffer overruns. */
    if (!e || e->type == ISO || !t->bytes || !t->data ||
        ((u32)t->data & (out ? RV_USB_LINE - 1 : 3)) ||
        (out && ((t->bytes & (RV_USB_LINE - 1)) || t->bytes % e->max_packet)) ||
        t->bytes > RV_USB_TRANSFER_BYTES)
        return BAD_ARGUMENT;
    u32 irq = cfw_rvx_lock();
    int result = !f.configured || !worker_work ? NOT_BOUND : t->busy ? CONFLICT : OK;
    if (result == OK) {
        t->busy = 1;
        t->link = NULL;
        if (e->tail)
            e->tail->link = t;
        else
            e->head = t;
        e->tail = t;
    }
    cfw_rvx_unlock(irq);
    if (result == OK)
        NATIVE_CALL(Semaphore_Post)(worker_work);
    return result;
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
    f.high_speed = high_speed != 0;
    for (u32 i = 0; i < f.endpoints; i++) {
        struct endpoint *e = f.ep + i;
        /* The last argument at 1 turns on Apple's incomplete-iso handling
         * (USBController_ConfigureEndpoint): iso OUT takes 4 and leaves it
         * off, since the core takes those packets itself. Bulk and interrupt
         * take 0, as Apple's HID does. */
        u32 packet = e->max_packet;
        if (!high_speed && e->type == BULK)
            packet = 64;
        NATIVE_CALL(USB_ConfigureEndpoint)(f.device, e->address, e->type, packet, 1,
                                           e->type == ISO ? 4 : 0);
        NATIVE_CALL(USB_EnableEndpoint)(f.device, e->address);
    }
    for (u32 i = 0; i < RV_USB_INTERFACES; i++)
        f.alternate[i] = 0;
    f.configured = 1;
    event(RV_USB_FUNCTION_ACTIVE, f.high_speed);
    return 1;
}

static PATCH_ARM void deactivate(void *self)
{
    (void)self;
    u32 irq = cfw_rvx_lock();
    f.streaming = 0;
    f.generation++;
    cfw_rvx_unlock(irq);
    if (f.configured)
        for (u32 i = 0; i < f.endpoints; i++)
            NATIVE_CALL(USB_ReleaseEndpoint)(f.device, f.ep[i].address);
    f.configured = 0;
    if (worker_work)
        NATIVE_CALL(Semaphore_Post)(worker_work);
    event(RV_USB_FUNCTION_INACTIVE, 0);
}

/* Class writes with a data stage reach interface 0. */
static PATCH_ARM void *write_buffer(void *self, const struct rv_usb_setup *s)
{
    (void)self;
    if (!f.fn || (s->type & 0x60) != 0x20 || !s->length ||
        s->length > RV_USB_CONTROL_OUT_BYTES)
        return NULL;
    return RV_FIELD(f.device, USBDevice_ep0_buffer, void *);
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
    int mine = f.pending && count == 2;
    f.pending = 0;
    if (mine) {
        f.device = usb;
        f.active = 1;
    }
    cfw_rvx_unlock(irq);
    if (!mine)
        return rvx_next(next, (u32)usb, 0, 0, 0, 0, 0);
    interfaces[0] = (void *)&interface;
    RV_FIELD(usb, USBDevice_configuration_count, u32) = 1;
    u32 result = rvx_next(next, (u32)usb, 0, 0, 0, 0, 0);
    interfaces[0] = disk;
    RV_FIELD(usb, USBDevice_configuration_count, u32) = count;
    int was_configured = f.configured;
    irq = cfw_rvx_lock();
    f.configured = f.streaming = f.active = 0;
    void *raw = f.release_rx ? f.raw_rx : NULL;
    if (raw) {
        f.raw_rx = NULL;
        f.rx = NULL;
        f.release_rx = 0;
    }
    cfw_rvx_unlock(irq);
    if (was_configured)
        event(RV_USB_FUNCTION_INACTIVE, 0);
    if (worker_work)
        NATIVE_CALL(Semaphore_Post)(worker_work);
    if (raw)
        osos_import_free(raw);
    return result;
}

static PATCH_ARM u32 read_request(uint8_t *usb, u32 *length, const void *next)
{
    if (!f.active)
        return rvx_next(next, (u32)usb, (u32)length, 0, 0, 0, 0);
    const struct rv_usb_setup *s = (const struct rv_usb_setup *)(usb + USBDevice_setup);
    uint8_t *buf = RV_FIELD(usb, USBDevice_descriptor_buffer, uint8_t *);
    if (!buf || !f.fn)
        return 0;
    int bytes = 0;
    u32 kind = s->value >> 8, index = s->value & 255;
    int descriptor = s->type == 0x80 && s->request == 6;
    if (descriptor && (kind == 2 || kind == 7)) {
        if (index)
            return 0;
        int high = NATIVE_CALL(USBController_IsHighSpeed)();
        bytes = configuration(buf, kind == 7 ? !high : high, kind);
    } else if (descriptor && kind == 3 && index >= RV_USB_STRING_FIRST) {
        if (index >= RV_USB_STRING_FIRST + (u32)f.fn->string_count)
            return 0;
        bytes = string(buf, f.fn->strings[index - RV_USB_STRING_FIRST]);
    } else if (descriptor && (kind == 1 || kind == 3 || kind == 6)) {
        /* Apple's descriptors with the function's class, one configuration,
         * the product string and a letter on the serial. The whole string is
         * built when the host asks for its length byte only. */
        u32 apple = 255;
        if (!NATIVE_CALL(USB_HandleGetDescriptor)(usb, &apple))
            return 0;
        bytes = apple;
        if (kind == 1 || kind == 6) {
            if (f.has_iad) {
                buf[4] = 0xef;
                buf[5] = 2;
                buf[6] = 1;
            }
            buf[kind == 1 ? 17 : 8] = 1;
        } else if (index == 2 && f.fn->product) {
            bytes = string(buf, f.fn->product);
        } else if (index == 3 && f.fn->serial_suffix && bytes >= 2 && bytes <= 252) {
            buf[bytes++] = (uint8_t)f.fn->serial_suffix;
            buf[bytes++] = 0;
            buf[0] = bytes;
        }
    } else if (s->request == 0 && s->type >= 0x80 && s->type <= 0x82) {
        buf[0] = buf[1] = 0;
        bytes = 2;
    } else if (s->type == 0x80 && s->request == 8) {
        buf[0] = f.configured;
        bytes = 1;
    } else if (s->type == 0x81 && s->request == 10) {
        if (!f.configured || s->index >= f.interfaces)
            return 0;
        buf[0] = f.alternate[s->index];
        bytes = 1;
    } else if (f.configured && (s->type & 0x7f) != 0) {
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
    f.alternate[number] = alternate;
    if (number == f.iso_interface) {
        int on = f.iso_alternates >> alternate & 1;
        if (on && !f.streaming && f.fn && f.rx && !f.release_rx) {
            invalidate(f.rx, 2 * RX_STRIDE);
            f.last_packets = f.packets;
            f.idle_ticks = 0;
            f.parity = SETEVEN;
            f.streaming = 1;
            arm();
        } else if (!on && f.streaming) {
            f.streaming = 0;
            disarm();
        }
    }
    cfw_rvx_unlock(irq);
    event(RV_USB_FUNCTION_ALTERNATE, number | alternate << 8);
}

/* Requests without a data stage. SET_INTERFACE stays here and the other
 * standard interface requests stall. Apple's own vendor command (0x40, the
 * charge level) and the standard device and endpoint requests go to Apple,
 * the class and vendor requests to `control`. */
static PATCH_ARM u32 no_data(uint8_t *usb, const void *next)
{
    const struct rv_usb_setup *s = (const struct rv_usb_setup *)(usb + USBDevice_setup);
    u32 recipient = s->type & 0x1f, kind = s->type & 0x60;
    if (!f.active || (kind == 0 && recipient != 1) ||
        (s->type == 0x40 && s->request == 0x40))
        return rvx_next(next, (u32)usb, 0, 0, 0, 0, 0);
    if (!f.configured || !f.fn)
        return 0;
    if (kind == 0) {
        if (s->request != 11 || s->index >= f.interfaces ||
            s->value > f.max_alternate[s->index])
            return 0;
        set_interface(s->index, s->value);
        return 1;
    }
    return control(s, NULL) >= 0;
}

static const struct rvx_hook hooks[] = {
    {RV_CORE_SITE_USB_RunDeviceLoop_call, (u32)run, 0, RV_HOOK_MODE_FILTER, 0},
    {RV_SITE_USB_DispatchControlRead_call, (u32)read_request, 0, RV_HOOK_MODE_FILTER, 0},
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
    f.pending = 0;
    f.streaming = 0;
    int active = f.active;
    void *raw = NULL;
    if (active) {
        disarm();
        f.release_rx = 1;
    } else {
        raw = f.raw_rx;
        f.raw_rx = NULL;
        f.rx = NULL;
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
    if (!f.fn)
        return NOT_FOUND;
    if (f.active || f.pending)
        return CONFLICT;
    if (!worker_work && !(worker_work = NATIVE_CALL(Semaphore_Create)()))
        return NO_MEMORY;
    if (!worker_task &&
        !(worker_task = NATIVE_CALL(Process_SpawnLevel)("RVXUSB", worker_main, WORKER_STACK,
                                                        WORKER_LEVEL)))
        return NO_MEMORY;
    fill_methods();
    while (bound < sizeof hooks / sizeof hooks[0]) {
        if (rvx_bind_core(hooks + bound) != OK) {
            function_disconnect(0);
            return CONFLICT;
        }
        ++bound;
    }
    if (f.iso_interface != 0xff) {
        /* No loop runs: buffers a loop left behind may suit another packet
         * size. */
        f.release_rx = 0;
        if (f.raw_rx)
            osos_import_free(f.raw_rx);
        f.raw_rx = osos_import_alloc(2 * RX_STRIDE + 32);
        int result = f.raw_rx ? rvx_irq_attach(USB_Interrupt, usb_interrupt) : NO_MEMORY;
        if (result != OK) {
            function_disconnect(0);
            return result;
        }
        f.rx = (uint8_t *)(((u32)f.raw_rx + 31) & ~31u);
    }
    f.pending = 1;
    if (rvx_usb_restart_local())
        return OK;
    function_disconnect(0);
    return CONFLICT;
}

static int function_connected(void)
{
    return f.active || f.pending;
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
    if (f.owner)
        return f.owner == p ? CONFLICT : ALREADY_BOUND;
    if (function_connected())
        return CONFLICT;
    if (!parse(fn))
        return BAD_ARGUMENT;
    f.arg = arg;
    f.owner = p;
    f.fn = fn;
    return OK;
}

void rv_usb_close(rv_extension_handle self)
{
    if (!self || (Pkg *)self != f.owner)
        return;
    rvx_usb_function_ended();
    u32 irq = cfw_rvx_lock();
    f.fn = NULL;
    cfw_rvx_unlock(irq);
    while (f.callers)
        NATIVE_CALL(Scheduler_YieldOrDelay)(1);
    /* The worker ends the queued transfers without `done`. */
    if (worker_work) {
        int queued = 1;
        while (queued) {
            NATIVE_CALL(Semaphore_Post)(worker_work);
            NATIVE_CALL(Scheduler_YieldOrDelay)(1);
            queued = 0;
            for (u32 i = 0; i < f.endpoints; i++)
                queued |= f.ep[i].head != NULL || f.ep[i].slot >= 0;
        }
    }
    f.owner = NULL;
    f.arg = NULL;
}

/* Closes the function when `m` holds it, its callbacks or its argument. */
static void function_forget(Pkg *p, const struct rvx_module *m)
{
    const struct rv_usb_function *fn = f.fn;
    if (f.owner != p || !fn)
        return;
    const void *refs[] = {fn, (const void *)fn->control, (const void *)fn->event, f.arg,
                          fn->iso_ring};
    int inside = m == p->modules;
    for (u32 i = 0; i < 5; i++)
        inside |= refs[i] && (uintptr_t)refs[i] - (uintptr_t)m->image < m->size;
    if (inside)
        rv_usb_close((rv_extension_handle)p);
}

static int idle(void)
{
    return !f.owner && !worker_task && !worker_work && !bound && !f.raw_rx;
}

static const struct rvx_usb_function_calls calls = {function_connect, function_connected,
                                                    function_disconnect, function_tick};

const struct rvx_library rvx_library __attribute__((used, section(".rvx.overlay"))) = {
    RVX_LIBRARY_MAGIC, rvx_library_exports, function_forget, idle, &calls};
