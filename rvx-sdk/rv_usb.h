/* SPDX-License-Identifier: GPL-3.0-only */

/* USB connections to a computer, see docs/usb.md: the picker that
 * answers a computer's disk request, the disk holder, and the USB function
 * an extension hosts in place of the disk.
 *
 * A function is the extension's interfaces on Apple's controller. The core
 * owns endpoint 0, the device and configuration descriptors, the bus speeds
 * and the endpoints. The extension owns the class: its interface
 * descriptors, its class and vendor requests and its data.
 *
 * A function's callbacks run on Apple's USB device task and on the core's USB
 * worker task. Screen and player services belong on the UI task: a callback
 * hands that work over with rv_ui_post. */

#ifndef RV_USB_H
#define RV_USB_H
#include "rv_api.h"
#include "rv_pcm.h"

/* RV_USB_EVENT_COMPUTER: a computer asked for the disk. The core holds Apple's
 * disk mode request until rv_usb_select, and the computer waits for the disk
 * meanwhile. Chargers and cars on the accessory configuration send no
 * request. RV_USB_EVENT_DISCONNECTED: after a delivered RV_USB_EVENT_COMPUTER, the cable
 * came out, a connected function lost the computer, the host selected the
 * accessory configuration, or it did not answer for 30 seconds. With the
 * cable in, a function reconnects as Apple's, and RV_USB_EVENT_COMPUTER may
 * follow. */
enum rv_usb_event { RV_USB_EVENT_NONE, RV_USB_EVENT_COMPUTER, RV_USB_EVENT_DISCONNECTED };
/* DISK runs the held request. CHARGE keeps the disk on the iPod until
 * RV_USB_EVENT_DISCONNECTED. FUNCTION reconnects as the open function, with the disk
 * on the iPod. */
enum rv_usb_mode { RV_USB_MODE_NONE, RV_USB_MODE_DISK, RV_USB_MODE_CHARGE, RV_USB_MODE_FUNCTION };

/* What this core does, as bits of rv_usb_capabilities. */
enum rv_usb_capability {
    RV_USB_CAPABILITY_FUNCTION = 1u << 0, /* rv_usb_open and RV_USB_MODE_FUNCTION */
    RV_USB_CAPABILITY_ISO_OUT = 1u << 1,  /* an isochronous OUT endpoint into iso_ring */
};

/* The endpoints a function names in its descriptors: Apple's controller has
 * fixed addresses. RV_USB_ENDPOINT_02 takes bulk, interrupt or isochronous OUT,
 * RV_USB_ENDPOINT_83 bulk or interrupt IN. */
enum rv_usb_endpoint { RV_USB_ENDPOINT_02 = 0x02, RV_USB_ENDPOINT_83 = 0x83 };

enum {
    RV_USB_DESCRIPTOR_BYTES = 247, /* descriptor_bytes: Apple's 256-byte buffer less the header */
    RV_USB_INTERFACES = 4,         /* interface numbers 0 to 3 */
    RV_USB_STRING_FIRST = 0x10,    /* the string index of strings[0] */
    RV_USB_STRINGS = 8,
    RV_USB_CONTROL_IN_BYTES = 255, /* room for a control IN reply */
    RV_USB_CONTROL_OUT_BYTES = 64, /* the longest control OUT data stage */
    RV_USB_TRANSFER_BYTES = 512,
    RV_USB_LINE = 32, /* an OUT transfer's data and room: whole cache lines */
};

/* Little-endian halves of a 16-bit descriptor field: RV_USB_U16(196). */
#define RV_USB_U16(v) ((v) & 0xff), (((v) >> 8) & 0xff)
/* A standard endpoint descriptor, at high speed. rv_usb_open also takes the
 * 9-byte form of the Audio 1.0 and MIDI 1.0 classes. */
#define RV_USB_ENDPOINT(address, attributes, max_packet, interval)                      \
    7, 5, (address), (attributes), RV_USB_U16(max_packet), (interval)

/* The setup packet of a control request, as on the wire. */
struct rv_usb_setup {
    uint8_t type;    /* bmRequestType */
    uint8_t request; /* bRequest */
    uint16_t value, index, length;
};

