/* SPDX-License-Identifier: GPL-3.0-only */
#include "accessory.h"
#include "osos.h"
#include "patch.h"
#include "../../rvx-sdk/osos-2.0.5.h"
#include "../../rvx-sdk/rv_api.h"
#include "../../rvx-sdk/rv_sites.h"
#include "core_sites.h"

/* Apple's data by address: the runtime links without the symbols' linker script. */
#define USB_DEVICE_STATE ((uint8_t *)ADDR_USBDeviceState)
#define DIGITAL_AUDIO ((uint8_t *)ADDR_IAPDigitalAudioState)
#define USB_AUDIO ((uint8_t *)ADDR_USBAudioState)
#define DEBUG_OPTIONS ((const uint8_t *)ADDR_DebugOptions)

/* The USB HID transport. Apple's HID interface carries iAP reports for iAP1
 * and iAP2 alike: report id, link control, payload. While a session is open,
 * filters on Apple's HID and descriptor code hand claimed messages to the
 * extension and leave the rest to Apple's iAP. Sends run on the accessory
 * task through USBHID_SendFramedBytes, which frames each report and waits for
 * it like Apple's own sender. USB_DeactivateConfiguration releases endpoint
 * 0x83 before the HID deactivate method runs, which ends a send that waits. */
enum {
    /* How long the host sees the disconnect of a restart. */
    RESTART_MS = 500,
    /* From the vendor request to the switch. The answer goes out in this time.
     * A host that selects the HID configuration in it keeps its connection. */
    SWITCH_MS = 300,
    STEP_MS = 20,
    /* The USB device task picks the configurations within this time of a
     * restart's start. */
    KEEP_US = 1000000,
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
    FLAGS = RV_ACCESSORY_CLAIM_TX | RV_ACCESSORY_USB_210 | RV_ACCESSORY_ACCESSORY_ONLY |
            RV_ACCESSORY_SWITCH_ON_VENDOR,
};

/* The start of a restart keeps `switched`; a plug clears it. */
static volatile uint8_t keep_switch;
static u32 keep_us;
/* The SCSI context whose request for the data volume waits. */
static void *volatile disk_waiting;

static struct rv_accessory *open_session(void)
{
    return accessory_session(RV_ACCESSORY_USB_HID);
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
        s->link = hid;
        s->connection++;
        s->active = 1;
        accessory_queue_event(s, RV_ACCESSORY_ACTIVE, s->high_speed);
    }
    cfw_rvx_unlock(irq);
    if (start)
        accessory_wake(s);
}

static PATCH_ARM u32 on_activate(void *hid, u32 high_speed, const void *next)
{
    u32 result = rvx_next(next, (u32)hid, high_speed, 0, 0, 0, 0);
    struct rv_accessory *s = open_session();
    if (s && result) {
        disk_waiting = NULL; /* the host left the disk configuration */
        mark_active(s, hid, s->deactivations);
    }
    return result;
}

static void set_hid_paused(void *hid, uint8_t paused)
{
    void *lock = (uint8_t *)hid + USBHID_receive_lock;
    NATIVE_CALL(Lock_Acquire)(lock);
    RV_FIELD(hid, USBHID_receive_paused, uint8_t) = paused;
    NATIVE_CALL(Lock_Release)(lock);
}

