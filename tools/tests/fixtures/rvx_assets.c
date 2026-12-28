/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdlib.h>
#include "../../../core/runtime/loader/assets.h"

struct rvx_package {
    int id;
};

int main(void)
{
    assert(bitmap_room(BITMAP_RESERVE, 0));
    assert(!bitmap_room(BITMAP_RESERVE - 1, 0));
    assert(bitmap_room(BITMAP_RESERVE + 4096, 4096));
    assert(!bitmap_room(BITMAP_RESERVE + 4095, 4096));
    assert(!bitmap_room(BITMAP_RESERVE, UINT32_MAX));

    struct entry e = {.name = 7, .kind = 2, .stored = 13, .size = 20000, .codec = 1};
    assert(!bitmap_cost(&e)); /* always */
    e.preload = 2;
    assert(!bitmap_cost(&e)); /* never */
    e.preload = 1;
    e.kind = 1;
    assert(!bitmap_cost(&e));
    e.kind = 2;
    e.stored = BITMAP_LIMIT + 1;
    assert(!bitmap_cost(&e));
    e.stored = 0;
    assert(!bitmap_cost(&e));
    e.stored = 13;
    uint32_t step = bitmap_cost(&e);
    assert(step >= sizeof(struct stored_bitmap) + 13 && !(step & 7));

    struct rvx_package a = {1}, b = {2};
    struct bitmap_cache *cache = calloc(1, sizeof *cache + 2 * step);
    assert(cache);
    struct stored_bitmap *core = (void *)cache->data;
    struct stored_bitmap *icon = (void *)(cache->data + step);
    core->entry = icon->entry = e;
    icon->pkg = &a;
    icon->data[e.stored - 1] = 42;
    cache->used = 2 * step;
    assert(bitmap_find(cache, NULL, 7, 0) == core);
    assert(bitmap_find(cache, &a, 7, 0)->data[12] == 42);
    assert(!bitmap_find(cache, &a, 8, 0));
    assert(!bitmap_find(cache, &b, 7, 0));
    free(cache);
    return 0;
}
