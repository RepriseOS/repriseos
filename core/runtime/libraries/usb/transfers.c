/* SPDX-License-Identifier: GPL-3.0-only */

/* Bulk and interrupt transfers, and the worker task that submits them. */

#include "function.h"

/* Ends the endpoint's first transfer. rv_usb_close may free it once the
 * queue is empty: the fields are set under the lock, and `done` runs only
 * while the function is open. */
static void finish(struct endpoint *e, int result, u32 actual)
{
    u32 irq = cfw_rvx_lock();
    struct rv_usb_transfer *t = e->head;
    void (*done)(struct rv_usb_transfer *) = NULL;
    if (t) {
        e->head = t->link;
        if (!e->head)
            e->tail = NULL;
        done = t->done;
        t->result = (int16_t)result;
        t->actual = (uint16_t)actual;
        t->busy = 0;
    }
    e->slot = -1;
    cfw_rvx_unlock(irq);
    if (!done)
        return;
    const struct rv_usb_function *fn = function_enter();
    if (!fn)
        return;
    done(t);
    function_leave();
}

/* Ends the queued transfers with RV_NOT_BOUND. While the configuration
 * lasts, one the controller still holds waits for its slot to clear:
 * deactivate's endpoint release aborts it. */
static void fail_all(void)
{
    const uint8_t *slots = (const uint8_t *)ADDR_USBEndpointSlots;
    for (u32 i = 0; i < usb_function.endpoints; i++) {
        struct endpoint *e = usb_function.ep + i;
        while (e->head || e->slot >= 0) {
            if (usb_function.configured && e->slot >= 0 &&
                e->generation == usb_function.generation &&
                slots[e->slot * USBEndpointSlot_size + USBEndpointSlot_busy])
                break;
            finish(e, NOT_BOUND, 0);
        }
    }
}

PATCH_ARM int function_worker(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    for (;;) {
        int work = 0;
        for (u32 i = 0; i < usb_function.endpoints; i++)
            work |= usb_function.ep[i].slot >= 0 || usb_function.ep[i].head;
        if (work)
            NATIVE_CALL(Semaphore_WaitTimeout)(usb_function.work, 1);
        else
            NATIVE_CALL(Semaphore_Wait)(usb_function.work);
        if (!usb_function.configured || !usb_function.fn) {
            fail_all();
            continue;
        }
        u32 generation = usb_function.generation;
        for (u32 i = 0; i < usb_function.endpoints; i++) {
            struct endpoint *e = usb_function.ep + i;
            struct rv_usb_transfer *t = e->head;
            if (!t)
                continue;
            int in = e->address & 0x80;
            if (e->slot < 0) {
                u32 slot = 0;
                if (in)
                    clean(t->data, t->bytes);
                else
                    invalidate(t->data, t->bytes);
                int result = NATIVE_CALL(USB_SubmitTransfer)(
                    usb_function.device, e->address, t->data, t->bytes, &slot, 1);
                if (result < 0) {
                    finish(e, CONFLICT, 0);
                } else {
                    e->generation = generation;
                    e->slot = (int)slot;
                }
                continue;
            }
            if (e->generation != usb_function.generation) {
                finish(e, NOT_BOUND, 0); /* a bus reset aborted it */
                continue;
            }
            const uint8_t *slots = (const uint8_t *)ADDR_USBEndpointSlots;
            if (slots[e->slot * USBEndpointSlot_size + USBEndpointSlot_busy])
                continue;
            u32 residual = 0;
            int status =
                NATIVE_CALL(USB_WaitTransfer)(usb_function.device, e->slot, &residual);
            if (!in)
                invalidate(t->data, t->bytes);
            finish(e, status < 0 ? CONFLICT : OK,
                   t->bytes > residual ? t->bytes - residual : 0);
        }
    }
    return 0;
}

int rv_usb_submit(rv_extension_handle self, struct rv_usb_transfer *t)
{
    if (!self || (Pkg *)self != usb_function.owner)
        return NOT_BOUND;
    struct endpoint *e = t ? function_endpoint(t->endpoint) : NULL;
    int out = e && !(e->address & 0x80);
    /* The controller writes whole packets: a shorter OUT buffer overruns. */
    if (!e || e->type == ISO || !t->bytes || !t->data ||
        ((u32)t->data & (out ? RV_USB_LINE - 1 : 3)) ||
        (out && ((t->bytes & (RV_USB_LINE - 1)) || t->bytes % e->max_packet)) ||
        t->bytes > RV_USB_TRANSFER_BYTES)
        return BAD_ARGUMENT;
    u32 irq = cfw_rvx_lock();
    int result = !usb_function.configured || !usb_function.work ? NOT_BOUND
                 : t->busy                                      ? CONFLICT
                                                                : OK;
    if (result == OK) {
        t->busy = 1;
        t->link = NULL;
        if (e->tail)
            e->tail->link = t;
        else
            e->head = t;
        e->tail = t;
    }
    cfw_rvx_unlock(irq);
    if (result == OK)
        NATIVE_CALL(Semaphore_Post)(usb_function.work);
    return result;
}
