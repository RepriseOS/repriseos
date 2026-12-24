/* SPDX-License-Identifier: GPL-3.0-only */
#include "internal.h"
#include "osos.h"
#include "patch.h"
#include "../../rvx-sdk/osos-2.0.5.h"
#include "../../rvx-sdk/rv_api.h"
#include "../../rvx-sdk/rv_accessory.h"
#include "../../rvx-sdk/rv_sites.h"
#include "core_sites.h"

/* Apple's data by address: the runtime links without the symbols' linker script. */
#define USB_DEVICE_STATE ((uint8_t *)ADDR_USBDeviceState)
#define DIGITAL_AUDIO ((uint8_t *)ADDR_IAPDigitalAudioState)
#define USB_AUDIO ((uint8_t *)ADDR_USBAudioState)
#define DEBUG_OPTIONS ((const uint8_t *)ADDR_DebugOptions)

/* The accessory session (rv_accessory.h). Apple's HID interface carries iAP
 * reports for iAP1 and iAP2 alike: report id, link control, payload. While a
 * session is open, filters on Apple's HID and descriptor code hand claimed
 * messages to the extension and leave the rest to Apple's iAP. Sends run on
 * the accessory task through USBHID_SendFramedBytes, which frames each report
 * and waits for it like Apple's own sender. USB_DeactivateConfiguration
 * releases endpoint 0x83 before the HID deactivate method runs, which ends a
 * send that waits.
 *
 * The session's storage comes from the heap at the first open. It stays for
 * the boot. Filters on the USB task and sends on the accessory task find it
 * valid at any time. Close marks it closed. */
enum {
    RX_SLOTS = 4,
    RX_BYTES = RV_ACCESSORY_MESSAGE_BYTES,
    TX_SLOTS = 4,
    TX_BYTES = 1024,
    EVENTS = 8,
    ACCESSORY_STACK = 0x1000,
    /* The core reader's level, above the UI task. */
    ACCESSORY_LEVEL = 1,
    /* How long the host sees the disconnect of a restart. */
    RESTART_MS = 500,
    CLAIM_BYTES = 8,
    HID_INTERFACE = 3,
    /* The USB role manager's role of the USB device task. */
    USB_ROLE = 1,
    LINK_WHOLE = 0,
    LINK_LAST = 1,
    LINK_FIRST = 2,
    /* USBHID_ReceiveReport's answer that holds the SET_REPORT status stage. */
    REPORT_PAUSE = -5,
    SET_REPORT = 9,
    GET_DESCRIPTOR = 6,
    DESCRIPTOR_DEVICE = 1,
    DESCRIPTOR_STRING = 3,
    DESCRIPTOR_BOS = 0x0f,
    VENDOR_IN = 0xc0,
    IPHONE_PRODUCT = 0x12a8,
    IPHONE_RELEASE = 0x0701,
    /* The 32000, 44100 and 48000 bits of IAPDigitalAudioState_supported_rates.
     * The stock digital audio needs all three. For a track at another rate it
     * picks the multiple among them, and the player resamples to it. */
    AUDIO_RATES = 0x1c0,
    FLAGS = RV_ACCESSORY_CLAIM_TX | RV_ACCESSORY_USB_210 | RV_ACCESSORY_ACCESSORY_ONLY,
};

enum { MESSAGE_FREE, MESSAGE_FILLING, MESSAGE_READY, MESSAGE_DELIVERING };

/* `connection` is the session's connection number when the first report
 * arrived. A message or send of an earlier connection never reaches the
 * accessory. */
struct message {
    volatile uint8_t state;
    uint8_t overflow, connection;
    uint16_t bytes;
    uint8_t data[RX_BYTES];
};

struct send {
    u32 token;
    u32 bytes;
    uint8_t connection;
    uint8_t data[TX_BYTES];
};

/* The USB task fills rx and events, the accessory task empties them. Slot
 * states, the counters, paused and the tx queue change under cfw_rvx_lock. */
struct rv_accessory {
    Pkg *pkg;
    struct rv_accessory_config config;
    struct rv_accessory_callbacks callbacks;
    void *arg;
    void *volatile hid;
    volatile uint8_t open, active, high_speed, audio, restarting, paused, calling, busy;
    volatile uint8_t claim_tx;
    uint8_t ticking; /* the accessory task delivered ACTIVE and no INACTIVE since */
    uint8_t filling; /* the message a claimed report sequence fills; RX_SLOTS for none */
    uint8_t discarding; /* continuation reports of a dropped claimed message follow */
    u32 deactivations; /* HID deactivations, counted for open */
    uint8_t connection; /* counts ACTIVE events */
    uint16_t report_bytes;
    uint8_t rx_next, rx_take;
    u32 received, dropped, sent, failed, passed;
    u32 tick_ms; /* clock_ms at the last tick */
    struct message rx[RX_SLOTS];
    uint8_t events[EVENTS][2];
    volatile uint8_t event_head, event_tail;
    struct send tx[TX_SLOTS];
    volatile uint8_t tx_head, tx_count, sending;
};

