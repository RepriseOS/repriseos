/* SPDX-License-Identifier: GPL-3.0-only */

/* The track ring alone. test_events.c runs this test. */

#include "rv_api.h"
#include "track_ring.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

void test_ring_wrap(void);

/* Random sizes with the counters next to their wrap, against a list. */
void test_ring_wrap(void)
{
    static uint32_t memory[TRACK_RING_MIN / 4];
    static uint32_t ids[5000];
    struct track_ring r = {.next = 0xfffffff0u};
    track_ring_set(&r, memory, sizeof memory);
    r.head = r.tail = 0xffffff00u;
    uint32_t reader = r.next, start = r.next, seen = 0, lost = 0;
    char big[256], text[RV_TRACK_TEXTS_BYTES];
    memset(big, 'y', sizeof big);
    srand(7);
    for (uint32_t i = 0; i < 5000; i++) {
        struct rv_track_ended e = {.persistent_id = {i, 0}};
        const char *texts[RV_TRACK_TEXT_COUNT];
        uint8_t lengths[RV_TRACK_TEXT_COUNT];
        for (int t = 0; t < RV_TRACK_TEXT_COUNT; t++) {
            texts[t] = big;
            lengths[t] = (uint8_t)(rand() % (i % 7 ? 20 : 256));
            ids[i] = ids[i] * 257 + lengths[t];
        }
        track_ring_push(&r, &e, texts, lengths);
        while (rand() % 3 == 0) {
            struct rv_track_ended out = {.size = sizeof out};
            int result = track_ring_read(&r, &reader, &out, text, sizeof text, &lost);
            if (result != RV_OK)
                break;
            seen++;
            assert(out.persistent_id[0] == reader - 1 - start);
            uint32_t sum = 0;
            for (int t = 0; t < RV_TRACK_TEXT_COUNT; t++) {
                assert(strspn(text + out.text[t], "y") == strlen(text + out.text[t]));
                sum = sum * 257 + (uint32_t)strlen(text + out.text[t]);
            }
            assert(sum == ids[out.persistent_id[0]]);
        }
    }
    assert(seen + lost == reader - start && lost);
}
