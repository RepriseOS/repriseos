/* SPDX-License-Identifier: GPL-3.0-only */

/* The queue behind rv_queue_* and rv_player_play: edits of Apple's playback
 * list. Every function runs with the player locked. */

#ifndef PLAYER_QUEUE_H
#define PLAYER_QUEUE_H
#include "osos-2.0.5.h"
#include "rv_api.h"
#include "rv_player.h"
#include <stdint.h>

#ifndef NATIVE_CALL
#ifdef __arm__
#define NATIVE_CALL(name) ((__typeof__(&name))ADDR_##name)
#else
#define NATIVE_CALL(name) name /* the model of the host tests */
#endif
#endif

/* A set of entry ids, kept as ascending ranges. Apple draws every id from one
 * counter (MediaObject_AllocateId), so ids rise and may have gaps. Entries made
 * in a row mostly share a range. The id of an entry that left the queue stays:
 * ids are not used again, and a new list starts an empty set. */
struct player_id_range {
    uint32_t first, last;
};

struct player_ids {
    struct player_id_range *ranges;
    uint32_t count, capacity;
};

/* What the core does not do itself. */
struct player_platform {
    /* realloc of the library's heap; 0 bytes frees. NULL without memory. */
    void *(*resize)(void *block, uint32_t bytes);
    /* Makes the entry at play order index `index` current and starts it at
     * position_ms. With `paused` it stays silent and paused. 0 when the player
     * refuses. */
    int (*start)(void *player, uint32_t index, uint32_t position_ms, int paused);
    /* Makes the entry current and leaves its start to `start`. */
    int (*install)(void *player, uint32_t index);
    /* A start hands its index to the audio task. Waits until that has loaded it. */
    void (*loaded)(void);
    /* A number that changes with every new shuffle order of `list`. */
    uint32_t (*shuffle_orders)(struct MediaList *list);
};

#define PLAYER_ENDED_CAPACITY 16

struct player_queue {
    const struct player_platform *platform;
    uint32_t generation;

    struct { /* what the generation stands for */
        uint32_t list_id, current_id, count, shuffle_orders;
        int32_t index;
        uint8_t order;
    } seen;
    struct player_ids once;
    uint32_t playing_id; /* the entry player_queue_note saw last, 0 for none */
    uint32_t ended[PLAYER_ENDED_CAPACITY];
    uint8_t ended_count, ended_overflow;
};

/* Entries to insert. `entry` gives NULL for an item that cannot be queued. The
 * inserted entry is a copy. */
struct player_source {
    uint32_t count;
    const void *owner;
    struct MediaEntry *(*entry)(const struct player_source *source, uint32_t index);
};

/* rv_player_options after its checks. */
struct player_plan {
    uint32_t start; /* RV_PLAYER_START_ANY or below the count */
    uint32_t position_ms;
    uint8_t shuffle; /* 0 off, 1 songs, 2 albums, 3 the user's */
    uint8_t repeat;  /* MediaPlayerRepeat_* */
    uint8_t exact_order, paused;
};

void player_queue_init(struct player_queue *queue,
                       const struct player_platform *platform);

/* Compares the list with the last look and raises the generation when an index
 * may have moved. Returns the generation. */
uint32_t player_queue_sync(struct player_queue *queue, void *player);

/* For a change the look cannot see. */
void player_queue_touch(struct player_queue *queue);

/* 1 for an empty player too: an insert builds its list. */
int player_queue_editable(void *player);
uint32_t player_queue_count(void *player);

int player_queue_insert(struct player_queue *queue, void *player,
                        const struct player_source *source, uint32_t at, uint32_t flags,
                        uint32_t generation, uint32_t *first_id);
int player_queue_remove(struct player_queue *queue, void *player, uint32_t index,
                        uint32_t count, uint32_t generation);
int player_queue_move(struct player_queue *queue, void *player, uint32_t from,
                      uint32_t to, uint32_t generation);
int player_queue_clear(struct player_queue *queue, void *player, uint32_t generation);
int player_queue_entry_get(struct player_queue *queue, void *player, uint32_t index,
                           struct rv_queue_entry *out);
int player_queue_index_of(void *player, uint32_t id, uint32_t *index);

/* Each time the player's current entry changed. It removes nothing. It may build
 * the list's order index in Apple's heap. */
void player_queue_note(struct player_queue *queue, void *player);

/* Removes the play-once entries that ended. On the UI task. Returns how many. */
uint32_t player_queue_settle(struct player_queue *queue, void *player);

int player_plan_make(struct player_plan *plan, const struct rv_player_options *options,
                     uint32_t count);

/* Replaces the queue with `source` and starts it. RV_UNSUPPORTED leaves the old
 * queue; after another failure the player is empty. */
int player_queue_play(struct player_queue *queue, void *player,
                      const struct player_source *source,
                      const struct player_plan *plan);

/* The items of a selection without videos, for `queued` also without audiobooks
 * and iTunes U. The result of its count callback. */
int player_source_from_selection(struct player_source *source,
                                 const struct rv_media_selection *selection,
                                 int queued);

/* `id` is higher than every id of the set. 0 without memory. */
int player_ids_add(struct player_ids *ids, uint32_t id,
                   void *(*resize)(void *block, uint32_t bytes));
int player_ids_has(const struct player_ids *ids, uint32_t id);
void player_ids_clear(struct player_ids *ids,
                      void *(*resize)(void *block, uint32_t bytes));

/* Shared by the files of the library. */
static inline int has_track(void *player)
{
    return RV_FIELD(player, MediaPlayer_current_track, void *) != NULL;
}

static inline int shuffled(struct MediaList *list)
{
    return RV_FIELD(list, MediaList_flags, uint8_t) & MediaListFlags_Shuffled;
}

static inline int reversed(struct MediaList *list)
{
    return (RV_FIELD(list, MediaList_order_flags, uint8_t) &
            MediaListOrderFlags_Reversed) != 0;
}

struct MediaList *player_list(void *player);
struct MediaEntry *player_entry_at(void *player, uint32_t index);
uint32_t player_entry_id(const struct MediaEntry *entry);
/* Links copies of the source's entries from play order index `at` on. `mark` is the
 * index in the source whose copy goes to `marked`. RV_NO_MEMORY leaves the list
 * as before, RV_UNSUPPORTED for no entry. */
int player_insert_block(struct player_queue *queue, void *player,
                        const struct player_source *source, uint32_t at, uint32_t flags,
                        uint32_t mark, struct MediaEntry **first,
                        struct MediaEntry **marked, uint32_t *inserted);

#endif