static struct rv_accessory *store;
static void *accessory_work, *accessory_task, *accessory_thread;
static u32 clock_us, clock_ms, clock_rest_us; /* the accessory task's clock */

/* Milliseconds from the microsecond clock, which wraps after 71 minutes:
 * the accessory task adds the time since its last read. */
static u32 accessory_ms(void)
{
    u32 us = NATIVE_CALL(Clock_GetMicroseconds)();
    clock_rest_us += us - clock_us;
    clock_us = us;
    clock_ms += clock_rest_us / 1000u;
    clock_rest_us %= 1000u;
    return clock_ms;
}

static void copy(void *to, const void *from, u32 bytes)
{
    for (u32 i = 0; i < bytes; i++)
        ((uint8_t *)to)[i] = ((const uint8_t *)from)[i];
}

static void zero(void *to, u32 bytes)
{
    for (u32 i = 0; i < bytes; i++)
        ((uint8_t *)to)[i] = 0;
}

static void *device(void)
{
    return RV_FIELD(USB_DEVICE_STATE, USBDeviceState_device, void *);
}

static void *device_hid(void)
{
    void *usb = device();
    return usb ? RV_FIELD(usb, USBDevice_interfaces + 4 * HID_INTERFACE, void *) : NULL;
}

static void wake(void)
{
    if (accessory_work)
        NATIVE_CALL(Semaphore_Post)(accessory_work);
}

static struct rv_accessory *open_session(void)
{
    struct rv_accessory *s = store;
    return s && s->open ? s : NULL;
}

static int owns(const Pkg *p, const struct rv_accessory *s)
{
    return s && s == store && s->open && s->pkg == p;
}

static void post_event(struct rv_accessory *s, u32 event, u32 value)
{
    u32 irq = cfw_rvx_lock();
    uint8_t head = s->event_head;
    if ((uint8_t)(head - s->event_tail) < EVENTS) {
        s->events[head % EVENTS][0] = (uint8_t)event;
        s->events[head % EVENTS][1] = (uint8_t)value;
        s->event_head = head + 1;
    }
    cfw_rvx_unlock(irq);
    wake();
}

/* A new connection. Messages waiting from an earlier one stay in the ring,
 * and the accessory task drops them by their connection number. With
 * `deactivations` other than the count open saw, the interface went down
 * meanwhile and the connection does not start. */
static void mark_active(struct rv_accessory *s, void *hid, u32 deactivations)
{
    void *map = (uint8_t *)hid + USBHID_report_map;
    uint16_t bytes = (uint16_t)NATIVE_CALL(USBReportMap_GetLargestReport)(map, 1);
    u32 irq = cfw_rvx_lock();
    int start = s->deactivations == deactivations && RV_FIELD(hid, USBHID_active, uint8_t);
    if (start) {
        s->report_bytes = bytes;
        s->high_speed = RV_FIELD(map, USBReportMap_high_speed, uint8_t) != 0;
        s->filling = RX_SLOTS;
        s->discarding = 0;
        s->paused = 0;
        s->hid = hid;
        s->connection++;
        s->active = 1;
    }
    cfw_rvx_unlock(irq);
    if (start)
        post_event(s, RV_ACCESSORY_ACTIVE, s->high_speed);
}

static PATCH_ARM u32 on_activate(void *hid, u32 high_speed, const void *next)
{
    u32 result = rvx_next(next, (u32)hid, high_speed, 0, 0, 0, 0);
    struct rv_accessory *s = open_session();
    if (s && result)
        mark_active(s, hid, s->deactivations);
    return result;
}

static void set_hid_paused(void *hid, uint8_t paused);

static void clear_hid_paused(void *hid)
{
    set_hid_paused(hid, 0);
}

static PATCH_ARM u32 on_deactivate(void *hid, const void *next)
{
    struct rv_accessory *s = store;
    u32 irq = cfw_rvx_lock();
    if (s)
        s->deactivations++;
    int ours = s && s->hid == hid && s->active;
    if (ours) {
        s->active = 0;
        s->paused = 0;
        if (s->filling < RX_SLOTS)
            s->rx[s->filling].state = MESSAGE_FREE;
        s->filling = RX_SLOTS;
    }
    cfw_rvx_unlock(irq);
    u32 result = rvx_next(next, (u32)hid, 0, 0, 0, 0, 0);
    if (ours) {
        clear_hid_paused(hid);
        if (s->open)
            post_event(s, RV_ACCESSORY_INACTIVE, 0);
    }
    return result;
}

static int matches(const struct rv_accessory_claim *c, const uint8_t *payload, u32 bytes)
{
    if (!c->length || bytes < c->length)
        return 0;
    for (u32 i = 0; i < c->length; i++)
        if ((payload[i] & c->mask[i]) != c->prefix[i])
            return 0;
    return 1;
}

