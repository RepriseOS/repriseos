/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include <stddef.h>
#include <stdint.h>

struct entry {
    uint32_t name;
    uint8_t kind, codec, preload, reserved;
    uint32_t offset, stored, size;
};

/* Immutable once published at boot. Store compressed bytes so a provider can
 * still adjust each caller's private, decoded copy. */
struct stored_bitmap {
    const struct rvx_package *pkg;
    struct entry entry;
    uint8_t data[];
};

enum {
    BITMAP_BUDGET = 96 * 1024,
    BITMAP_LIMIT = 16 * 1024,
    BITMAP_RESERVE = 1024 * 1024,
};

static inline int bitmap_room(uint32_t available, uint32_t request)
{
    return available >= request && available - request >= BITMAP_RESERVE;
}

static inline uint32_t bitmap_cost(const struct entry *e)
{
    if (e->kind != 2 || e->preload != 1 || !e->stored || e->stored > BITMAP_LIMIT)
        return 0;
    return (sizeof(struct stored_bitmap) + e->stored + 7) & ~7u;
}

struct bitmap_cache {
    uint32_t used, readers;
    uint8_t data[];
};

static inline const struct stored_bitmap *
bitmap_find(const struct bitmap_cache *cache, const struct rvx_package *pkg,
            uint32_t name)
{
    for (uint32_t at = 0; at < cache->used;) {
        const struct stored_bitmap *b = (const void *)(cache->data + at);
        if (b->pkg == pkg && b->entry.name == name)
            return b;
        at += bitmap_cost(&b->entry);
    }
    return NULL;
}
