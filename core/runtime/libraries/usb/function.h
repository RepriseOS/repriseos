/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

/* The open USB function, shared by the files of this library. */

#include "runtime/internal.h"
#include "osos.h"
#include "resident/patch.h"
#include "runtime/hooks/core_sites.h"
#include "rv_usb.h"
#include "rv_sites.h"
#include "osos-2.0.5.h"

enum {
    ENDPOINTS = 2,
    ISO = 1,
    BULK = 2,
    INTERRUPT = 3,
    ISO_PACKET_MAX = 1023, /* the largest full-speed packet */
};

/* A receive buffer: one packet, in whole cache lines. */
#define RX_STRIDE ((usb_function.iso_packet + 31u) & ~31u)

struct endpoint {
    uint8_t address, type, interval;
    uint16_t max_packet;
    struct rv_usb_transfer *head, *tail;
    int slot;       /* Apple's slot of the transfer in flight, -1 for none */
    u32 generation; /* the configuration the transfer in flight went out on */
};

extern struct usb_function {
    Pkg *owner;
    const struct rv_usb_function *fn;
    void *arg;
    struct endpoint ep[ENDPOINTS];
    uint8_t endpoints, interfaces, has_iad;
    uint8_t iso_interface;  /* the interface whose alternates carry iso OUT */
    uint8_t iso_alternates; /* bit n: alternate n carries it */
    uint8_t max_alternate[RV_USB_INTERFACES], alternate[RV_USB_INTERFACES];
    volatile uint8_t callers; /* callbacks running in the function's code */
    volatile uint8_t configured, pending, active, streaming, high_speed, release_rx;
    uint8_t armed, idle_ticks;
    uint16_t iso_packet;
    u32 parity; /* SETEVEN or SETODD for the next packet */
    volatile u32 packets, last_packets;
    volatile u32 generation; /* counts deactivations */
    uint8_t *device;
    uint8_t *rx; /* two RX_STRIDE buffers */
    void *raw_rx;
    void *work, *task; /* the worker's semaphore and task */
} usb_function;

/* The function for a callback, NULL when it closed. Each other result needs
 * one function_leave. */
PATCH_ARM const struct rv_usb_function *function_enter(void);
PATCH_ARM void function_leave(void);

/* descriptors.c */
struct endpoint *function_endpoint(u32 address);
int function_parse(const struct rv_usb_function *fn);
PATCH_ARM u32 function_configuration(uint8_t *out, int high, u32 kind);
PATCH_ARM u32 function_string(uint8_t *out, const char *text);

/* iso.c */
/* Takes packets from now on. Runs under the lock, with receive buffers. */
PATCH_ARM void iso_start(void);
PATCH_ARM void iso_disarm(void);
PATCH_ARM void iso_interrupt(void (*apple)(void));
void iso_tick(void);

/* transfers.c */
PATCH_ARM int function_worker(int argc, char **argv);

static inline PATCH_ARM void invalidate(const void *data, u32 bytes)
{
    for (u32 a = (u32)data & ~31u; a < (u32)data + bytes; a += 32)
        __asm__ volatile("mcr p15, 0, %0, c7, c6, 1" ::"r"(a) : "memory");
}

/* Writes the cache lines of `data` back, then drains the write buffer. */
static inline PATCH_ARM void clean(const void *data, u32 bytes)
{
    for (u32 a = (u32)data & ~31u; a < (u32)data + bytes; a += 32)
        __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" ::"r"(a) : "memory");
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" ::"r"(0) : "memory");
}