static int claims(const struct rv_accessory *s, const uint8_t *payload, u32 bytes)
{
    for (u32 i = 0; i < RV_ACCESSORY_CLAIMS; i++)
        if (matches(s->config.claims + i, payload, bytes))
            return 1;
    return 0;
}

static void set_hid_paused(void *hid, uint8_t paused)
{
    void *lock = (uint8_t *)hid + USBHID_receive_lock;
    NATIVE_CALL(Lock_Acquire)(lock);
    RV_FIELD(hid, USBHID_receive_paused, uint8_t) = paused;
    NATIVE_CALL(Lock_Release)(lock);
}

/* USB task, after a message became ready. When the next slot is taken, the
 * SET_REPORT's status stage waits. Apple's flag goes up first, so a drain that
 * frees the slot meanwhile finds it set when it calls USBHID_ResumeReceive. */
static u32 finish_report(struct rv_accessory *s, void *hid)
{
    set_hid_paused(hid, 1);
    u32 irq = cfw_rvx_lock();
    int wait = s->rx[s->rx_next].state != MESSAGE_FREE;
    if (wait)
        s->paused = 1;
    cfw_rvx_unlock(irq);
    if (wait)
        return (u32)REPORT_PAUSE;
    set_hid_paused(hid, 0);
    return 0;
}

/* USB task. Claimed reports fill the session's messages. */
static PATCH_ARM u32 on_control_write(void *hid, const uint8_t *setup, u32 length,
                                      const void *next)
{
    struct rv_accessory *s = open_session();
    const uint8_t *report = RV_FIELD(hid, USBHID_out_buffer, const uint8_t *);
    if (!s || !s->active || s->hid != hid || setup[1] != SET_REPORT || length < 2 ||
        !report)
        return rvx_next(next, (u32)hid, (u32)setup, length, 0, 0, 0);
    uint8_t link = report[1];
    const uint8_t *payload = report + 2;
    u32 bytes = length - 2;
    struct message *m;
    if (link == LINK_WHOLE || link == LINK_FIRST) {
        u32 irq = cfw_rvx_lock();
        if (s->filling < RX_SLOTS)
            s->rx[s->filling].state = MESSAGE_FREE;
        s->filling = RX_SLOTS;
        s->discarding = 0;
        cfw_rvx_unlock(irq);
        if (!claims(s, payload, bytes)) {
            irq = cfw_rvx_lock();
            s->passed++;
            cfw_rvx_unlock(irq);
            return rvx_next(next, (u32)hid, (u32)setup, length, 0, 0, 0);
        }
        irq = cfw_rvx_lock();
        m = s->rx + s->rx_next;
        int taken = m->state != MESSAGE_FREE;
        if (taken) {
            s->dropped++;
            s->discarding = link == LINK_FIRST;
        } else {
            m->bytes = 0;
            m->overflow = 0;
            m->connection = s->connection;
            m->state = MESSAGE_FILLING;
            s->filling = s->rx_next;
        }
        cfw_rvx_unlock(irq);
        /* A message from an earlier connection can hold the slot here. The
         * link protocol sends the dropped message again. */
        if (taken)
            return 0;
    } else if (s->filling >= RX_SLOTS) {
        if (!s->discarding)
            return rvx_next(next, (u32)hid, (u32)setup, length, 0, 0, 0);
        if (link == LINK_LAST)
            s->discarding = 0;
        return 0;
    }
    m = s->rx + s->filling;
    int last = link == LINK_WHOLE || link == LINK_LAST;
    if (m->bytes + bytes <= RX_BYTES) {
        copy(m->data + m->bytes, payload, bytes);
        m->bytes += bytes;
    } else if (last) {
        /* A report is padded to its size; the message's own length ends it.
         * The bytes past RX_BYTES are cut. */
        copy(m->data + m->bytes, payload, RX_BYTES - m->bytes);
        m->bytes = RX_BYTES;
    } else {
        m->overflow = 1;
    }
    if (!last)
        return 0;
    u32 irq = cfw_rvx_lock();
    s->filling = RX_SLOTS;
    int ready = !m->overflow && m->state == MESSAGE_FILLING;
    if (ready) {
        m->state = MESSAGE_READY;
        s->rx_next = (s->rx_next + 1) % RX_SLOTS;
    } else {
        m->state = MESSAGE_FREE;
        s->dropped++;
    }
    cfw_rvx_unlock(irq);
    if (!ready)
        return 0;
    wake();
    return finish_report(s, hid);
}

/* Apple's iAP sends, through either vtable. The transport vtable hands
 * USBHID_transport as `hid`. */
static PATCH_ARM u32 on_send(void *hid, const uint8_t *data, u32 bytes, u32 mode,
                             const void *next)
{
    struct rv_accessory *s = open_session();
    if (s && s->claim_tx)
        return 0;
    return rvx_next(next, (u32)hid, (u32)data, bytes, mode, 0, 0);
}

