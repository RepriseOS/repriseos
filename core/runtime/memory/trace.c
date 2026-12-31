/* SPDX-License-Identifier: GPL-3.0-only */

/* The memory trace of a build with --trace: who took and gave back memory, what
 * loaded and why, in the order it happened. A record is written with the
 * interrupts masked, and nothing here allocates, waits or formats a text. The
 * ring keeps the newest records and counts all of them, so a reader knows how
 * many it lost. Its counters go on when the ring wraps. */

#include "runtime/internal.h"

#ifdef RVX_COST_TRACE
#include "osos.h"
#include "rv_api.h"

enum { RECORDS = 1024 }; /* a power of two */

struct record {
    u32 us;
    uint8_t kind, ui; /* on the UI task */
    uint16_t reserved;
    u32 owner, what, bytes, free;
};

/* tools/trace_memory.py finds it by `magic` and checks `format`. */
static struct {
    char magic[16];
    u32 format, records, record_bytes;
    u32 written;
    u32 least_free, least_at; /* the smallest free heap at a record, and its time */
    struct record ring[RECORDS];
} trace = {
    .magic = "RVX COST TRACE 1",
    .format = 1,
    .records = RECORDS,
    .record_bytes = sizeof(struct record),
    .least_free = UINT32_MAX,
};

void rvx_cost(enum rvx_cost_kind kind, const Pkg *p, u32 what, u32 bytes)
{
    u32 us = NATIVE_CALL(Clock_GetMicroseconds)(), left = rv_heap_free_bytes();
    uint8_t ui = (uint8_t)rvx_on_ui_task();
    u32 irq = rvx_lock();
    trace.ring[trace.written++ & (RECORDS - 1)] = (struct record){
        us, (uint8_t)kind, ui, 0, p ? p->owner : 0, what, bytes, left};
    if (left < trace.least_free) {
        trace.least_free = left;
        trace.least_at = us;
    }
    rvx_unlock(irq);
}
#endif
