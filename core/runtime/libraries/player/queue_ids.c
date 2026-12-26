/* SPDX-License-Identifier: GPL-3.0-only */

/* A set of entry ids as ascending ranges. Apple counts entry ids upwards, so a
 * new id is the highest one. */

#include "player_queue.h"

#define FIRST_CAPACITY 8

int player_ids_has(const struct player_ids *ids, uint32_t id)
{
    uint32_t low = 0, high = ids->count;
    while (low < high) {
        uint32_t middle = low + (high - low) / 2;
        if (ids->ranges[middle].last < id)
            low = middle + 1;
        else
            high = middle;
    }
    return low < ids->count && ids->ranges[low].first <= id;
}

int player_ids_add(struct player_ids *ids, uint32_t id,
                   void *(*resize)(void *block, uint32_t bytes))
{
    if (ids->count && ids->ranges[ids->count - 1].last + 1 == id) {
        ids->ranges[ids->count - 1].last = id;
        return 1;
    }
    if (ids->count == ids->capacity) {
        uint32_t capacity = ids->capacity ? ids->capacity * 2 : FIRST_CAPACITY;
        struct player_id_range *ranges =
            resize(ids->ranges, capacity * (uint32_t)sizeof *ranges);
        if (!ranges)
            return 0;
        ids->ranges = ranges;
        ids->capacity = capacity;
    }
    ids->ranges[ids->count++] = (struct player_id_range){id, id};
    return 1;
}

void player_ids_clear(struct player_ids *ids,
                      void *(*resize)(void *block, uint32_t bytes))
{
    if (ids->ranges)
        resize(ids->ranges, 0);
    ids->ranges = NULL;
    ids->count = ids->capacity = 0;
}