static void put16(uint8_t *at, u32 value)
{
    at[0] = (uint8_t)value;
    at[1] = (uint8_t)(value >> 8);
}

/* The BOS descriptor and its USB 2.0 extension capability, LPM off. */
static const uint8_t bos[] = {5, DESCRIPTOR_BOS, 12, 0, 1, 7, 0x10, 2, 0, 0, 0, 0};
static const char iphone[] = "iPhone";

static PATCH_ARM void *on_standard_read(void *usb, u32 *inout_length, const void *next)
{
    void *answer = (void *)rvx_next(next, (u32)usb, (u32)inout_length, 0, 0, 0, 0);
    struct rv_accessory *s = open_session();
    if (!s || RV_FIELD(usb, USBDevice_request, uint8_t) != GET_DESCRIPTOR)
        return answer;
    u32 value = RV_FIELD(usb, USBDevice_value, uint16_t);
    u32 wanted = RV_FIELD(usb, USBDevice_length, uint16_t);
    uint8_t *buffer = RV_FIELD(usb, USBDevice_descriptor_buffer, uint8_t *);
    int iphone_identity = s->config.identity == RV_ACCESSORY_IDENTITY_IPHONE;
    switch (value >> 8) {
    case DESCRIPTOR_DEVICE:
        if (answer && (s->config.flags & RV_ACCESSORY_USB_210) && *inout_length >= 4)
            put16((uint8_t *)answer + 2, 0x0210);
        if (answer && iphone_identity && *inout_length >= 14) {
            put16((uint8_t *)answer + 10, IPHONE_PRODUCT);
            put16((uint8_t *)answer + 12, IPHONE_RELEASE);
        }
        return answer;
    case DESCRIPTOR_BOS:
        if (!(s->config.flags & RV_ACCESSORY_USB_210) || !buffer)
            return answer;
        copy(buffer, bos, sizeof bos);
        *inout_length = wanted < sizeof bos ? wanted : sizeof bos;
        return buffer;
    case DESCRIPTOR_STRING:
        if ((value & 0xff) != 2 || !iphone_identity || !buffer)
            return answer;
        buffer[0] = 2 + 2 * (sizeof iphone - 1);
        buffer[1] = DESCRIPTOR_STRING;
        for (u32 i = 0; i + 1 < sizeof iphone; i++)
            put16(buffer + 2 + 2 * i, (uint8_t)iphone[i]);
        *inout_length = wanted < buffer[0] ? wanted : buffer[0];
        return buffer;
    }
    return answer;
}

static PATCH_ARM void *on_vendor_read(void *usb, u32 *inout_length, const void *next)
{
    struct rv_accessory *s = open_session();
    if (s && RV_FIELD(usb, USBDevice_request_type, uint8_t) == VENDOR_IN) {
        uint8_t request = RV_FIELD(usb, USBDevice_request, uint8_t);
        uint8_t *buffer = RV_FIELD(usb, USBDevice_ep0_buffer, uint8_t *);
        u32 wanted = RV_FIELD(usb, USBDevice_length, uint16_t);
        for (u32 i = 0; buffer && i < s->config.vendor_count; i++) {
            const struct rv_accessory_vendor_reply *r = s->config.vendor + i;
            if (r->request != request)
                continue;
            copy(buffer, r->data, r->length);
            *inout_length = wanted < r->length ? wanted : r->length;
            return buffer;
        }
    }
    return (void *)rvx_next(next, (u32)usb, (u32)inout_length, 0, 0, 0, 0);
}

/* USB_SelectConfigurationOrder offers one configuration, with the audio and
 * HID interfaces, for a nonzero mode. A set DebugOptions_usb_swap_configs
 * turns mode 0 into 1 and others into 0 first. */
static PATCH_ARM u32 on_configuration_order(void *usb, u32 mode, const void *next)
{
    struct rv_accessory *s = open_session();
    if (s && (s->config.flags & RV_ACCESSORY_ACCESSORY_ONLY))
        mode = DEBUG_OPTIONS[DebugOptions_usb_swap_configs] ? 0 : 1;
    return rvx_next(next, (u32)usb, mode, 0, 0, 0, 0);
}

static const struct rvx_hook hooks[] = {
    {RV_CORE_SITE_USBHID_Activate_slot, (u32)on_activate, 0, RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_USBHID_Deactivate_slot, (u32)on_deactivate, 0, RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_USBHID_HandleControlWrite_slot, (u32)on_control_write, 0, RV_HOOK_MODE_FILTER,
     0},
    {RV_CORE_SITE_USBHID_SendFramedBytes_slot, (u32)on_send, 0, RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_USBHIDTransport_SendFramedBytes_slot, (u32)on_send, 0, RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_USB_HandleStandardDeviceRead_call, (u32)on_standard_read, 0, RV_HOOK_MODE_FILTER,
     0},
    {RV_CORE_SITE_USB_SelectConfigurationOrder_call, (u32)on_configuration_order, 0,
     RV_HOOK_MODE_FILTER, 0},
    {RV_SITE_USB_HandleVendorDeviceRead_call, (u32)on_vendor_read, 0, RV_HOOK_MODE_FILTER, 0},
};

