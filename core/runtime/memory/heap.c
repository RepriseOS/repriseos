/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/ui/screen.h"
#include "resident/string_equal.h"
#include "osos.h"
#include "runtime/runtime.h"
#include "runtime/host.h"

/* A block an extension holds: linked both ways on its owner's list, so a free
 * unlinks it without a walk, 16 bytes so the data stays 8-byte aligned. */
struct rvx_block {
    struct rvx_block *next, **link;
    Pkg *owner;
    u32 bytes;
};

static struct rvx_block *core_heap; /* the blocks of the runtime's own screens */
static u32 core_bytes;              /* the heap those blocks take */
static volatile uint8_t over;       /* an extension took more than its limit */

/* The heap an Apple block of `bytes` takes: the size rounded to words, an
 * 8-byte header, rounded to 8, at least 16. */
static u32 heap_cost(u32 bytes)
{
    u32 block = (((bytes + 3) & ~3u) + 8 + 7) & ~7u;
    return block < 16 ? 16 : block;
}

/* Masked: an extension may allocate and free on the USB task. */
void rvx_count_alloc(Pkg *p, u32 bytes)
{
    u32 irq = rvx_lock();
    if (!p) {
        core_bytes += heap_cost(bytes);
    } else {
        if ((p->live += heap_cost(bytes)) > p->peak)
            p->peak = p->live;
        if (p->memory && p->live > p->memory && !p->memory_told)
            over = 1;
    }
    rvx_unlock(irq);
    rvx_cost(RVX_COST_ALLOC, p, (uintptr_t)__builtin_return_address(0), heap_cost(bytes));
}

/* The log takes memory and a lock, so the count above leaves the warning to the UI
 * task. While logging is off it waits for the next allocation over the limit. */
void rvx_memory_tick(void)
{
    if (!over)
        return;
    over = 0;
    for (Pkg *p = rvx_packages; p; p = p->next)
        if (p->memory && p->peak > p->memory && !p->memory_told)
            p->memory_told =
                rv_log_warn((rv_extension_handle)p,
                            "used %u KB of memory, the manifest says %u KB",
                            (unsigned)((p->peak + 1023) >> 10),
                            (unsigned)(p->memory >> 10)) != 0;
}

void rvx_count_free(Pkg *p, u32 bytes)
{
    u32 irq = rvx_lock();
    *(p ? &p->live : &core_bytes) -= heap_cost(bytes);
    rvx_unlock(irq);
    rvx_cost(RVX_COST_FREE, p, (uintptr_t)__builtin_return_address(0), heap_cost(bytes));
}

extern const uint8_t __rvx_boot_start[];

u32 rvx_kept_bytes(void)
{
    return __rvx_boot_start - (const uint8_t *)&rvx_exports;
}

u32 rvx_core_bytes(void)
{
    return heap_cost(rvx_kept_bytes()) + core_bytes;
}

void *rvx_alloc(Pkg *p, u32 bytes)
{
    struct rvx_block **heap = p ? &p->heap : &core_heap;
    if (bytes > 0x7ffffff0)
        return NULL;
    rvx_trim_bitmaps(sizeof(struct rvx_block) + bytes);
    struct rvx_block *b = osos_import_alloc(sizeof *b + bytes);
    if (!b && rvx_trim_bitmaps(UINT32_MAX))
        b = osos_import_alloc(sizeof *b + bytes);
    if (!b)
        return NULL;
    b->owner = p;
    b->bytes = bytes;
    rvx_count_alloc(p, sizeof *b + bytes);
    /* Masked: an extension may allocate and free on the USB task. */
    u32 irq = rvx_lock();
    b->next = *heap;
    b->link = heap;
    if (b->next)
        b->next->link = &b->next;
    *heap = b;
    rvx_unlock(irq);
    return b + 1;
}

void rvx_free(Pkg *p, void *data)
{
    struct rvx_block *b = data ? (struct rvx_block *)data - 1 : NULL;
    if (!b || b->owner != p || !b->link)
        return;
    u32 irq = rvx_lock();
    *b->link = b->next;
    if (b->next)
        b->next->link = b->link;
    b->link = NULL;
    rvx_unlock(irq);
    if (p) {
        rvx_forget_colors(p, data, b->bytes);
        rvx_forget_provider(p, data, b->bytes);
        rvx_forget_reload(p, data, b->bytes);
    }
    rvx_count_free(p, sizeof *b + b->bytes);
    osos_import_free(b);
}

void rvx_free_all(Pkg *p)
{
    while (p->heap)
        rvx_free(p, p->heap + 1);
}
