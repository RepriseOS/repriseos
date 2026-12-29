/* SPDX-License-Identifier: GPL-3.0-only */

/* The records of ended tracks, oldest first, in one block of memory. A record
 * takes the room its texts need. A new record drops the oldest ones when the
 * block is full. Each reader keeps the number of the record it reads next, so
 * several readers see every record. Every call runs under the events lock. */

#ifndef TRACK_RING_H
#define TRACK_RING_H
#include "rv_events.h"

enum { TRACK_RING_MIN = 2048 }; /* holds the longest record */

struct track_ring {
    uint8_t *data;
    uint32_t bytes;       /* a power of two */
    uint32_t head, tail;  /* byte counts that wrap; masked they index `data` */
    uint32_t first, next; /* the number of the oldest record and of the next one */
};

/* Uses `data`, or drops the records for NULL. The numbers go on. */
void track_ring_set(struct track_ring *ring, void *data, uint32_t bytes);
/* Stores the record; `lengths` are without the NUL and below RV_TRACK_TEXT_MAX.
 * Without memory the record only takes a number and counts as lost. */
void track_ring_push(struct track_ring *ring, struct rv_track_ended *record,
                     const char *const text[RV_TRACK_TEXT_COUNT],
                     const uint8_t lengths[RV_TRACK_TEXT_COUNT]);
/* Copies the reader's next record and moves the reader on. Adds the records
 * that were dropped before the reader saw them to *lost. RV_NOT_FOUND without
 * a record. RV_BAD_ARGUMENT when `capacity` is too small: the record stays. */
int track_ring_read(const struct track_ring *ring, uint32_t *reader,
                    struct rv_track_ended *out, char *text, uint32_t capacity,
                    uint32_t *lost);

#endif
