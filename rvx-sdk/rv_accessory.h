/* SPDX-License-Identifier: GPL-3.0-only */

/* A session with an accessory, such as a car stereo, a home receiver, a dock
 * or a device of the developer's own. On the USB cable the accessory
 * exchanges messages with the iPod in Apple's HID reports. On the dock
 * connector's serial pins it sends iAP1 frames, or bytes of its own protocol.
 * The core owns the connection and binds Apple's sites while a session is
 * open. It moves messages between the accessory and the extension. Disk
 * mode, sync and Apple's iAP stay with the stock code. The extension
 * implements the protocol.
 *
 * Each connection has one session at a time: one on USB, and one on the
 * serial pins. One extension may hold both. Each session's callbacks run on
 * its own accessory task, apart from the USB, serial and audio tasks. They
 * may block briefly. Screen and player services belong on the UI task. A
 * callback hands that work to the UI task with rv_ui_post.
 *
 * An accessory task has a stack of 8 KiB. A callback and the calls it makes
 * may use 4 KiB of it. rv_log_write holds a line of 512 bytes there while
 * it runs. A buffer the size of a message is static or comes from rv_alloc. */

#ifndef RV_ACCESSORY_H
#define RV_ACCESSORY_H
#include "rv_api.h"

enum rv_accessory_transport {
    RV_ACCESSORY_TRANSPORT_NONE,
    RV_ACCESSORY_TRANSPORT_USB_HID = 1, /* iAP-over-HID reports on Apple's HID interface */
    /* iAP1 frames on the dock's serial pins, shared with Apple's iAP. */
    RV_ACCESSORY_TRANSPORT_SERIAL = 2,
    /* Bytes on the dock's serial pins, for the extension alone. */
    RV_ACCESSORY_TRANSPORT_SERIAL_RAW = 3,
};

/* What this core does, as bits of rv_accessory_capabilities. */
enum rv_accessory_capability {
    RV_ACCESSORY_CAPABILITY_USB_HID = 1u << 0,
    RV_ACCESSORY_CAPABILITY_IDENTITY = 1u << 1,       /* rv_accessory_config.identity */
    RV_ACCESSORY_CAPABILITY_USB_210 = 1u << 2,        /* RV_ACCESSORY_FLAG_USB_210 */
    RV_ACCESSORY_CAPABILITY_ACCESSORY_ONLY = 1u << 3, /* RV_ACCESSORY_FLAG_ACCESSORY_ONLY */
    RV_ACCESSORY_CAPABILITY_VENDOR_READS = 1u << 4,   /* rv_accessory_config.vendor */
    RV_ACCESSORY_CAPABILITY_DIGITAL_AUDIO = 1u << 5,  /* rv_accessory_audio_set */
    RV_ACCESSORY_CAPABILITY_SERIAL = 1u << 6,         /* RV_ACCESSORY_TRANSPORT_SERIAL */
    RV_ACCESSORY_CAPABILITY_SERIAL_RAW = 1u << 7,     /* RV_ACCESSORY_TRANSPORT_SERIAL_RAW */
    RV_ACCESSORY_CAPABILITY_ACCESSORY_POWER = 1u << 8, /* rv_accessory_power_set */
    RV_ACCESSORY_CAPABILITY_SWITCH_ON_VENDOR = 1u << 9, /* RV_ACCESSORY_FLAG_SWITCH_ON_VENDOR */
};

/* How the iPod presents itself while the session is open. A computer syncs
 * with RV_ACCESSORY_IDENTITY_IPOD. */
enum rv_accessory_identity {
    RV_ACCESSORY_IDENTITY_IPOD,   /* Apple's own descriptors */
    RV_ACCESSORY_IDENTITY_IPHONE, /* product id 0x12a8, device release 7.01, product "iPhone" */
};

