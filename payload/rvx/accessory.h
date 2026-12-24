/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "internal.h"
#include "../../rvx-sdk/rv_accessory.h"

/* The accessory session (rv_accessory.h), shared by its transports. A
 * transport's filters on Apple's code fill rx and events; the session's
 * accessory task empties them, runs the callbacks and hands sends to the
 * transport.
 *
 * Each transport's storage comes from the heap at its first open. It stays
 * for the boot. Filters and sends find it valid at any time. Close marks it
 * closed. */
enum {
    ACCESSORY_TRANSPORTS = 1,
    RX_SLOTS = 4,
    RX_BYTES = RV_ACCESSORY_MESSAGE_BYTES,
    TX_SLOTS = 4,
    TX_BYTES = 1024,
    EVENTS = 8,
    CLAIM_BYTES = 8,
};

enum { MESSAGE_FREE, MESSAGE_FILLING, MESSAGE_READY, MESSAGE_DELIVERING };

/* `connection` is the session's connection number when the first byte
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

struct accessory_event {
    u32 value;
    uint8_t kind;
};

struct rv_accessory;

/* What a transport adds to the session. task_name, hooks, check and
 * transmit are required; the other functions may be NULL. */
struct accessory_transport {
    const char *task_name;
    const struct rvx_hook *hooks;
    u32 hook_count;
    u32 capabilities; /* RV_ACCESSORY_HAS_* */
    /* OK, RV_UNSUPPORTED or BAD_ARGUMENT for the transport's part of the
     * config. */
    int (*check)(const struct rv_accessory_config *);
    /* UI task, after the hooks bound. */
    void (*opened)(struct rv_accessory *);
    /* UI task, before the session closes. */
    void (*closing)(struct rv_accessory *);
    /* UI task, after the hooks unbound and the last callback returned. */
    void (*closed)(struct rv_accessory *);
    /* Accessory task. RV_OK when every byte went out, RV_NOT_BOUND otherwise. */
    int (*transmit)(struct rv_accessory *, void *link, const uint8_t *data, u32 bytes);
    /* Lets held input continue once a message slot is free. */
    void (*resume)(void *link);
    /* UI task, outside the accessory tasks. */
    int (*reconnect)(struct rv_accessory *);
    int (*audio)(struct rv_accessory *, int on, u32 rate);
    /* Fills the transport's fields after the counters, under cfw_rvx_lock. */
    void (*status)(const struct rv_accessory *, struct rv_accessory_status *);
};

/* The filters fill rx and events, the accessory task empties them. Slot
 * states, the counters, paused and the tx queue change under cfw_rvx_lock. */
struct rv_accessory {
    const struct accessory_transport *transport;
    Pkg *pkg;
    struct rv_accessory_config config;
    struct rv_accessory_callbacks callbacks;
    void *arg;
    void *volatile link; /* the transport's connection; USB: the HID interface */
    volatile uint8_t open, active, high_speed, audio, restarting, paused, calling, busy;
    volatile uint8_t claim_tx;
    uint8_t ticking; /* the accessory task delivered ACTIVE and no INACTIVE since */
    uint8_t filling; /* the message a claimed sequence fills; RX_SLOTS for none */
    uint8_t discarding; /* the rest of a dropped claimed message follows */
    u32 deactivations; /* link deactivations, counted for open */
    uint8_t connection; /* counts ACTIVE events */
    uint16_t report_bytes;
    uint8_t rx_next, rx_take;
    u32 received, dropped, sent, failed, passed;
    void *work, *task, *thread; /* the accessory task */
    u32 clock_us, clock_ms, clock_rest_us; /* the accessory task's clock */
    u32 tick_ms; /* clock_ms at the last tick */
    struct message rx[RX_SLOTS];
    struct accessory_event events[EVENTS];
    volatile uint8_t event_head, event_tail;
    struct send tx[TX_SLOTS];
    volatile uint8_t tx_head, tx_count, sending;
};

extern const struct accessory_transport accessory_usb;

/* The transport's storage, open or closed; NULL before its first open. */
struct rv_accessory *accessory_store(u32 transport);
/* The transport's open session, or NULL. */
struct rv_accessory *accessory_session(u32 transport);
void accessory_wake(struct rv_accessory *);
void accessory_post_event(struct rv_accessory *, u32 event, u32 value);
/* The payload starts a claimed message. */
int accessory_claims(const struct rv_accessory *, const uint8_t *payload, u32 bytes);
void accessory_copy(void *to, const void *from, u32 bytes);
void accessory_zero(void *to, u32 bytes);
