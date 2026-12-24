/* SPDX-License-Identifier: GPL-3.0-only */

/* A session with an accessory on the USB cable, such as a car stereo, a home
 * receiver or a dock, that exchanges messages with the iPod in Apple's HID
 * reports: iAP2 or a protocol of the extension's own. The core owns the
 * connection and binds Apple's USB sites while a session is open. It moves
 * reports between the HID interface and the extension. Disk mode, sync and Apple's iAP stay with the
 * stock code. The extension implements the protocol.
 *
 * One extension holds the session at a time. Callbacks run on the core's
 * accessory task, apart from the USB and audio tasks. They may block briefly.
 * Screen and player services belong on the UI task. A callback sets a flag,
 * and a timer the extension started on the UI task acts on it. */

#ifndef RV_ACCESSORY_H
#define RV_ACCESSORY_H
#include "rv_api.h"

enum rv_accessory_transport {
    RV_ACCESSORY_USB_HID = 1, /* iAP-over-HID reports on Apple's HID interface */
};

/* What this core does, as bits of rv_accessory_capabilities. */
enum rv_accessory_capability {
    RV_ACCESSORY_HAS_USB_HID = 1u << 0,
    RV_ACCESSORY_HAS_IDENTITY = 1u << 1,       /* rv_accessory_config.identity */
    RV_ACCESSORY_HAS_USB_210 = 1u << 2,        /* RV_ACCESSORY_USB_210 */
    RV_ACCESSORY_HAS_ACCESSORY_ONLY = 1u << 3, /* RV_ACCESSORY_ACCESSORY_ONLY */
    RV_ACCESSORY_HAS_VENDOR_READS = 1u << 4,   /* rv_accessory_config.vendor */
    RV_ACCESSORY_HAS_DIGITAL_AUDIO = 1u << 5,  /* rv_accessory_audio */
};

/* How the iPod presents itself while the session is open. A computer syncs
 * with RV_ACCESSORY_IDENTITY_IPOD. */
enum rv_accessory_identity {
    RV_ACCESSORY_IDENTITY_IPOD,   /* Apple's own descriptors */
    RV_ACCESSORY_IDENTITY_IPHONE, /* product id 0x12a8, device release 7.01, product "iPhone" */
};

enum rv_accessory_flag {
    /* The extension alone sends on the HID interface. Apple's iAP sends are
     * dropped while the session is open. */
    RV_ACCESSORY_CLAIM_TX = 1u << 0,
    /* USB 2.10 in the device descriptor, and a BOS descriptor with the USB
     * 2.0 extension capability and LPM off. */
    RV_ACCESSORY_USB_210 = 1u << 1,
    /* One configuration with the HID and audio interfaces and no disk. A
     * computer finds no disk to sync while it is set. */
    RV_ACCESSORY_ACCESSORY_ONLY = 1u << 2,
};

/* The answer to a vendor IN request (bmRequestType 0xc0) with this bRequest,
 * cut to the host's wLength. */
struct rv_accessory_vendor_reply {
    uint8_t request;
    uint8_t length; /* at most 30 */
    uint8_t data[30];
};

/* A report starts a claimed message when its payload starts with the bytes of
 * a rule: byte n ANDed with mask[n] equals prefix[n] for each n below
 * length. Claimed messages go to `received`, with their continuation reports.
 * Other reports go to Apple's iAP. An iAP2 link packet starts with FF 5A, and
 * the iAP2 detect is FF 55 02 00 EE 10. */
struct rv_accessory_claim {
    uint8_t length; /* 1 to 8; 0 leaves the rule unused */
    uint8_t prefix[8];
    uint8_t mask[8];
};

enum {
    RV_ACCESSORY_CLAIMS = 2,
    /* The longest claimed message. A message whose middle reports pass it
     * is dropped. When only its last report passes it, the message arrives
     * cut to this size, and the protocol's own length tells its padding
     * from a cut. An iAP2 link offers it as its longest packet. */
    RV_ACCESSORY_MESSAGE_BYTES = 4096,
};

struct rv_accessory_config {
    uint32_t struct_size; /* sizeof(struct rv_accessory_config) */
    uint8_t transport;    /* rv_accessory_transport */
    uint8_t identity;     /* rv_accessory_identity */
    uint8_t flags;        /* rv_accessory_flag bits */
    uint8_t vendor_count; /* at most 4 */
    struct rv_accessory_claim claims[RV_ACCESSORY_CLAIMS]; /* at least one used */
    uint8_t reserved[2];
    struct rv_accessory_vendor_reply vendor[4];
};

enum rv_accessory_event {
    /* The host selected the configuration with the HID interface. `value` is
     * 1 at high speed. A computer selects the disk configuration, and no
     * ACTIVE follows. */
    RV_ACCESSORY_ACTIVE = 1,
    /* The HID interface stopped: unplug, USB reset, another configuration or
     * a restart of the connection. Queued sends fail. */
    RV_ACCESSORY_INACTIVE,
};

/* All four run on the accessory task with `arg` from rv_accessory_open.
 * `received` gets one whole message, and `data` is valid during the call.
 * `tick` runs every RV_ACCESSORY_TICK_MS from ACTIVE to INACTIVE, for the
 * protocol's timers. Ticks pause while a send waits for the host. `now_ms`
 * measures time within a connection. Any callback may be NULL.
 * `sent` reports each rv_accessory_send with its token. Its result is RV_OK,
 * or RV_NOT_BOUND when the interface stopped first. Messages and sends belong
 * to the connection that was active when they started; after INACTIVE, those
 * of the earlier connection are dropped or fail. */
