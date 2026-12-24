/* SPDX-License-Identifier: GPL-3.0-only */
#include "accessory.h"
#include "osos.h"
#include "patch.h"
#include "../../rvx-sdk/osos-2.0.5.h"
#include "../../rvx-sdk/rv_api.h"

enum {
    ACCESSORY_STACK = 0x1000,
    /* The core reader's level, above the UI task. */
    ACCESSORY_LEVEL = 1,
};

/* By rv_accessory_transport, from 1. */
static const struct accessory_transport *const transports[ACCESSORY_TRANSPORTS] = {
    [RV_ACCESSORY_USB_HID - 1] = &accessory_usb,
};
static struct rv_accessory *stores[ACCESSORY_TRANSPORTS];

static const struct accessory_transport *transport_of(u32 transport)
{
    return transport - 1 < ACCESSORY_TRANSPORTS ? transports[transport - 1] : NULL;
}

struct rv_accessory *accessory_store(u32 transport)
{
    return transport - 1 < ACCESSORY_TRANSPORTS ? stores[transport - 1] : NULL;
}

struct rv_accessory *accessory_session(u32 transport)
{
    struct rv_accessory *s = accessory_store(transport);
    return s && s->open ? s : NULL;
}

/* Milliseconds from the microsecond clock, which wraps after 71 minutes:
 * the accessory task adds the time since its last read. */
static u32 accessory_ms(struct rv_accessory *s)
{
    u32 us = NATIVE_CALL(Clock_GetMicroseconds)();
    s->clock_rest_us += us - s->clock_us;
    s->clock_us = us;
    s->clock_ms += s->clock_rest_us / 1000u;
    s->clock_rest_us %= 1000u;
    return s->clock_ms;
}

void accessory_copy(void *to, const void *from, u32 bytes)
{
    for (u32 i = 0; i < bytes; i++)
        ((uint8_t *)to)[i] = ((const uint8_t *)from)[i];
}

void accessory_zero(void *to, u32 bytes)
{
    for (u32 i = 0; i < bytes; i++)
        ((uint8_t *)to)[i] = 0;
}

void accessory_wake(struct rv_accessory *s)
{
    if (s->work)
        NATIVE_CALL(Semaphore_Post)(s->work);
}

static int owns(const Pkg *p, const struct rv_accessory *s)
{
    for (u32 i = 0; s && i < ACCESSORY_TRANSPORTS; i++)
        if (s == stores[i])
            return s->open && s->pkg == p;
    return 0;
}

/* Close and reconnect refuse the accessory tasks: a callback's close would
 * wait for itself. */
static int on_accessory_task(void)
{
    void *thread = NATIVE_CALL(Thread_GetCurrentPthread)();
    for (u32 i = 0; i < ACCESSORY_TRANSPORTS; i++)
        if (stores[i] && stores[i]->thread == thread)
            return 1;
    return 0;
}

void accessory_post_event(struct rv_accessory *s, u32 event, u32 value)
{
    u32 irq = cfw_rvx_lock();
    uint8_t head = s->event_head;
    if ((uint8_t)(head - s->event_tail) < EVENTS) {
        s->events[head % EVENTS].kind = (uint8_t)event;
        s->events[head % EVENTS].value = value;
        s->event_head = head + 1;
    }
    cfw_rvx_unlock(irq);
    accessory_wake(s);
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

int accessory_claims(const struct rv_accessory *s, const uint8_t *payload, u32 bytes)
{
    for (u32 i = 0; i < RV_ACCESSORY_CLAIMS; i++)
        if (matches(s->config.claims + i, payload, bytes))
            return 1;
    return 0;
}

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
    const struct accessory_event *e = arg;
    if (s->callbacks.event)
        s->callbacks.event(s->arg, (enum rv_accessory_event)e->kind, e->value);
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
        struct accessory_event e = s->events[s->event_tail % EVENTS];
        s->event_tail++;
        /* Ticks follow the events the extension saw. */
        s->ticking = e.kind == RV_ACCESSORY_ACTIVE;
        if (s->ticking)
            s->tick_ms = accessory_ms(s);
        call(s, deliver_event, &e);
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
        void *link = s->link;
        cfw_rvx_unlock(irq);
        if (resume && link && s->transport->resume)
            s->transport->resume(link);
    }
}