enum rv_usb_function_event {
    RV_USB_FUNCTION_EVENT_NONE,
    /* SET_CONFIGURATION: the endpoints are enabled. `value` is 1 at high
     * speed. */
    RV_USB_FUNCTION_EVENT_ACTIVE = 1,
    /* SET_INTERFACE: `value` is interface | alternate << 8. An alternate with
     * the isochronous endpoint starts its packets into iso_ring, another
     * alternate of that interface stops them. */
    RV_USB_FUNCTION_EVENT_ALTERNATE,
    /* Bus reset, unplug or a restart of the connection. Queued transfers end
     * with RV_NOT_BOUND. */
    RV_USB_FUNCTION_EVENT_INACTIVE,
};

/* One bulk or interrupt transfer. The extension owns the struct and `data`.
 * Between rv_usb_submit and `done` both belong to the core and the
 * controller. The core sets `busy`, `result`, `actual` and `link`. */
struct rv_usb_transfer {
    /* Word-aligned. For an OUT endpoint RV_USB_LINE-aligned, with `bytes` a
     * multiple of RV_USB_LINE and of the endpoint's packet size: the core
     * invalidates those cache lines, and the controller writes whole
     * packets. */
    void *data;
    uint16_t bytes;   /* to send, or the room to receive */
    uint8_t endpoint; /* a bulk or interrupt endpoint of the function */
    volatile uint8_t busy;
    /* On the core's USB worker task when the transfer ended: `result` is RV_OK
     * with `actual` bytes moved, RV_NOT_BOUND when the function went inactive
     * first, or RV_CONFLICT when the controller refused it. It may submit
     * again, this transfer too. The task's stack is 8 KiB: keep
     * transfer-sized buffers static. */
    void (*done)(struct rv_usb_transfer *transfer);
    int16_t result;
    uint16_t actual;
    struct rv_usb_transfer *link;
};

/* The function. It stays valid and unchanged until rv_usb_close, and its
 * callbacks lie in the extension's code. */
struct rv_usb_function {
    uint32_t struct_size; /* sizeof(struct rv_usb_function) */
    /* The interface association, interface, class and endpoint descriptors
     * at high speed, without the configuration descriptor. The core writes
     * that one (configuration 1, bus powered, 500 mA) and the full-speed set:
     * a bulk endpoint gets 64 bytes, an interrupt endpoint the same period in
     * frames and an isochronous one bInterval - 3. Bulk packets are at most
     * 512 bytes, interrupt packets 64 and isochronous packets 1023, and the
     * isochronous endpoint has bInterval 4: one packet per millisecond. */
    const uint8_t *descriptors;
    uint16_t descriptor_bytes;
    /* Added to Apple's serial number, 'A' to 'Z', so hosts keep this
     * function's drivers apart from the disk's. */
    char serial_suffix;
    uint8_t string_count; /* at most RV_USB_STRINGS */
    const char *const *strings; /* ASCII; string index RV_USB_STRING_FIRST + n */
    const char *product;        /* the product string, NULL for Apple's */
    /* Where the isochronous OUT endpoint's packets land, whole frames of four
     * bytes; the bytes after a packet's last whole frame are dropped. A packet
     * that finds the ring short of room is dropped. Required with an
     * isochronous endpoint: `frames` is allocated before rv_usb_open, and
     * `size` is a power of two that holds at least one packet. The USB
     * interrupt writes through it until rv_usb_close returns. */
    struct rv_pcm_ring *iso_ring;
    /* Both run on Apple's USB device task between the host's packets: no
     * waits, no disk and no screens. The stack is Apple's: keep buffers
     * static. Of the core's services they may call rv_usb_submit,
     * rv_pcm_rate_set, rv_pcm_volume_set and rv_ui_post. May be NULL. */
    void (*event)(void *arg, enum rv_usb_function_event event, uint32_t value);
    /* The requests the core leaves to the function: IN requests other than
     * the device's standard ones (class, vendor, a HID report descriptor),
     * class and vendor requests without a data stage, and class requests
     * with a data stage to interface 0. For an IN request it writes at most
     * RV_USB_CONTROL_IN_BYTES to `data` and returns the count; the core cuts
     * it to wLength. For an OUT request `data` holds the data stage, NULL
     * without one, and it returns 0. A negative return stalls, and so does 0
     * for an IN request. A negative return for a vendor read from the device
     * (type 0xc0) hands it to Apple and USB Debug. IN requests and requests
     * without a data stage stall before SET_CONFIGURATION. Vendor request 0x40
     * to the device (type 0x40) stays Apple's. Other OUT data stages, and
     * stages longer than RV_USB_CONTROL_OUT_BYTES, stall. The core answers
     * GET_STATUS, GET_INTERFACE and SET_INTERFACE. It stalls the other
     * standard interface requests without a data stage. */
    int (*control)(void *arg, const struct rv_usb_setup *setup, uint8_t *data);
};