struct rv_accessory_callbacks {
    void (*event)(void *arg, enum rv_accessory_event event, uint32_t value);
    void (*received)(void *arg, const uint8_t *data, uint32_t bytes);
    void (*sent)(void *arg, uint32_t token, int result);
    void (*tick)(void *arg, uint32_t now_ms);
};

enum { RV_ACCESSORY_TICK_MS = 20 };

/* audio says the extension switched digital audio on. streaming says the
 * host selected the audio interface's streaming setting. While audio is 1,
 * sample_rate is the rate of the playback: 32000, 44100 or 48000. A track at another rate plays
 * resampled: 8000 and 16000 at 32000, 11025 and 22050 at 44100, 12000 and
 * 24000 at 48000. The stock interface sends playback while sample_rate
 * equals host_rate, and silence otherwise. */
struct rv_accessory_status {
    uint8_t active;        /* 1 between ACTIVE and INACTIVE */
    uint8_t high_speed;    /* 1 at high speed */
    uint8_t audio;         /* 1 while digital audio is on */
    uint8_t restarting;    /* 1 while the core restarts the USB connection */
    uint16_t report_bytes; /* the size of the largest IN report */
    uint8_t streaming;     /* 1 while the host streams from the audio interface */
    uint8_t reserved;
    uint32_t sample_rate; /* the rate of the playback while audio is 1, in Hz */
    uint32_t host_rate;   /* the rate the host set on the audio interface, in Hz */
    uint32_t received;    /* messages delivered to `received` */
    uint32_t dropped;     /* messages too long in their middle reports, or left from an
                             earlier connection */
    uint32_t sent;        /* sends that ended with RV_OK */
    uint32_t failed;      /* sends that ended with RV_NOT_BOUND */
    uint32_t passed;      /* messages Apple's iAP received */
};

struct rv_accessory;

/* The RV_ACCESSORY_HAS_* bits of this core. Any task. */
uint32_t (rv_accessory_capabilities)(void);

/* Opens the session. The core copies `config` and `callbacks`. The callbacks
 * lie in the extension's code, and `arg` stays valid until
 * rv_accessory_close. With a cable in, the core restarts the USB connection,
 * and the host enumerates the identity and flags of `config`.
 * RV_ALREADY_BOUND while another extension has the session. RV_CONFLICT
 * while this extension has it, while the last session's callback or send
 * runs, or when another extension holds a site the session needs.
 * RV_UNSUPPORTED for a transport, identity or flag this core lacks, and for
 * an extension built for an API below 2.33.
 * RV_BAD_ARGUMENT for a bad config. RV_NO_MEMORY. The first open takes
 * about 20.5 KiB of heap, which stays until the iPod restarts. UI task. */
int (rv_accessory_open)(rv_extension_handle self, const struct rv_accessory_config *config,
                        const struct rv_accessory_callbacks *callbacks, void *arg,
                        struct rv_accessory **session);

/* Ends the session. Callbacks stop: close waits for one that runs. A close
 * from a callback does nothing. A send the host has yet to take ends
 * without `sent`, and queued sends go too. Digital audio switches off and the
 * sites unbind. A USB connection the session changed restarts with Apple's
 * descriptors. The core closes the session when the extension stops or the
 * module holding its callbacks or `arg` unloads. UI task. */
void (rv_accessory_close)(rv_extension_handle self, struct rv_accessory *session);

/* Queues one message of 1 to 1024 bytes. Apple's HID code splits it into
 * reports. RV_CONFLICT while four sends wait. RV_NOT_BOUND while the
 * interface is inactive. RV_BAD_ARGUMENT for an empty or longer message.
 * Any task but the USB task. */
int (rv_accessory_send)(rv_extension_handle self, struct rv_accessory *session,
                        const void *data, uint32_t bytes, uint32_t token);

/* Switches Apple's USB digital audio on at `rate` (44100 or 48000), or off
 * for `on` 0. While it is on, the stock audio interface streams playback to
 * the host, as for an iAP1 accessory that authenticated for digital audio.
 * The player then sets the sample rate of each track's playback.
 * RV_NOT_BOUND while the interface is inactive. RV_BAD_ARGUMENT for another
 * rate. UI task. */
int (rv_accessory_audio)(rv_extension_handle self, struct rv_accessory *session, int on,
                         uint32_t rate);

/* Turns RV_ACCESSORY_CLAIM_TX on or off: with `on` set, Apple's iAP sends are
 * dropped. Any task. */
void (rv_accessory_claim_tx)(rv_extension_handle self, struct rv_accessory *session, int on);

/* Restarts the USB connection, as a replug does: the host sees a disconnect
 * of half a second and enumerates again. RV_NOT_BOUND without a cable, or
 * while a computer holds the disk configuration. RV_CONFLICT while a restart
 * runs. RV_BAD_ARGUMENT from a callback. UI task. */
int (rv_accessory_reconnect)(rv_extension_handle self, struct rv_accessory *session);

/* The session's state. Any task. */
void (rv_accessory_status)(rv_extension_handle self, const struct rv_accessory *session,
                           struct rv_accessory_status *status);

#endif