enum rv_accessory_flag {
    /* The extension alone sends to the accessory. Apple's iAP sends are
     * dropped while the session is open. */
    RV_ACCESSORY_FLAG_CLAIM_TX = 1u << 0,
    /* USB 2.10 in the device descriptor, and a BOS descriptor with the USB
     * 2.0 extension capability and LPM off. */
    RV_ACCESSORY_FLAG_USB_210 = 1u << 1,
    /* One configuration with the HID and audio interfaces and no disk. A
     * computer finds no disk to sync while it is set. */
    RV_ACCESSORY_FLAG_ACCESSORY_ONLY = 1u << 2,
    /* A host that sends one of the config's `vendor` requests without the HID
     * configuration selected gets RV_ACCESSORY_FLAG_ACCESSORY_ONLY until the cable
     * goes. The core answers the request and restarts the USB connection
     * after 0.3 seconds. A host that selects the HID configuration by then
     * keeps its connection. The iPod enters disk mode at a computer's first
     * disk command. */
    RV_ACCESSORY_FLAG_SWITCH_ON_VENDOR = 1u << 3,
};

/* The answer to a vendor IN request (bmRequestType 0xc0) with this bRequest,
 * cut to the host's wLength. */
struct rv_accessory_vendor_reply {
    uint8_t request;
    uint8_t length; /* at most 30 */
    uint8_t data[30];
};

/* A message is claimed when it starts with the bytes of a rule: byte n ANDed
 * with mask[n] equals prefix[n] for each n below length. On USB a message
 * starts with the payload of its first report. An iAP2 link packet there
 * starts with FF 5A, and the iAP2 detect is FF 55 02 00 EE 10. On
 * RV_ACCESSORY_TRANSPORT_SERIAL a message is an iAP1 frame: FF 55, a length byte, the
 * payload with the lingo as its first byte, and a checksum. A payload over
 * 255 bytes has 00 and a 16-bit length in place of the length byte. Claimed
 * messages go to `received`. Other messages go to Apple's iAP, which takes
 * serial payloads of 2 to 512 bytes. */
struct rv_accessory_claim {
    uint8_t length; /* 1 to 8; 0 leaves the rule unused */
    uint8_t prefix[8];
    uint8_t mask[8];
};

enum {
    RV_ACCESSORY_CLAIMS = 2,
    /* The longest claimed message on USB. A message whose middle reports pass
     * it is dropped. When only its last report passes it, the message arrives
     * cut to this size, and the protocol's own length tells its padding
     * from a cut. An iAP2 link offers it as its longest packet. */
    RV_ACCESSORY_MESSAGE_BYTES = 4096,
    /* The longest message on the serial pins; a longer one is dropped. */
    RV_ACCESSORY_SERIAL_MESSAGE_BYTES = 2048,
};

/* rv_accessory_serial.format: 8 data bits, no parity and 1 stop bit, or
 * these bits. */
enum rv_accessory_serial_format {
    RV_ACCESSORY_SERIAL_FORMAT_8N1 = 0,
    RV_ACCESSORY_SERIAL_FORMAT_7_BITS = 1u << 0,
    RV_ACCESSORY_SERIAL_FORMAT_EVEN = 1u << 1, /* even parity */
    RV_ACCESSORY_SERIAL_FORMAT_ODD = 1u << 2,  /* odd parity */
    RV_ACCESSORY_SERIAL_FORMAT_2_STOP = 1u << 3,
};

/* The serial line. `rate` is in bits per second. With rate 0, an
 * RV_ACCESSORY_TRANSPORT_SERIAL session uses Apple's autobaud, which locks on the
 * accessory's first FF at 9600 to 57600. Another rate fixes the line. The
 * core reaches rates from 2930 to 750000 within 2 % over a frame, with gaps.
 * Among the usual rates, 230400, 460800 and 500000 miss.
 * RV_ACCESSORY_TRANSPORT_SERIAL_RAW needs a rate. RV_ACCESSORY_TRANSPORT_SERIAL uses 8N1. */
struct rv_accessory_serial {
    uint32_t rate;
    uint8_t format; /* rv_accessory_serial_format bits */
    uint8_t reserved[3]; /* 0 */
};

struct rv_accessory_config {
    uint32_t struct_size; /* sizeof(struct rv_accessory_config) */
    uint8_t transport;    /* rv_accessory_transport */
    uint8_t identity;     /* rv_accessory_identity; IPOD on the serial pins */
    uint8_t flags;        /* rv_accessory_flag bits; only CLAIM_TX on the serial pins */
    uint8_t vendor_count; /* at most 4; 0 on the serial pins */
    /* At least one used; none on RV_ACCESSORY_TRANSPORT_SERIAL_RAW. */
    struct rv_accessory_claim claims[RV_ACCESSORY_CLAIMS];
    uint8_t reserved[2];
    union {
        struct rv_accessory_vendor_reply vendor[4]; /* USB */
        struct rv_accessory_serial serial;          /* the serial pins */
    };
};