enum { HOOKS = sizeof hooks / sizeof hooks[0] };

/* Runs one callback of an open session on the accessory task. Close waits
 * while `calling` is set. A crash in the callback is found by its address:
 * the running marker belongs to the UI task. */
static void call(struct rv_accessory *s, void (*fn)(struct rv_accessory *, const void *),
                 const void *arg)
{
    u32 irq = cfw_rvx_lock();
    int open = s->open;
    if (open)
        s->calling = 1;
    cfw_rvx_unlock(irq);
    if (!open)
        return;
    fn(s, arg);
    s->calling = 0;
}

static void deliver_event(struct rv_accessory *s, const void *arg)
{
    const uint8_t *e = arg;
    if (s->callbacks.event)
        s->callbacks.event(s->arg, (enum rv_accessory_event)e[0], e[1]);
}

static void deliver_message(struct rv_accessory *s, const void *arg)
{
    const struct message *m = arg;
    if (s->callbacks.received)
        s->callbacks.received(s->arg, m->data, m->bytes);
}

struct sent {
    u32 token;
    int result;
};

static void deliver_sent(struct rv_accessory *s, const void *arg)
{
    const struct sent *d = arg;
    if (s->callbacks.sent)
        s->callbacks.sent(s->arg, d->token, d->result);
}

static void deliver_tick(struct rv_accessory *s, const void *arg)
{
    if (s->callbacks.tick)
        s->callbacks.tick(s->arg, *(const u32 *)arg);
}

static void drain(struct rv_accessory *s)
{
    while (s->event_tail != s->event_head) {
        uint8_t e[2] = {s->events[s->event_tail % EVENTS][0],
                        s->events[s->event_tail % EVENTS][1]};
        s->event_tail++;
        /* Ticks follow the events the extension saw. */
        s->ticking = e[0] == RV_ACCESSORY_ACTIVE;
        if (s->ticking)
            s->tick_ms = accessory_ms();
        call(s, deliver_event, e);
    }
    for (;;) {
        u32 irq = cfw_rvx_lock();
        struct message *m = s->rx + s->rx_take;
        int ready = m->state == MESSAGE_READY;
        int current = ready && s->active && m->connection == s->connection;
        if (ready)
            m->state = MESSAGE_DELIVERING;
        cfw_rvx_unlock(irq);
        if (!ready)
            return;
        if (current)
            call(s, deliver_message, m);
        irq = cfw_rvx_lock();
        if (current)
            s->received++;
        else
            s->dropped++;
        m->state = MESSAGE_FREE;
        s->rx_take = (s->rx_take + 1) % RX_SLOTS;
        int resume = s->paused && s->active;
        s->paused = 0;
        void *hid = s->hid;
        cfw_rvx_unlock(irq);
        if (resume && hid)
            NATIVE_CALL(USBHID_ResumeReceive)(hid, 1);
    }
}

/* One send. USBHID_SendFramedBytes returns at least `bytes` when every report
 * went out: the count includes the last report's padding. */
static void send_one(struct rv_accessory *s)
{
    u32 irq = cfw_rvx_lock();
    struct send *t = s->tx_count ? s->tx + s->tx_head : NULL;
    if (t)
        s->sending = 1;
    void *hid = s->hid;
    int live = t && s->open && s->active && hid && t->connection == s->connection;
    cfw_rvx_unlock(irq);
    if (!t)
        return;
    u32 sent = live ? NATIVE_CALL(USBHID_SendFramedBytes)(hid, t->data, t->bytes, 0) : 0;
    struct sent d = {t->token, sent >= t->bytes ? RV_OK : RV_NOT_BOUND};
    irq = cfw_rvx_lock();
    s->tx_head = (s->tx_head + 1) % TX_SLOTS;
    s->tx_count--;
    s->sending = 0;
    if (d.result == RV_OK)
        s->sent++;
    else
        s->failed++;
    int more = s->tx_count != 0;
    cfw_rvx_unlock(irq);
    call(s, deliver_sent, &d);
    /* A send fails at once while the USB task has yet to stop the interface.
     * The task sleeps a tick, so an extension that sends again from `sent`
     * leaves the USB task its time. */
    if (d.result != RV_OK)
        NATIVE_CALL(Scheduler_YieldOrDelay)(1);
    if (more)
        wake();
}