uint32_t (rv_usb_capabilities)(void);

/* The picker: one extension at a time. RV_ALREADY_BOUND while another
 * extension watches, RV_CONFLICT while this one does, RV_NOT_READY while a
 * computer has the disk. `event` runs on the UI task with `arg` and selects at once or
 * after asking. A choice lasts until RV_USB_EVENT_DISCONNECTED or the end of the
 * watch. A NULL `event` ends the watch: a waiting computer gets the disk,
 * unless a holder keeps it, and a function connection reconnects as Apple's.
 * The core ends the watch when the module that holds `event` or `arg`
 * unloads. UI task. */
int (rv_usb_watch)(rv_extension_handle self,
                   void (*event)(void *arg, enum rv_usb_event event), void *arg);
/* After RV_USB_EVENT_COMPUTER, for the current cable. RV_NOT_BOUND without a
 * pending question. RV_CONFLICT for DISK or FUNCTION while a holder keeps
 * the disk, or when the reconnect is refused. RV_NOT_FOUND for FUNCTION
 * while no function is open, RV_NO_MEMORY for FUNCTION without the heap for
 * its buffers. After RV_CONFLICT, RV_NOT_FOUND and RV_NO_MEMORY the question
 * stays open: select another mode. UI task. */
int (rv_usb_select)(rv_extension_handle self, enum rv_usb_mode mode);

/* The holder keeps the disk on the iPod for every computer: one holder at a
 * time. Apple posts no disk request meanwhile, so a picker gets no event.
 * RV_ALREADY_BOUND while another extension holds the disk, RV_NOT_READY while
 * a computer has it. UI task. */
int (rv_usb_disk_hold)(rv_extension_handle self, int hold);

/* Opens the function, one at a time: open it for a connection and close it
 * when the cable comes out. It connects nothing: the picker's
 * RV_USB_MODE_FUNCTION does. The core checks the descriptors: each fits its
 * bLength, interfaces run below RV_USB_INTERFACES, each endpoint descriptor
 * has 7 or 9 bytes and is one of rv_usb_endpoint for its direction and type
 * within the limits above, and the string indices of interface and
 * association descriptors name `strings`. RV_ALREADY_BOUND while another
 * extension has a function, RV_CONFLICT while this one has it, RV_NOT_READY while the
 * last one still disconnects, RV_BAD_ARGUMENT for bad descriptors, a NULL
 * string or a bad iso_ring. UI task. */
int (rv_usb_open)(rv_extension_handle self, const struct rv_usb_function *function,
                  void *arg);
/* Closes the function. A connected function reconnects as Apple's, and the
 * computer asks the picker again. Callbacks stop, queued transfers end
 * without `done`, and the controller stops writing into iso_ring. The core
 * closes the function when the module that holds it, its callbacks, iso_ring
 * or `arg` unloads. UI task. */
void (rv_usb_close)(rv_extension_handle self);

/* Queues a transfer behind the others of its endpoint. RV_NOT_BOUND while the
 * function is inactive, RV_CONFLICT while the transfer is busy,
 * RV_BAD_ARGUMENT for an endpoint the function lacks, NULL data, data off its
 * alignment, an OUT size other than whole packets and lines, 0 bytes or more
 * than RV_USB_TRANSFER_BYTES. Any task. */
int (rv_usb_submit)(rv_extension_handle self, struct rv_usb_transfer *transfer);

#endif
