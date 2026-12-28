/* SPDX-License-Identifier: GPL-3.0-only */

/* Iso OUT: endpoint 2's packets go from the controller into the function's ring. */

#include "function.h"

enum {
    /* Endpoint 2 OUT registers of the DWC2 controller. */
    DAINT = USBControllerRegisters_daint,
    DOEPCTL = USBControllerRegisters_doepctl0 +
        2 * USBControllerRegisters_endpoint_stride,
    DOEPINT = USBControllerRegisters_doepint0 +
        2 * USBControllerRegisters_endpoint_stride,
    DOEPTSIZ = USBControllerRegisters_doeptsiz0 +
        2 * USBControllerRegisters_endpoint_stride,
    DOEPDMA = USBControllerRegisters_doepdma0 +
        2 * USBControllerRegisters_endpoint_stride,
    XFER_DONE = 1,
    EP_DISABLED = 2,
    STALL_TICKS = 2, /* watchdog ticks without a packet before a restart */
};

#define EPENA (1u << 31)
#define EPDIS (1u << 30)
#define SETODD (1u << 29)
#define SETEVEN (1u << 28)
#define SNAK (1u << 27)
#define CNAK (1u << 26)
#define ODD_FRAME (1u << 16)
#define REG(offset) (*(volatile u32 *)(ADDR_USBController_Registers + (offset)))
#define BARRIER() __asm__ volatile("" ::: "memory")

/* Arms the next receive buffer for frame parity `usb_function.parity`. At
 * high speed the endpoint is served every eighth microframe and the host
 * keeps its phase, so the parity stays. At full speed it is served every
 * frame, so the parity alternates. The watchdog flips it when the host's
 * phase is the other one. */
static PATCH_ARM void iso_arm(void)
{
    usb_function.armed ^= 1;
    REG(DOEPDMA) = (u32)(usb_function.rx + usb_function.armed * RX_STRIDE) & 0x7fffffff;
    REG(DOEPTSIZ) = 1u << 19 | usb_function.iso_packet;
    REG(DOEPCTL) |= EPENA | CNAK | usb_function.parity;
}

PATCH_ARM void iso_start(void)
{
    invalidate(usb_function.rx, 2 * RX_STRIDE);
    usb_function.last_packets = usb_function.packets;
    usb_function.idle_ticks = 0;
    usb_function.parity = SETEVEN;
    usb_function.streaming = 1;
    iso_arm();
}

static PATCH_ARM u32 other(u32 parity)
{
    return parity == SETEVEN ? SETODD : SETEVEN;
}

/* Disables endpoint 2 and waits a bounded while for the controller. */
PATCH_ARM void iso_disarm(void)
{
    if (!(REG(DOEPCTL) & EPENA))
        return;
    REG(DOEPCTL) |= EPDIS | SNAK;
    for (u32 i = 0; i < 1000 && (REG(DOEPCTL) & EPENA); i++)
        ;
    REG(DOEPINT) = EP_DISABLED;
}

/* A packet that finds the ring short of room is dropped whole. */
static PATCH_ARM void receive(u32 bytes)
{
    struct rv_pcm_ring *r = usb_function.fn ? usb_function.fn->iso_ring : NULL;
    if (!r)
        return;
    const uint32_t *frames =
        (const uint32_t *)(usb_function.rx + usb_function.armed * RX_STRIDE);
    invalidate(frames, bytes);
    u32 head = r->head, room = r->size - (head - r->tail), n = bytes / 4;
    if (n > room)
        return;
    for (u32 i = 0; i < n; i++)
        r->frames[(head + i) & (r->size - 1)] = frames[i];
    BARRIER();
    r->head = head + n;
}

/* Interrupt context, IRQs masked: takes endpoint 2's packet before Apple's
 * handler sees it. */
PATCH_ARM void iso_interrupt(void (*apple)(void))
{
    if (usb_function.streaming && (REG(DAINT) & 1u << (16 + 2))) {
        u32 status = REG(DOEPINT);
        REG(DOEPINT) = status;
        if (status & XFER_DONE) {
            usb_function.packets++;
            receive(usb_function.iso_packet - (REG(DOEPTSIZ) & 0x7ffff));
            if (!usb_function.high_speed)
                usb_function.parity = other(usb_function.parity);
            iso_arm();
        }
    }
    if (apple)
        apple();
}

/* UI task, every 100 ms of a function connection. An endpoint that lost its
 * interrupt, or that waits on the other frame parity, takes no packets:
 * after STALL_TICKS ticks without one the tick disables it and arms it for
 * the other parity. A disable the controller has yet to finish waits for
 * the next tick. */
void iso_tick(void)
{
    u32 irq = cfw_rvx_lock();
    if (usb_function.streaming && usb_function.rx && !(REG(DOEPINT) & XFER_DONE)) {
        if (usb_function.packets != usb_function.last_packets) {
            usb_function.last_packets = usb_function.packets;
            usb_function.idle_ticks = 0;
        } else if (++usb_function.idle_ticks >= STALL_TICKS) {
            iso_disarm();
            if (!(REG(DOEPCTL) & EPENA) && !(REG(DOEPINT) & XFER_DONE)) {
                usb_function.idle_ticks = 0;
                usb_function.parity = other(usb_function.parity);
                iso_arm();
            }
        }
    }
    cfw_rvx_unlock(irq);
}