enum rv_accessory_event {
    RV_ACCESSORY_EVENT_NONE,
    /* USB: the host selected the configuration with the HID interface.
     * `value` is 1 at high speed. A computer selects the disk configuration,
     * and no ACTIVE follows. RV_ACCESSORY_TRANSPORT_SERIAL: the first good frame
     * came in, and `value` is the line's rate. RV_ACCESSORY_TRANSPORT_SERIAL_RAW: the
     * session opened or the line restarted, and `value` is the rate. */
    RV_ACCESSORY_EVENT_ACTIVE = 1,
    /* USB: the HID interface stopped: unplug, USB reset, another
     * configuration or a restart of the connection. Serial: an accessory
     * went in or out, or rv_accessory_reconnect restarted the line. Queued
     * sends fail. */
    RV_ACCESSORY_EVENT_INACTIVE,
};

/* All four run on the session's accessory task with `arg` from
 * rv_accessory_open. `received` gets one whole message, and `data` is valid
 * during the call. A message follows its connection's ACTIVE. On
 * RV_ACCESSORY_TRANSPORT_SERIAL_RAW it gets the bytes that came in since the last call,
 * in order.
 * `tick` runs every RV_ACCESSORY_TICK_MS from ACTIVE to INACTIVE, for the
 * protocol's timers. Ticks pause while a send waits for the host. `now_ms`
 * measures time within a connection. Any callback may be NULL.
 * `sent` reports each rv_accessory_send with its token. Its result is RV_OK,
 * or RV_NOT_BOUND when the interface stopped first. Messages and sends belong
 * to the connection that was active when they started; after INACTIVE, those
 * of the earlier connection are dropped or fail. */
