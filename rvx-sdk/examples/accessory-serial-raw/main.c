/* SPDX-License-Identifier: GPL-3.0-only */
#include "rv_accessory.h"
#include "rv_api.h"

/* Holds the dock's serial pins at 115200 bits per second, 8N1, and sends
 * every byte back. At the start of each connection it sends "ready". The
 * accessory supply stays on, so a small device on the dock runs from it.
 * Apple's iAP is off the pins while the session is open. */

static rv_extension_handle self;
static struct rv_accessory *session;

/* The bytes that wait for a send. The callbacks run on one task, so they
 * need no lock. */
static uint8_t waiting[4096];
static uint32_t first, count;
static int sending;

static void send_next(void)
{
    uint32_t n = sizeof waiting - first;
    if (n > count)
        n = count;
    if (n > 1024)
        n = 1024;
    if (sending || !n || rv_accessory_send(self, session, waiting + first, n, 0) != RV_OK)
        return;
    sending = 1;
    first = (first + n) % sizeof waiting;
    count -= n;
}

/* Bytes past the buffer's end are lost. */
static void echo(const uint8_t *data, uint32_t bytes)
{
    for (uint32_t i = 0; i < bytes && count < sizeof waiting; i++)
        waiting[(first + count++) % sizeof waiting] = data[i];
    send_next();
}

static void on_event(void *arg, enum rv_accessory_event event, uint32_t value)
{
    (void)arg;
    (void)value;
    count = 0;
    if (event == RV_ACCESSORY_ACTIVE)
        echo((const uint8_t *)"ready\r\n", 7);
}

static void on_received(void *arg, const uint8_t *data, uint32_t bytes)
{
    (void)arg;
    echo(data, bytes);
}

static void on_sent(void *arg, uint32_t token, int result)
{
    (void)arg;
    (void)token;
    (void)result;
    sending = 0;
    send_next();
}

static const struct rv_accessory_callbacks callbacks = {
    .struct_size = sizeof callbacks,
    .event = on_event,
    .received = on_received,
    .sent = on_sent,
};

static const struct rv_accessory_config config = {
    .struct_size = sizeof config,
    .transport = RV_ACCESSORY_SERIAL_RAW,
    .identity = RV_ACCESSORY_IDENTITY_IPOD,
    .serial = {.rate = 115200, .format = RV_ACCESSORY_SERIAL_8N1},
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
    if (rv_accessory_capabilities() & RV_ACCESSORY_HAS_SERIAL_RAW)
        rv_accessory_open(self, &config, &callbacks, NULL, &session);
    return &extension;
}