static PATCH_ARM int accessory_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    accessory_thread = NATIVE_CALL(Thread_GetCurrentPthread)();
    clock_us = NATIVE_CALL(Clock_GetMicroseconds)();
    for (;;) {
        struct rv_accessory *s = store;
        /* The wait ends at the next tick; the clock decides whether it is due. */
        if (s && s->open && s->ticking && s->callbacks.tick) {
            u32 since = accessory_ms() - s->tick_ms;
            u32 left = since < RV_ACCESSORY_TICK_MS ? RV_ACCESSORY_TICK_MS - since : 1;
            NATIVE_CALL(Semaphore_WaitTimeout)(accessory_work, left);
        } else {
            NATIVE_CALL(Semaphore_Wait)(accessory_work);
        }
        s = store;
        if (!s)
            continue;
        s->busy = 1;
        drain(s);
        send_one(s);
        u32 ms = accessory_ms();
        if (s->ticking && ms - s->tick_ms >= RV_ACCESSORY_TICK_MS) {
            /* Steps of one period; a task held up longer starts again from now. */
            s->tick_ms += RV_ACCESSORY_TICK_MS;
            if (ms - s->tick_ms >= RV_ACCESSORY_TICK_MS)
                s->tick_ms = ms;
            call(s, deliver_tick, &ms);
        }
        s->busy = 0;
    }
    return 0;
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
 * when the cable goes. */
static int usb_role(void)
{
    void *manager = *(void *const *)ADDR_USBRoleManager_instance;
    return manager && RV_FIELD(manager, USBRoleManager_role, uint8_t) == USB_ROLE;
}

/* The USB role and a valid session on the controller. */
static int cable_in(void)
{
    void *usb = device();
    return usb && usb_role() &&
           NATIVE_CALL(USBController_IsSessionValid)(RV_FIELD(usb, USBDevice_controller, void *));
}

static PATCH_ARM u32 restart_event(void *self, const uint8_t *event);
static const void *const restart_vtable[EventRecipient_event_method / 4 + 1] = {
    [EventRecipient_event_method / 4] = restart_event};

static struct {
    const void *vtable;
} restart_recipient = {restart_vtable};

static u32 restart_timer[EventTimer_bytes / 4];
static uint8_t restart_timer_ready, restart_pending;

/* UI task: the second half of a restart, RESTART_MS after the stop. A cable
 * pulled meanwhile left the USB role, and the next plug starts the task. */
static PATCH_ARM u32 restart_event(void *self, const uint8_t *event)
{
    (void)self;
    if (!event || RV_FIELD(event, Event_kind, u32) != Event_Timer)
        return 0;
    restart_pending = 0;
    void *task = device_task();
    if (task && usb_role())
        NATIVE_CALL(USBDeviceTask_Start)(task);
    if (store)
        store->restarting = 0;
    return 1;
}

/* Restarts a connection a car holds, or one no host has configured, so the
 * host reads the descriptors again. A computer that selected the disk
 * configuration keeps its connection. UI task. */
static int restart(struct rv_accessory *s)
{
    void *usb = device(), *task = device_task(), *hid = device_hid();
    if (!task || restart_pending || !cable_in())
        return 0;
    int hid_active = hid && RV_FIELD(hid, USBHID_active, uint8_t);
    if (RV_FIELD(usb, USBDevice_configuration, u32) && !hid_active)
        return 0;
    if (!restart_timer_ready) {
        NATIVE_CALL(UI_InitializeEventTimer)(&restart_recipient, restart_timer, RESTART_MS,
                                             NULL);
        NATIVE_CALL(Timer_SetPeriod)(restart_timer, RESTART_MS);
        restart_timer_ready = 1;
    }
    restart_pending = 1;
    s->restarting = 1;
    NATIVE_CALL(USBDeviceTask_RequestStop)(task);
    NATIVE_CALL(Timer_Start)(restart_timer);
    return 1;
}

static int changes_descriptors(const struct rv_accessory_config *c)
{
    return c->identity != RV_ACCESSORY_IDENTITY_IPOD ||
           (c->flags & (RV_ACCESSORY_USB_210 | RV_ACCESSORY_ACCESSORY_ONLY));
}

u32 rvx_accessory_capabilities(void)
{
    return RV_ACCESSORY_HAS_USB_HID | RV_ACCESSORY_HAS_IDENTITY | RV_ACCESSORY_HAS_USB_210 |
           RV_ACCESSORY_HAS_ACCESSORY_ONLY | RV_ACCESSORY_HAS_VENDOR_READS |
           RV_ACCESSORY_HAS_DIGITAL_AUDIO;
}

/* A module may open the session from its entry: a failed load releases it
 * through rvx_accessory_forget. */
static int in_text(const Pkg *p, const void *fn)
{
    for (u32 i = 0; i < p->manifest->modules; i++) {
        const struct rvx_module *m = p->modules + i;
        if (m->image && (uintptr_t)fn - (uintptr_t)m->image < m->text)
            return 1;
    }
    return 0;
}

/* The config, callbacks and status layouts of API 2.33. */
static int current(const Pkg *p)
{
    return p && p->manifest->minimum_api >= ((RVX_API_MAJOR << 16) | 33);
}

