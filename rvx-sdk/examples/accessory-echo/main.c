/* SPDX-License-Identifier: GPL-3.0-only */
#include "rv_accessory.h"
#include "rv_api.h"

/* Echoes every message that starts with FF 5A, the iAP2 link packet start,
 * and switches digital audio on while the HID interface is active. A real
 * iAP2 extension answers the link's SYN with its own parameters. */

static rv_extension_handle self;
static struct rv_accessory *session;
static struct rv_timer *poll;
static volatile int active;
static int audio;

static void on_event(void *arg, enum rv_accessory_event event, uint32_t value)
{
    (void)arg;
    (void)value;
    active = event == RV_ACCESSORY_ACTIVE;
}

/* Accessory task: the message is valid during the call, so the send copies it. */
static void on_received(void *arg, const uint8_t *data, uint32_t bytes)
{
    (void)arg;
    rv_accessory_send(self, session, data, bytes > 1024 ? 1024 : bytes, 0);
}

static void on_sent(void *arg, uint32_t token, int result)
{
    (void)arg;
    (void)token;
    (void)result;
}

static const struct rv_accessory_callbacks callbacks = {on_event, on_received, on_sent, NULL};

static const struct rv_accessory_config config = {
    .struct_size = sizeof config,
    .transport = RV_ACCESSORY_USB_HID,
    .identity = RV_ACCESSORY_IDENTITY_IPOD,
    .flags = RV_ACCESSORY_CLAIM_TX,
    .claims = {{.length = 2, .prefix = {0xff, 0x5a}, .mask = {0xff, 0xff}}},
};

/* UI task: digital audio follows the interface. */
static void tick(void *arg)
{
    (void)arg;
    if (active != audio && rv_accessory_audio(self, session, active, 44100) == RV_OK)
        audio = active;
}

static void unload(void)
{
    if (poll)
        rv_timer_stop(self, poll);
    if (session)
        rv_accessory_close(self, session);
}

static const struct rv_descriptor extension = {
    .size = sizeof extension,
    .unload = unload,
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    if (rv_accessory_open(self, &config, &callbacks, NULL, &session) == RV_OK)
        poll = rv_timer_start(self, 100, 1, tick, NULL);
    return &extension;
}
