/* SPDX-License-Identifier: GPL-3.0-only */
#include "rv_accessory.h"
#include "rv_api.h"

/* Sends every iAP1 frame of lingo 40 with a one-byte length on the dock's
 * serial pins back. The other frames go to Apple's iAP, which answers them as
 * usual. An extension for a real accessory builds its answers with their own
 * checksums. */

static rv_extension_handle self;
static struct rv_accessory *session;

/* Accessory task: the frame is valid during the call, so the send copies it. */
static void on_received(void *arg, const uint8_t *data, uint32_t bytes)
{
    (void)arg;
    if (bytes <= 1024)
        rv_accessory_send(self, session, data, bytes, 0);
}

static const struct rv_accessory_callbacks callbacks = {
    .struct_size = sizeof callbacks,
    .received = on_received,
};

/* Rate 0: Apple's autobaud locks on the accessory's first FF. */
static const struct rv_accessory_config config = {
    .struct_size = sizeof config,
    .transport = RV_ACCESSORY_SERIAL,
    .identity = RV_ACCESSORY_IDENTITY_IPOD,
    /* FF 55, any length byte, lingo 40. */
    .claims = {{.length = 4,
                .prefix = {0xff, 0x55, 0x00, 0x40},
                .mask = {0xff, 0xff, 0x00, 0xff}}},
};

static void unload(void)
{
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
    if (rv_accessory_capabilities() & RV_ACCESSORY_HAS_SERIAL)
        rv_accessory_open(self, &config, &callbacks, NULL, &session);
    return &extension;
}
