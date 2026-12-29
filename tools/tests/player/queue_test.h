/* SPDX-License-Identifier: GPL-3.0-only */

/* What the tests of the new queue share. */

#ifndef PLAYER_QUEUE_TEST_H
#define PLAYER_QUEUE_TEST_H
#include "model.h"
#include "player_queue.h"
#include <stdlib.h>
#include <string.h>

static int no_memory;

static void *test_resize(void *block, uint32_t bytes)
{
    if (!bytes) {
        free(block);
        return NULL;
    }
    return no_memory ? NULL : realloc(block, bytes);
}

static const struct player_platform platform
    __attribute__((unused)) = {.resize = test_resize,
                               .start = model_start,
                               .install = model_install,
                               .loaded = model_loaded,
                               .shuffle_orders = model_shuffle_orders};

/* The songs of an array, UINT32_MAX for one that cannot be queued. */
__attribute__((unused)) static struct MediaEntry *
song_entry(const struct player_source *source, uint32_t index)
{
    uint32_t song = ((const uint32_t *)source->owner)[index];
    REQUIRE(index < source->count);
    return song == UINT32_MAX ? NULL : model_library_entry(song);
}

/* The songs that follow one another from *owner on. */
__attribute__((unused)) static struct MediaEntry *
run_entry(const struct player_source *source, uint32_t index)
{
    return model_library_entry(*(const uint32_t *)source->owner + index);
}

#define PLAYER (model->player)
#define LOCKED(expression)                                                             \
    __extension__({                                                                    \
        model->locks++;                                                                \
        __typeof__(expression) value_ = (expression);                                  \
        model->locks--;                                                                \
        value_;                                                                        \
    })

#define SOURCE(name, ...)                                                              \
    static const uint32_t name##_songs[] = {__VA_ARGS__};                              \
    const struct player_source name = {sizeof name##_songs / sizeof *name##_songs,     \
                                       name##_songs, song_entry}

#define SONGS(...)                                                                     \
    do {                                                                               \
        const uint32_t wanted_[] = {__VA_ARGS__};                                      \
        uint32_t order_[256], n_ = model_play_order(order_, 256);                      \
        REQUIRE(n_ == sizeof wanted_ / sizeof *wanted_);                               \
        REQUIRE(!memcmp(order_, wanted_, sizeof wanted_));                             \
        model_check();                                                                 \
    } while (0)

#define GENERATION LOCKED(player_queue_sync(queue, PLAYER))
#define INSERT(source, at, flags, id)                                                  \
    LOCKED(player_queue_insert(queue, PLAYER, &(source), at, flags, GENERATION, id))
#define REMOVE(index, count)                                                           \
    LOCKED(player_queue_remove(queue, PLAYER, index, count, GENERATION))
#define MOVE(from, to) LOCKED(player_queue_move(queue, PLAYER, from, to, GENERATION))
#define CLEAR() LOCKED(player_queue_clear(queue, PLAYER, 0))

#endif