static int valid(const Pkg *p, const struct rv_accessory_config *c,
                 const struct rv_accessory_callbacks *cb)
{
    int used = 0;
    for (u32 i = 0; i < RV_ACCESSORY_CLAIMS; i++) {
        if (c->claims[i].length > CLAIM_BYTES)
            return 0;
        for (u32 n = 0; n < c->claims[i].length; n++)
            if (c->claims[i].prefix[n] & ~c->claims[i].mask[n])
                return 0;
        used |= c->claims[i].length != 0;
    }
    if (!used || c->vendor_count > 4)
        return 0;
    for (u32 i = 0; i < c->vendor_count; i++)
        if (c->vendor[i].length > sizeof c->vendor[i].data)
            return 0;
    const void *fns[] = {(const void *)cb->event, (const void *)cb->received,
                         (const void *)cb->sent, (const void *)cb->tick};
    for (u32 i = 0; i < 4; i++)
        if (fns[i] && !in_text(p, fns[i]))
            return 0;
    return 1;
}

static void unbind(u32 count)
{
    for (u32 i = 0; i < count; i++)
        rvx_unbind_core(hooks + i);
}

int rvx_accessory_open(Pkg *p, const struct rv_accessory_config *config,
                       const struct rv_accessory_callbacks *callbacks, void *arg,
                       struct rv_accessory **out)
{
    if (!out)
        return BAD_ARGUMENT;
    *out = NULL;
    if (!current(p))
        return RV_UNSUPPORTED;
    if (!config || !callbacks || config->struct_size < sizeof *config)
        return BAD_ARGUMENT;
    if (config->transport != RV_ACCESSORY_USB_HID || (config->flags & ~FLAGS) ||
        config->identity > RV_ACCESSORY_IDENTITY_IPHONE)
        return RV_UNSUPPORTED;
    if (!valid(p, config, callbacks))
        return BAD_ARGUMENT;
    if (store && store->open)
        return store->pkg == p ? CONFLICT : ALREADY_BOUND;
    if (store && (store->sending || store->busy || store->calling))
        return CONFLICT;
    if (!accessory_work && !(accessory_work = NATIVE_CALL(Semaphore_Create)()))
        return NO_MEMORY;
    if (!accessory_task &&
        !(accessory_task = NATIVE_CALL(Process_SpawnLevel)("RVXAccessory", accessory_main,
                                                           ACCESSORY_STACK, ACCESSORY_LEVEL)))
        return NO_MEMORY;
    if (!store) {
        store = osos_import_alloc(sizeof *store);
        if (!store)
            return NO_MEMORY;
        rvx_count_alloc(NULL, sizeof *store);
        zero(store, sizeof *store);
    }
    /* Nothing is bound and the accessory task is idle: the bookkeeping resets
     * outside the lock. The buffers keep their bytes. */
    struct rv_accessory *s = store;
    s->pkg = p;
    copy(&s->config, config, sizeof s->config);
    s->config.struct_size = sizeof s->config;
    copy(&s->callbacks, callbacks, sizeof s->callbacks);
    s->arg = arg;
    s->hid = NULL;
    s->active = s->high_speed = s->audio = s->restarting = s->paused = 0;
    s->filling = RX_SLOTS;
    s->discarding = 0;
    s->report_bytes = 0;
    s->rx_next = s->rx_take = 0;
    for (u32 i = 0; i < RX_SLOTS; i++)
        s->rx[i].state = MESSAGE_FREE;
    s->received = s->dropped = s->sent = s->failed = s->passed = 0;
    s->claim_tx = (s->config.flags & RV_ACCESSORY_CLAIM_TX) != 0;
    s->ticking = 0;
    s->event_head = s->event_tail = 0;
    s->tx_head = s->tx_count = 0;
    s->open = 1;
    *out = s;
    for (u32 i = 0; i < HOOKS; i++) {
        int result = rvx_bind_core(hooks + i);
        if (result != OK) {
            s->open = 0;
            unbind(i);
            *out = NULL;
            return result == NO_MEMORY ? NO_MEMORY : CONFLICT;
        }
    }
    u32 deactivations = s->deactivations;
    void *hid = device_hid();
    if ((!changes_descriptors(&s->config) || !restart(s)) && hid)
        mark_active(s, hid, deactivations);
    return OK;
}

static void post_audio(u32 kind)
{
    uint8_t note[12] = {(uint8_t)kind};
    NATIVE_CALL(NotificationCenter_Post)(NotificationTopic_DigitalAudio, 0, note, sizeof note);
}

static void audio_off(struct rv_accessory *s)
{
    if (!s->audio)
        return;
    s->audio = 0;
    RV_FIELD(DIGITAL_AUDIO, IAPDigitalAudioState_active, uint8_t) = 0;
    RV_FIELD(DIGITAL_AUDIO, IAPDigitalAudioState_supported_rates, u32) = 0;
    RV_FIELD(DIGITAL_AUDIO, IAPDigitalAudioState_sample_rate, u32) = 44100;
    post_audio(DigitalAudioNotification_Disconnected);
}