static void send_one(struct rv_accessory *s)
{
    u32 irq = cfw_rvx_lock();
    struct send *t = s->tx_count ? s->tx + s->tx_head : NULL;
    if (t)
        s->sending = 1;
    void *link = s->link;
    int live = t && s->open && s->active && link && t->connection == s->connection;
    cfw_rvx_unlock(irq);
    if (!t)
        return;
    struct sent d = {t->token,
                     live ? s->transport->transmit(s, link, t->data, t->bytes) : RV_NOT_BOUND};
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
    /* A send fails at once while the transport's own task has yet to stop the
     * link. The accessory task sleeps a tick, so an extension that sends again
     * from `sent` leaves that task its time. */
    if (d.result != RV_OK)
        NATIVE_CALL(Scheduler_YieldOrDelay)(1);
    if (more)
        accessory_wake(s);
}

static void run(struct rv_accessory *s)
{
    s->thread = NATIVE_CALL(Thread_GetCurrentPthread)();
    s->clock_us = NATIVE_CALL(Clock_GetMicroseconds)();
    for (;;) {
        /* The wait ends at the next tick; the clock decides whether it is due. */
        if (s->open && s->ticking && s->callbacks.tick) {
            u32 since = accessory_ms(s) - s->tick_ms;
            u32 left = since < RV_ACCESSORY_TICK_MS ? RV_ACCESSORY_TICK_MS - since : 1;
            NATIVE_CALL(Semaphore_WaitTimeout)(s->work, left);
        } else {
            NATIVE_CALL(Semaphore_Wait)(s->work);
        }
        s->busy = 1;
        drain(s);
        send_one(s);
        u32 ms = accessory_ms(s);
        if (s->ticking && ms - s->tick_ms >= RV_ACCESSORY_TICK_MS) {
            /* Steps of one period; a task held up longer starts again from now. */
            s->tick_ms += RV_ACCESSORY_TICK_MS;
            if (ms - s->tick_ms >= RV_ACCESSORY_TICK_MS)
                s->tick_ms = ms;
            call(s, deliver_tick, &ms);
        }
        s->busy = 0;
    }
}

static PATCH_ARM int usb_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    run(stores[RV_ACCESSORY_USB_HID - 1]);
    return 0;
}

static int (*const mains[ACCESSORY_TRANSPORTS])(int, char **) = {
    [RV_ACCESSORY_USB_HID - 1] = usb_main,
};

u32 rvx_accessory_capabilities(void)
{
    u32 capabilities = 0;
    for (u32 i = 0; i < ACCESSORY_TRANSPORTS; i++)
        capabilities |= transports[i]->capabilities;
    return capabilities;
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
    if (!used)
        return 0;
    const void *fns[] = {(const void *)cb->event, (const void *)cb->received,
                         (const void *)cb->sent, (const void *)cb->tick};
    for (u32 i = 0; i < 4; i++)
        if (fns[i] && !in_text(p, fns[i]))
            return 0;
    return 1;
}

static void unbind(const struct accessory_transport *t, u32 count)
{
    for (u32 i = 0; i < count; i++)
        rvx_unbind_core(t->hooks + i);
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
    const struct accessory_transport *t = transport_of(config->transport);
    if (!t)
        return RV_UNSUPPORTED;
    int checked = t->check(config);
    if (checked != OK)
        return checked;
    if (!valid(p, config, callbacks))
        return BAD_ARGUMENT;
    u32 index = config->transport - 1;
    struct rv_accessory *s = stores[index];
    if (s && s->open)
        return s->pkg == p ? CONFLICT : ALREADY_BOUND;
    if (s && (s->sending || s->busy || s->calling))
        return CONFLICT;
    if (!s) {
        s = osos_import_alloc(sizeof *s);
        if (!s)
            return NO_MEMORY;
        rvx_count_alloc(NULL, sizeof *s);
        accessory_zero(s, sizeof *s);
        s->transport = t;
        stores[index] = s;
    }
    if (!s->work && !(s->work = NATIVE_CALL(Semaphore_Create)()))
        return NO_MEMORY;
    if (!s->task && !(s->task = NATIVE_CALL(Process_SpawnLevel)(t->task_name, mains[index],
                                                                ACCESSORY_STACK, ACCESSORY_LEVEL)))
        return NO_MEMORY;
    /* Nothing is bound and the accessory task is idle: the bookkeeping resets
     * outside the lock. The buffers keep their bytes. */
    s->pkg = p;
    accessory_copy(&s->config, config, sizeof s->config);
    s->config.struct_size = sizeof s->config;
    accessory_copy(&s->callbacks, callbacks, sizeof s->callbacks);
    s->arg = arg;
    s->link = NULL;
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
    for (u32 i = 0; i < t->hook_count; i++) {
        int result = rvx_bind_core(t->hooks + i);
        if (result != OK) {
            s->open = 0;
            unbind(t, i);
            *out = NULL;
            return result == NO_MEMORY ? NO_MEMORY : CONFLICT;
        }
    }
    if (t->opened)
        t->opened(s);
    return OK;
}