struct rv_accessory_callbacks {
    uint32_t struct_size; /* sizeof(struct rv_accessory_callbacks) */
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
 * equals host_rate, and silence otherwise.
 * The caller sets struct_size, and rv_accessory_status writes at most that
 * many bytes. */
struct rv_accessory_status {
    uint32_t struct_size;  /* sizeof(struct rv_accessory_status) */
    uint8_t active;        /* 1 between ACTIVE and INACTIVE */
    uint8_t high_speed;    /* 1 at high speed */
    uint8_t audio;         /* 1 while digital audio is on */
    uint8_t restarting;    /* 1 while the core restarts the USB connection */
    uint16_t report_bytes; /* the size of the largest IN report */
    uint8_t streaming;     /* 1 while the host streams from the audio interface */
    uint8_t transport;     /* rv_accessory_transport */
    uint32_t sample_rate; /* the rate of the playback while audio is 1, in Hz */
    uint32_t host_rate;   /* the rate the host set on the audio interface, in Hz */
    uint32_t received;    /* messages delivered to `received` */
    /* Messages too long (on USB in their middle reports), with a bad
     * checksum, left from an earlier connection or without a free slot; on
     * RV_ACCESSORY_TRANSPORT_SERIAL_RAW, runs of up to 64 bytes without a free slot and
     * overruns of the UART. */
    uint32_t dropped;
    uint32_t sent;        /* sends that ended with RV_OK */
    uint32_t failed;      /* sends that ended with RV_NOT_BOUND */
    uint32_t passed;      /* messages Apple's iAP received */
    uint32_t rate;           /* the serial line's rate in Hz, from the last good
                              * frame; 0 on USB and before the first connection */
    uint16_t message_bytes;  /* the longest message the session receives */
    uint16_t send_bytes;     /* the longest message rv_accessory_send takes */
};

struct rv_accessory;

/* The RV_ACCESSORY_CAPABILITY_* bits of this core. Any task. */
uint32_t (rv_accessory_capabilities)(void);

/* Opens the session of the config's transport. The core copies `config` and
 * `callbacks`. The callbacks lie in the extension's code, and `arg` stays
 * valid until rv_accessory_close. On USB with a cable in, the core restarts
 * the USB connection, and the host enumerates the identity and flags of
 * `config`. On the serial pins the core sets a fixed rate and format.
 * RV_ALREADY_BOUND while another extension has the transport's session.
 * RV_CONFLICT while this extension has it, or when another extension holds a
 * site or, for a serial rate, the serial interrupt the session needs.
 * RV_NOT_READY while the last session's callback or send runs.
 * RV_UNSUPPORTED for a transport, a USB identity or flag, or a serial rate
 * this core lacks. RV_BAD_ARGUMENT for a bad config, or for a config or
 * callbacks struct_size below the struct's size.
 * RV_NO_MEMORY. The first USB open takes about 20.5 KiB of heap, and the
 * first serial open about 13 KiB. Both stay until the iPod restarts. UI task. */
int (rv_accessory_open)(rv_extension_handle self, const struct rv_accessory_config *config,
                        const struct rv_accessory_callbacks *callbacks, void *arg,
                        struct rv_accessory **session);

/* Ends the session. Callbacks stop: close waits for one that runs. A close
 * from a callback of either session does nothing. A send the accessory has
 * yet to take ends without `sent`, and queued sends go too. Digital audio
 * switches off and the sites unbind. A USB connection the session changed
 * restarts with Apple's descriptors. On the serial pins close waits for the
 * send that runs: a frame of 1024 bytes takes about 1.1 seconds at 9600. A raw
 * message ends early. The serial line goes back to Apple's autobaud, and an
 * accessory supply the session switched off comes back on. The core closes
 * the session when the extension stops or the module holding its callbacks
 * or `arg` unloads. UI task. */
void (rv_accessory_close)(rv_extension_handle self, struct rv_accessory *session);

/* Queues one message of 1 to 1024 bytes. Apple's HID code splits it into
 * reports. On the serial pins the bytes go out as they are:
 * RV_ACCESSORY_TRANSPORT_SERIAL takes a whole iAP1 frame with its checksum.
 * RV_NOT_READY while four sends wait. RV_NOT_BOUND while the connection is
 * inactive. RV_BAD_ARGUMENT for an empty or longer message. Any task but the
 * USB and serial tasks. */
int (rv_accessory_send)(rv_extension_handle self, struct rv_accessory *session,
                        const void *data, uint32_t bytes, uint32_t token);

/* Switches Apple's USB digital audio on at `rate` (44100 or 48000), or off
 * for `on` 0. RV_UNSUPPORTED on the serial pins. While it is on, the stock
 * audio interface streams playback to the host, as for an iAP1 accessory that
 * authenticated for digital audio.
 * The player then sets the sample rate of each track's playback.
 * RV_NOT_BOUND while the interface is inactive. RV_BAD_ARGUMENT for another
 * rate. UI task. */
int (rv_accessory_audio_set)(rv_extension_handle self, struct rv_accessory *session, int on,
                         uint32_t rate);

/* Turns RV_ACCESSORY_FLAG_CLAIM_TX on or off: with `on` set, Apple's iAP sends are
 * dropped. Any task. */
void (rv_accessory_tx_claim)(rv_extension_handle self, struct rv_accessory *session, int on);

/* Restarts the USB connection, as a replug does: the host sees a disconnect
 * of half a second and enumerates again. RV_NOT_BOUND without a cable, or
 * while a computer holds the disk configuration. RV_NOT_READY while a restart
 * runs. On the serial pins it ends the connection with INACTIVE. Autobaud
 * then locks on the accessory's next FF, and a fixed line starts again at
 * once. RV_BAD_CONTEXT from a callback. UI task. */
int (rv_accessory_reconnect)(rv_extension_handle self, struct rv_accessory *session);

/* Switches the dock's 3.3 V accessory supply off for `on` 0, or on again.
 * Apple's iAP switches the supply too, on when an accessory goes in or out:
 * switch it off again after ACTIVE. A serial session only.
 * RV_UNSUPPORTED on USB. UI task. */
int (rv_accessory_power_set)(rv_extension_handle self, struct rv_accessory *session, int on);

/* Writes the session's state into the first `status->struct_size` bytes of
 * `status`. Without a session the fields are 0. Any task. */
void (rv_accessory_status)(rv_extension_handle self, const struct rv_accessory *session,
                           struct rv_accessory_status *status);

#endif