void rvx_accessory_close(Pkg *p, struct rv_accessory *s)
{
    /* UI task only: a callback's close would wait for itself. */
    if (!owns(p, s) || NATIVE_CALL(Thread_GetCurrentPthread)() == accessory_thread)
        return;
    audio_off(s);
    u32 irq = cfw_rvx_lock();
    s->open = 0;
    int resume = s->paused && s->active;
    s->paused = 0;
    void *hid = s->hid;
    cfw_rvx_unlock(irq);
    unbind(HOOKS);
    /* A held status stage completes, so the host's SET_REPORT ends. */
    if (resume && hid)
        NATIVE_CALL(USBHID_ResumeReceive)(hid, 1);
    while (s->calling)
        NATIVE_CALL(Scheduler_YieldOrDelay)(1);
    if (changes_descriptors(&s->config))
        restart(s);
    wake();
}

int rvx_accessory_send(Pkg *p, struct rv_accessory *s, const void *data, u32 bytes,
                       u32 token)
{
    if (!owns(p, s) || !data || !bytes || bytes > TX_BYTES)
        return BAD_ARGUMENT;
    if (!s->active)
        return NOT_BOUND;
    u32 irq = cfw_rvx_lock();
    struct send *t = NULL;
    if (s->tx_count < TX_SLOTS) {
        t = s->tx + (s->tx_head + s->tx_count) % TX_SLOTS;
        t->token = token;
        t->bytes = bytes;
        t->connection = s->connection;
        copy(t->data, data, bytes);
        s->tx_count++;
    }
    cfw_rvx_unlock(irq);
    if (!t)
        return CONFLICT;
    wake();
    return OK;
}

int rvx_accessory_audio(Pkg *p, struct rv_accessory *s, int on, u32 rate)
{
    if (!owns(p, s))
        return BAD_ARGUMENT;
    if (!on) {
        audio_off(s);
        return OK;
    }
    if (rate != 44100 && rate != 48000)
        return BAD_ARGUMENT;
    if (!s->active)
        return NOT_BOUND;
    RV_FIELD(DIGITAL_AUDIO, IAPDigitalAudioState_active, uint8_t) = 1;
    RV_FIELD(DIGITAL_AUDIO, IAPDigitalAudioState_supported_rates, u32) = AUDIO_RATES;
    RV_FIELD(DIGITAL_AUDIO, IAPDigitalAudioState_sample_rate, u32) = rate;
    s->audio = 1;
    post_audio(DigitalAudioNotification_Connected);
    return OK;
}

void rvx_accessory_claim_tx(Pkg *p, struct rv_accessory *s, int on)
{
    if (owns(p, s))
        s->claim_tx = on != 0;
}

int rvx_accessory_reconnect(Pkg *p, struct rv_accessory *s)
{
    /* UI task only: restart starts a UI event timer. */
    if (!owns(p, s) || NATIVE_CALL(Thread_GetCurrentPthread)() == accessory_thread)
        return BAD_ARGUMENT;
    if (restart_pending)
        return CONFLICT;
    return restart(s) ? OK : NOT_BOUND;
}

void rvx_accessory_status(Pkg *p, const struct rv_accessory *s,
                          struct rv_accessory_status *out)
{
    if (!out || !current(p))
        return;
    zero(out, sizeof *out);
    if (!owns(p, s))
        return;
    u32 irq = cfw_rvx_lock();
    out->active = s->active;
    out->high_speed = s->high_speed;
    out->audio = s->audio;
    out->restarting = s->restarting;
    out->report_bytes = s->report_bytes;
    out->received = s->received;
    out->dropped = s->dropped;
    out->sent = s->sent;
    out->failed = s->failed;
    out->passed = s->passed;
    cfw_rvx_unlock(irq);
    out->streaming = s->active && RV_FIELD(USB_AUDIO, USBAudioState_streaming, uint8_t);
    out->sample_rate = RV_FIELD(DIGITAL_AUDIO, IAPDigitalAudioState_sample_rate, u32);
    out->host_rate = RV_FIELD(USB_AUDIO, USBAudioState_host_rate, u32);
}

/* Closes `p`'s session when `m` is its main module, which goes when the
 * extension stops, or when its callbacks or argument lie in `m`. UI task,
 * before the module's image goes. */
void rvx_accessory_forget(Pkg *p, const struct rvx_module *m)
{
    struct rv_accessory *s = store;
    if (!s || !s->open || s->pkg != p)
        return;
    int inside = m == p->modules;
    const void *refs[] = {(const void *)s->callbacks.event, (const void *)s->callbacks.received,
                          (const void *)s->callbacks.sent, (const void *)s->callbacks.tick,
                          s->arg};
    for (u32 i = 0; i < 5; i++)
        inside |= refs[i] && (uintptr_t)refs[i] - (uintptr_t)m->image < m->size;
    if (inside)
        rvx_accessory_close(p, s);
}
