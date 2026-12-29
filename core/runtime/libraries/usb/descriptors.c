/* SPDX-License-Identifier: GPL-3.0-only */

/* The descriptors of a USB function: checks its blob and builds the ones the
 * host reads. */

#include "function.h"

struct endpoint *function_endpoint(u32 address)
{
    for (u32 i = 0; i < usb_function.endpoints; i++)
        if (usb_function.ep[i].address == address)
            return usb_function.ep + i;
    return NULL;
}

static int string_ok(const struct rv_usb_function *fn, u32 index)
{
    return !index || (index >= RV_USB_STRING_FIRST &&
                      index < RV_USB_STRING_FIRST + (u32)fn->string_count);
}

/* Walks the blob once: the endpoints, the interfaces and their alternates,
 * and the interface that carries iso OUT. 0 for a blob outside the limits
 * of rv_usb.h. */
int function_parse(const struct rv_usb_function *fn)
{
    const uint8_t *d = fn->descriptors;
    u32 bytes = fn->descriptor_bytes, interface = 0, alternate = 0;
    int seen_interface = 0;
    usb_function.endpoints = usb_function.interfaces = usb_function.has_iad = 0;
    usb_function.iso_interface = 0xff;
    usb_function.iso_alternates = 0;
    for (u32 i = 0; i < RV_USB_INTERFACES; i++)
        usb_function.max_alternate[i] = 0;
    for (u32 at = 0; at < bytes;) {
        u32 length = d[at];
        if (length < 2 || at + length > bytes)
            return 0;
        const uint8_t *x = d + at;
        u32 kind = x[1];
        if ((kind == 11 && length != 8) || (kind == 4 && length != 9) ||
            (kind == 5 && length != 7 && length != 9) || kind < 4 || kind == 6 ||
            kind == 7)
            return 0;
        if (kind == 11) {
            usb_function.has_iad = 1;
            if (!string_ok(fn, x[7]))
                return 0;
        } else if (kind == 4) {
            interface = x[2];
            alternate = x[3];
            if (interface >= RV_USB_INTERFACES || alternate > 7 || !string_ok(fn, x[8]))
                return 0;
            seen_interface = 1;
            if (interface + 1u > usb_function.interfaces)
                usb_function.interfaces = interface + 1;
            if (alternate > usb_function.max_alternate[interface])
                usb_function.max_alternate[interface] = alternate;
        } else if (kind == 5) {
            u32 address = x[2], type = x[3] & 3, packet = x[4] | x[5] << 8;
            int fits =
                (address == RV_USB_ENDPOINT_02 && type != 0) ||
                (address == RV_USB_ENDPOINT_83 && (type == BULK || type == INTERRUPT));
            u32 largest = type == BULK ? 512 : type == ISO ? ISO_PACKET_MAX : 64;
            if (!seen_interface || !fits || !packet || packet > largest ||
                (type == ISO && x[6] != 4))
                return 0;
            struct endpoint *e = function_endpoint(address);
            if (e && (e->type != type || e->max_packet != packet))
                return 0;
            if (!e) {
                e = usb_function.ep + usb_function.endpoints++;
                *e = (struct endpoint){address, type, x[6], packet, NULL, NULL, -1, 0};
            }
            if (type == ISO) {
                if (usb_function.iso_interface != 0xff &&
                    usb_function.iso_interface != interface)
                    return 0;
                usb_function.iso_interface = interface;
                usb_function.iso_alternates |= 1u << alternate;
                usb_function.iso_packet = packet;
            }
        }
        at += length;
    }
    /* The USB interrupt writes through the ring. */
    const struct rv_pcm_ring *r = fn->iso_ring;
    return usb_function.interfaces && (usb_function.iso_interface == 0xff ||
                                       (r && r->frames && !(r->size & (r->size - 1)) &&
                                        r->size * 4 >= usb_function.iso_packet));
}

/* The configuration descriptor at `high` speed, as `kind` (2 or 7). */
PATCH_ARM u32 function_configuration(uint8_t *out, int high, u32 kind)
{
    u32 total = 9 + usb_function.fn->descriptor_bytes;
    const uint8_t head[9] = {9, kind, total & 255, total >> 8, usb_function.interfaces,
                             1, 0,    0x80,        250};
    for (u32 i = 0; i < 9; i++)
        out[i] = head[i];
    const uint8_t *d = usb_function.fn->descriptors;
    for (u32 i = 0; i < usb_function.fn->descriptor_bytes; i++)
        out[9 + i] = d[i];
    if (high)
        return total;
    for (u32 at = 9; at < total; at += out[at]) {
        uint8_t *x = out + at;
        if (x[1] != 5)
            continue;
        u32 type = x[3] & 3, n = x[6];
        if (type == BULK) {
            x[4] = 64;
            x[5] = 0;
        } else if (type == INTERRUPT) {
            u32 frames = n > 4 ? 1u << (n - 4) : 1;
            x[6] = frames > 255 ? 255 : frames;
        } else if (type == ISO) {
            x[6] = n > 4 ? n - 3 : 1;
        }
    }
    return total;
}

/* An ASCII string as a string descriptor. */
PATCH_ARM u32 function_string(uint8_t *out, const char *text)
{
    u32 n = 0;
    while (text[n] && n < 126)
        n++;
    out[0] = 2 + 2 * n;
    out[1] = 3;
    for (u32 i = 0; i < n; i++) {
        out[2 + 2 * i] = (uint8_t)text[i];
        out[3 + 2 * i] = 0;
    }
    return out[0];
}