static PATCH_ARM u32 on_deactivate(void *hid, const void *next)
{
    struct rv_accessory *s = accessory_store(RV_ACCESSORY_USB_HID);
    u32 irq = cfw_rvx_lock();
    if (s)
        s->deactivations++;
    int ours = s && s->link == hid && s->active;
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
        set_hid_paused(hid, 0);
        if (s->open)
            accessory_post_event(s, RV_ACCESSORY_INACTIVE, 0);
    }
    return result;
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
    if (!s || !s->active || s->link != hid || setup[1] != SET_REPORT || length < 2 ||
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
        if (!accessory_claims(s, payload, bytes)) {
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
    if (m->bytes + bytes <= RV_ACCESSORY_MESSAGE_BYTES) {
        accessory_copy(m->data + m->bytes, payload, bytes);
        m->bytes += bytes;
    } else if (last) {
        /* A report is padded to its size; the message's own length ends it.
         * The bytes past RV_ACCESSORY_MESSAGE_BYTES are cut. */
        accessory_copy(m->data + m->bytes, payload, RV_ACCESSORY_MESSAGE_BYTES - m->bytes);
        m->bytes = RV_ACCESSORY_MESSAGE_BYTES;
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
    accessory_wake(s);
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
        accessory_copy(buffer, bos, sizeof bos);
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

int rvx_usb_hid_active(void)
{
    void *hid = device_hid();
    return hid && RV_FIELD(hid, USBHID_active, uint8_t);
}

/* USB task. The accessory task switches: a disk that spins up holds the UI
 * task. A USB function keeps its connection. */
static void want_switch(struct rv_accessory *s)
{
    if (!(s->config.flags & RV_ACCESSORY_SWITCH_ON_VENDOR) ||
        (s->config.flags & RV_ACCESSORY_ACCESSORY_ONLY) || s->switched || s->switching ||
        rvx_usb_hid_active() || rvx_usb_function_connected())
        return;
    s->switching = 1;
    accessory_wake(s);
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
            accessory_copy(buffer, r->data, r->length);
            *inout_length = wanted < r->length ? wanted : r->length;
            want_switch(s);
            return buffer;
        }
    }
    return (void *)rvx_next(next, (u32)usb, (u32)inout_length, 0, 0, 0, 0);
}

/* USB_SelectConfigurationOrder offers one configuration, with the audio and
 * HID interfaces, for a nonzero mode. A set DebugOptions_usb_swap_configs
 * turns mode 0 into 1 and others into 0 first. The USB device task calls it
 * at each start, from a plug or a restart. */
static PATCH_ARM u32 on_configuration_order(void *usb, u32 mode, const void *next)
{
    struct rv_accessory *s = open_session();
    int keep = keep_switch && NATIVE_CALL(Clock_GetMicroseconds)() - keep_us < KEEP_US;
    keep_switch = 0;
    if (s && !keep)
        s->switching = s->switched = 0;
    if (s && ((s->config.flags & RV_ACCESSORY_ACCESSORY_ONLY) || s->switched))
        mode = DEBUG_OPTIONS[DebugOptions_usb_swap_configs] ? 0 : 1;
    return rvx_next(next, (u32)usb, mode, 0, 0, 0, 0);
}

/* The mass storage task requests the data volume when the host selects the
 * disk configuration, and the UI enters disk mode. With
 * RV_ACCESSORY_SWITCH_ON_VENDOR the request waits for the first disk command.
 * A 2023 Ram 1500 sends that 0.9 s after its vendor request, and the switch
 * comes before it. */
static PATCH_ARM u32 on_disk_request(void *scsi, const void *next)
{
    /* One step with close, which passes a waiting request on. */
    u32 irq = cfw_rvx_lock();
    struct rv_accessory *s = open_session();
    int wait = s && (s->config.flags & RV_ACCESSORY_SWITCH_ON_VENDOR);
    if (wait)
        disk_waiting = scsi;
    cfw_rvx_unlock(irq);
    return wait ? 0 : rvx_next(next, (u32)scsi, 0, 0, 0, 0, 0);
}

static void request_disk(void)
{
    u32 irq = cfw_rvx_lock();
    void *scsi = disk_waiting;
    disk_waiting = NULL;
    cfw_rvx_unlock(irq);
    if (scsi)
        NATIVE_CALL(SCSI_RequestMedium)(scsi);
}

/* A command during the switch finds no medium. */
static PATCH_ARM u32 on_disk_command(void *msc, uint8_t *cbw, const void *next)
{
    struct rv_accessory *s = open_session();
    if (!s || !(s->switching || s->switched))
        request_disk();
    return rvx_next(next, (u32)msc, (u32)cbw, 0, 0, 0, 0);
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
    {RV_CORE_SITE_SCSI_RequestMedium_call, (u32)on_disk_request, 0, RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_USBMSC_ProcessCommandBlockWrapper_call, (u32)on_disk_command, 0,
     RV_HOOK_MODE_FILTER, 0},
};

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
static int usb_role(void)
{
    void *manager = *(void *const *)ADDR_USBRoleManager_instance;
    return manager && RV_FIELD(manager, USBRoleManager_role, uint8_t) == USB_ROLE;
}

int rvx_usb_cable_in(void)
{
    return usb_role();
}

/* The USB role and a valid session on the controller. */
int rvx_usb_connected(void)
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
static uint8_t restart_timer_ready;
static volatile uint8_t restart_pending;

/* The first half of a restart: stops the connection. The UI task and the
 * accessory task may both ask, and one gets it. A session needs a connected
 * host. The USB picker (s NULL) needs only the cable, as a host that went
 * quiet leaves no session on the controller. */
static int stop_connection(struct rv_accessory *s)
{
    void *task = device_task();
    if (!task || !(s ? rvx_usb_connected() : usb_role()))
        return 0;
    u32 irq = cfw_rvx_lock();
    int taken = !restart_pending;
    restart_pending = 1;
    cfw_rvx_unlock(irq);
    if (!taken)
        return 0;
    if (s)
        s->restarting = 1;
    NATIVE_CALL(USBDeviceTask_RequestStop)(task);
    return 1;
}

/* The second half, RESTART_MS after the stop. A cable pulled meanwhile left
 * the USB role, and the next plug starts the task. `restart_pending` clears
 * last: the start would undo a stop that came before it. */
static void start_connection(void)
{
    void *task = device_task();
    if (task && usb_role()) {
        /* A stop asked of a loop that had already ended would end this one. */
        *(volatile uint8_t *)(USB_DEVICE_STATE + USBDeviceState_stop_requested) = 0;
        keep_us = NATIVE_CALL(Clock_GetMicroseconds)();
        keep_switch = 1;
        NATIVE_CALL(USBDeviceTask_Start)(task);
    }
    struct rv_accessory *s = accessory_store(RV_ACCESSORY_USB_HID);
    if (s)
        s->restarting = 0;
    restart_pending = 0;
}

static PATCH_ARM u32 restart_event(void *self, const uint8_t *event)
{
    (void)self;
    if (!event || RV_FIELD(event, Event_kind, u32) != Event_Timer)
        return 0;
    start_connection();
    return 1;
}

/* The host selected the disk configuration. */
static int disk_selected(void)
{
    return RV_FIELD(device(), USBDevice_configuration, u32) && !rvx_usb_hid_active();
}

/* Restarts a connection a car holds, or one no host has configured, so the
 * host reads the descriptors again. For a session, a computer that selected
 * the disk configuration keeps its connection; the USB picker (s NULL)
 * restarts it before the disk goes to the computer. UI task. */
static int restart(struct rv_accessory *s)
{
    if (s && (!rvx_usb_connected() || disk_selected()))
        return 0;
    if (!restart_timer_ready) {
        NATIVE_CALL(UI_InitializeEventTimer)(&restart_recipient, restart_timer, RESTART_MS,
                                             NULL);
        NATIVE_CALL(Timer_SetPeriod)(restart_timer, RESTART_MS);
        restart_timer_ready = 1;
    }
    if (!stop_connection(s))
        return 0;
    NATIVE_CALL(Timer_Start)(restart_timer);
    return 1;
}

/* Accessory task: carries out the switch SWITCH_MS after the vendor request.
 * A new plug clears `switching`. */
static void work(struct rv_accessory *s)
{
    if (!s->switching)
        return;
    for (u32 ms = 0; ms < SWITCH_MS; ms += STEP_MS) {
        NATIVE_CALL(Scheduler_YieldOrDelay)(STEP_MS);
        if (!s->open || !s->switching || rvx_usb_hid_active() ||
            rvx_usb_function_connected()) {
            s->switching = 0;
            return;
        }
    }
    s->switched = 1;
    s->switching = 0;
    if (stop_connection(s)) {
        NATIVE_CALL(Scheduler_YieldOrDelay)(RESTART_MS);
        start_connection();
    } else if (!restart_pending) {
        s->switched = 0;
    }
}

/* A restart for the USB picker, while the iPod holds the disk. A HID
 * connection stays with the accessory session. */
int rvx_usb_restart_local(void)
{
    void *app = *(void **)ADDR_App;
    if (!app || RV_FIELD(app, App_disk_mode_state, uint8_t) != DiskModeState_Idle ||
        rvx_usb_hid_active())
        return 0;
    return restart(NULL);
}

int rvx_usb_restarting(void)
{
    return restart_pending;
}

static int changes_descriptors(const struct rv_accessory_config *c)
{
    return c->identity != RV_ACCESSORY_IDENTITY_IPOD ||
           (c->flags & (RV_ACCESSORY_USB_210 | RV_ACCESSORY_ACCESSORY_ONLY));
}

static int check(const struct rv_accessory_config *c)
{
    if ((c->flags & ~FLAGS) || c->identity > RV_ACCESSORY_IDENTITY_IPHONE)
        return RV_UNSUPPORTED;
    if (!c->claims[0].length && !c->claims[1].length)
        return BAD_ARGUMENT;
    if (c->vendor_count > 4)
        return BAD_ARGUMENT;
    for (u32 i = 0; i < c->vendor_count; i++)
        if (c->vendor[i].length > sizeof c->vendor[i].data)
            return BAD_ARGUMENT;
    return OK;
}

static void opened(struct rv_accessory *s)
{
    u32 deactivations = s->deactivations;
    void *hid = device_hid();
    if ((!changes_descriptors(&s->config) || !restart(s)) && hid)
        mark_active(s, hid, deactivations);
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

static void closed(struct rv_accessory *s)
{
    if (rvx_usb_connected() && disk_selected() && !s->switched)
        request_disk();
    disk_waiting = NULL;
    if (changes_descriptors(&s->config) || s->switched)
        restart(s);
}

/* USBHID_SendFramedBytes returns at least `bytes` when every report went
 * out: the count includes the last report's padding. */
static int transmit(struct rv_accessory *s, void *hid, const uint8_t *data, u32 bytes)
{
    (void)s;
    return NATIVE_CALL(USBHID_SendFramedBytes)(hid, data, bytes, 0) >= bytes ? RV_OK
                                                                            : RV_NOT_BOUND;
}

static void resume(void *hid)
{
    NATIVE_CALL(USBHID_ResumeReceive)(hid, 1);
}

static int reconnect(struct rv_accessory *s)
{
    if (restart_pending)
        return CONFLICT;
    return restart(s) ? OK : NOT_BOUND;
}

static int audio(struct rv_accessory *s, int on, u32 rate)
{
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

static void status(const struct rv_accessory *s, struct rv_accessory_status *out)
{
    out->high_speed = s->high_speed;
    out->audio = s->audio;
    out->restarting = s->restarting;
    out->report_bytes = s->report_bytes;
    out->streaming = s->active && RV_FIELD(USB_AUDIO, USBAudioState_streaming, uint8_t);
    out->sample_rate = RV_FIELD(DIGITAL_AUDIO, IAPDigitalAudioState_sample_rate, u32);
    out->host_rate = RV_FIELD(USB_AUDIO, USBAudioState_host_rate, u32);
}

const struct accessory_transport accessory_usb = {
    .task_name = "RVXAccessory",
    .hooks = hooks,
    .hook_count = sizeof hooks / sizeof hooks[0],
    .capabilities = RV_ACCESSORY_HAS_USB_HID | RV_ACCESSORY_HAS_IDENTITY |
                    RV_ACCESSORY_HAS_USB_210 | RV_ACCESSORY_HAS_ACCESSORY_ONLY |
                    RV_ACCESSORY_HAS_VENDOR_READS | RV_ACCESSORY_HAS_DIGITAL_AUDIO |
                    RV_ACCESSORY_HAS_SWITCH_ON_VENDOR,
    .store = 0,
    .message_bytes = RV_ACCESSORY_MESSAGE_BYTES,
    .check = check,
    .opened = opened,
    .closing = audio_off,
    .closed = closed,
    .transmit = transmit,
    .work = work,
    .resume = resume,
    .reconnect = reconnect,
    .audio = audio,
    .status = status,
};
