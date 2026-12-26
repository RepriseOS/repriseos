/* SPDX-License-Identifier: GPL-3.0-only */
#include "track_ring.h"
#include "rv_api.h"
#include <stddef.h>

/* Before each record in the ring: its size with this word, a multiple of 4,
 * and the size of its texts. */
struct entry {
    uint16_t bytes, text_bytes;
};

_Static_assert(sizeof(struct entry) + sizeof(struct rv_track_ended) +
                       RV_TRACK_TEXTS_BYTES + 3 <=
                   TRACK_RING_MIN,
               "the smallest ring holds the longest record");

/* The runtime has no memcpy. */
static void put(struct track_ring *ring, uint32_t at, const void *from, uint32_t bytes)
{
    for (uint32_t i = 0; i < bytes; i++)
        ring->data[(at + i) & (ring->bytes - 1)] = ((const uint8_t *)from)[i];
}

static void get(const struct track_ring *ring, uint32_t at, void *to, uint32_t bytes)
{
    for (uint32_t i = 0; i < bytes; i++)
        ((uint8_t *)to)[i] = ring->data[(at + i) & (ring->bytes - 1)];
}

void track_ring_set(struct track_ring *ring, void *data, uint32_t bytes)
{
    ring->data = data;
    ring->bytes = bytes;
    ring->head = ring->tail = 0;
    ring->first = ring->next;
}

void track_ring_push(struct track_ring *ring, struct rv_track_ended *record,
                     const char *const text[RV_TRACK_TEXT_COUNT],
                     const uint8_t lengths[RV_TRACK_TEXT_COUNT])
{
    if (!ring->data) {
        ring->first = ++ring->next;
        return;
    }
    struct entry entry = {0, 0}, oldest;
    record->size = sizeof *record;
    for (uint32_t i = 0; i < RV_TRACK_TEXT_COUNT; i++) {
        record->text[i] = entry.text_bytes;
        entry.text_bytes += lengths[i] + 1;
    }
    entry.bytes = (sizeof entry + sizeof *record + entry.text_bytes + 3) & ~3u;
    while (ring->bytes - (ring->head - ring->tail) < entry.bytes) {
        get(ring, ring->tail, &oldest, sizeof oldest);
        ring->tail += oldest.bytes;
        ring->first++;
    }
    uint32_t at = ring->head;
    put(ring, at, &entry, sizeof entry);
    put(ring, at + sizeof entry, record, sizeof *record);
    at += sizeof entry + sizeof *record;
    for (uint32_t i = 0; i < RV_TRACK_TEXT_COUNT; i++) {
        put(ring, at, text[i] ? text[i] : "", lengths[i]);
        put(ring, at + lengths[i], "", 1);
        at += lengths[i] + 1;
    }
    ring->head += entry.bytes;
    ring->next++;
}

int track_ring_read(const struct track_ring *ring, uint32_t *reader,
                    struct rv_track_ended *out, char *text, uint32_t capacity,
                    uint32_t *lost)
{
    uint32_t missed = ring->first - *reader;
    if ((int32_t)missed > 0) {
        *lost += missed;
        *reader = ring->first;
    }
    if (*reader == ring->next)
        return RV_NOT_FOUND;
    struct entry entry;
    uint32_t at = ring->tail;
    for (uint32_t i = ring->first;; i++) {
        get(ring, at, &entry, sizeof entry);
        if (i == *reader)
            break;
        at += entry.bytes;
    }
    if (capacity < entry.text_bytes)
        return RV_BAD_ARGUMENT;
    uint32_t bytes = out->size < sizeof *out ? out->size : sizeof *out;
    get(ring, at + sizeof entry, out, bytes);
    out->size = bytes;
    get(ring, at + sizeof entry + sizeof *out, text, entry.text_bytes);
    ++*reader;
    return RV_OK;
}