void rvx_accessory_close(Pkg *p, struct rv_accessory *s)
{
    /* UI task only. */
    if (!owns(p, s) || on_accessory_task())
        return;
    const struct accessory_transport *t = s->transport;
    if (t->closing)
        t->closing(s);
    u32 irq = cfw_rvx_lock();
    s->open = 0;
    int resume = s->paused && s->active;
    s->paused = 0;
    void *link = s->link;
    cfw_rvx_unlock(irq);
    unbind(t, t->hook_count);
    /* Held input completes: on USB, the host's SET_REPORT ends. */
    if (resume && link && t->resume)
        t->resume(link);
    while (s->calling)
        NATIVE_CALL(Scheduler_YieldOrDelay)(1);
    if (t->closed)
        t->closed(s);
    accessory_wake(s);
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
        accessory_copy(t->data, data, bytes);
        s->tx_count++;
    }
    cfw_rvx_unlock(irq);
    if (!t)
        return CONFLICT;
    accessory_wake(s);
    return OK;
}

int rvx_accessory_audio(Pkg *p, struct rv_accessory *s, int on, u32 rate)
{
    if (!owns(p, s))
        return BAD_ARGUMENT;
    if (s->transport->audio)
        return s->transport->audio(s, on, rate);
    return on ? RV_UNSUPPORTED : OK;
}

void rvx_accessory_claim_tx(Pkg *p, struct rv_accessory *s, int on)
{
    if (owns(p, s))
        s->claim_tx = on != 0;
}

int rvx_accessory_reconnect(Pkg *p, struct rv_accessory *s)
{
    /* UI task only: a transport's restart may start a UI event timer. */
    if (!owns(p, s) || on_accessory_task())
        return BAD_ARGUMENT;
    return s->transport->reconnect ? s->transport->reconnect(s) : RV_UNSUPPORTED;
}

void rvx_accessory_status(Pkg *p, const struct rv_accessory *s,
                          struct rv_accessory_status *out)
{
    if (!out || !current(p))
        return;
    accessory_zero(out, sizeof *out);
    if (!owns(p, s))
        return;
    u32 irq = cfw_rvx_lock();
    out->active = s->active;
    out->received = s->received;
    out->dropped = s->dropped;
    out->sent = s->sent;
    out->failed = s->failed;
    out->passed = s->passed;
    if (s->transport->status)
        s->transport->status(s, out);
    cfw_rvx_unlock(irq);
}

/* Closes `p`'s sessions whose extension stops, which is when `m` is its main
 * module, or whose callbacks or argument lie in `m`. UI task, before the
 * module's image goes. */
void rvx_accessory_forget(Pkg *p, const struct rvx_module *m)
{
    for (u32 n = 0; n < ACCESSORY_TRANSPORTS; n++) {
        struct rv_accessory *s = stores[n];
        if (!s || !s->open || s->pkg != p)
            continue;
        int inside = m == p->modules;
        const void *refs[] = {(const void *)s->callbacks.event,
                              (const void *)s->callbacks.received,
                              (const void *)s->callbacks.sent, (const void *)s->callbacks.tick,
                              s->arg};
        for (u32 i = 0; i < 5; i++)
            inside |= refs[i] && (uintptr_t)refs[i] - (uintptr_t)m->image < m->size;
        if (inside)
            rvx_accessory_close(p, s);
    }
}
