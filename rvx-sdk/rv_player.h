/* SPDX-License-Identifier: GPL-3.0-only */

/* The player and its queue: the library `player` (API 3.0).
 *
 * Every call runs on the UI task and takes the player's lock itself. While the
 * library reloads, in disk mode and before the extension's `ready` a call returns
 * RV_NOT_READY. RV_CONFLICT when the player refuses to start a song.
 *
 * The play options and play-once entries follow RenewOS by Gabe Chantayan. The
 * exact order and the paused start follow Resume on Restart by mooseses
 * (extensions#165). */

#ifndef RV_PLAYER_H
#define RV_PLAYER_H
#include "rv_api.h"
#include "rv_media.h"
#include <stdint.h>

#define RV_PLAYER_CHECK __attribute__((warn_unused_result))

enum rv_player_status {
    RV_PLAYER_STOPPED,
    RV_PLAYER_PLAYING,
    RV_PLAYER_PAUSED,
};

/* USER is Settings > Shuffle. In rv_player_order_set it leaves the queue as it
 * is. rv_player_state never holds USER. */
enum rv_player_shuffle {
    RV_PLAYER_SHUFFLE_USER,
    RV_PLAYER_SHUFFLE_OFF,
    RV_PLAYER_SHUFFLE_SONGS,
    RV_PLAYER_SHUFFLE_ALBUMS,
    RV_PLAYER_SHUFFLE_COUNT
};

/* USER is Settings > Repeat, as for enum rv_player_shuffle. */
enum rv_player_repeat {
    RV_PLAYER_REPEAT_USER,
    RV_PLAYER_REPEAT_OFF,
    RV_PLAYER_REPEAT_ONE,
    RV_PLAYER_REPEAT_ALL,
    RV_PLAYER_REPEAT_COUNT
};

/* Set `size` before the call. */
struct rv_player_state {
    uint32_t size;
    uint32_t generation;  /* of the queue, never 0 */
    uint32_t count;       /* entries in the queue */
    int32_t index;        /* of the current entry, -1 without one */
    uint32_t position_ms; /* in the current item */
    uint32_t duration_ms;
    uint32_t volume;
    uint8_t status;   /* rv_player_status */
    uint8_t shuffle;  /* rv_player_shuffle */
    uint8_t repeat;   /* rv_player_repeat */
    uint8_t editable; /* 0: the rv_queue_ calls return RV_READ_ONLY */
};

#define RV_PLAYER_START_ANY 0xffffffffu

/* Set `size` and leave the rest 0 to play a list from its first item as the
 * user's settings say. */
struct rv_player_options {
    uint32_t size;
    uint32_t start;       /* index in the list. RV_PLAYER_START_ANY: the first of the
                       play order, a random one with shuffle */
    uint32_t position_ms; /* 0: where Apple starts the item */
    uint8_t shuffle;      /* rv_player_shuffle */
    uint8_t repeat;       /* rv_player_repeat */
    uint8_t exact_order;  /* 1: the list is the play order. With shuffle the queue
                             counts as shuffled and keeps this order until the
                             end of the pass */
    uint8_t paused;       /* 1: start paused */
};

int(rv_player_get)(struct rv_player_state *out) RV_PLAYER_CHECK;

/* The item at a place of the play order, -1 for the current one. RV_NOT_FOUND
 * without such an item. After a failure `out` is an item that is not valid. */
int(rv_player_item)(int32_t index, struct rv_media_item *out) RV_PLAYER_CHECK;

/* 0 pauses. 1 plays on, or starts the first entry of a queue that waits.
 * RV_NOT_FOUND with nothing to play. */
int(rv_player_playing_set)(rv_extension_handle self, int playing) RV_PLAYER_CHECK;

/* RV_NOT_FOUND without a current item, as for rv_player_skip. */
int(rv_player_seek)(rv_extension_handle self, uint32_t position_ms) RV_PLAYER_CHECK;

/* What the Next (1) and Previous (-1) buttons do to the song. Previous starts it
 * again more than three seconds in. */
int(rv_player_skip)(rv_extension_handle self, int direction) RV_PLAYER_CHECK;

/* For the queue as it is now. Settings keeps its values. RV_NOT_FOUND without a
 * queue, RV_UNSUPPORTED for a queue whose order is fixed. */
int(rv_player_order_set)(rv_extension_handle self, int shuffle,
                         int repeat) RV_PLAYER_CHECK;

/* 0 to 255. The volume limit and the EU warning apply. */
int(rv_player_volume_set)(rv_extension_handle self, uint32_t level) RV_PLAYER_CHECK;

/* Replaces the queue. `options` may be NULL. Videos in `list` are left out.
 * RV_UNSUPPORTED when the start item is a video; the queue then stays. After any
 * other failure once the options are accepted, the queue is empty. */
int(rv_player_play)(rv_extension_handle self, const struct rv_media_selection *list,
                    const struct rv_player_options *options) RV_PLAYER_CHECK;

/* The queue. An index is a place in the play order, so the next entry is
 * rv_player_state.index + 1. An edit takes the generation the index was read
 * with and returns RV_CONFLICT when indices may have moved since. An edit raises
 * the generation. RV_READ_ONLY for a list that cannot be edited. */

/* Places for an insert, which then needs no generation, or a move. */
#define RV_QUEUE_NEXT 0xfffffffeu /* after the current entry */
#define RV_QUEUE_END 0xffffffffu

/* The entry leaves the queue once the player has moved on from it. */
#define RV_QUEUE_ONCE 1u

/* Inserts the items in their order. Entries have ids that stay the same until
 * the entry leaves the queue and are not used again before a restart.
 * `first_id`, the id of the first new entry, may be NULL. The ids of the others
 * are higher and may have gaps. Videos, audiobooks and
 * iTunes U are left out; RV_UNSUPPORTED when nothing is left. On an empty player
 * it builds a queue that waits for Play. Generation 0 goes with RV_QUEUE_NEXT and
 * RV_QUEUE_END. After RV_NO_MEMORY the queue is as before. */
int(rv_queue_insert)(rv_extension_handle self, const struct rv_media_selection *items,
                     uint32_t at, uint32_t flags, uint32_t generation,
                     uint32_t *first_id) RV_PLAYER_CHECK;

/* When the current entry is among them, the first entry after them plays from
 * its start, or waits when the player is paused. Without one the queue starts
 * over with Repeat All and ends otherwise. */
int(rv_queue_remove)(rv_extension_handle self, uint32_t index, uint32_t count,
                     uint32_t generation) RV_PLAYER_CHECK;

/* `to` is the entry's place after the move, RV_QUEUE_NEXT or RV_QUEUE_END. The
 * current entry can move too and plays on. */
int(rv_queue_move)(rv_extension_handle self, uint32_t from, uint32_t to,
                   uint32_t generation) RV_PLAYER_CHECK;

/* Removes every entry after the current one. The current one and those before
 * it stay. Generation 0 clears whatever the generation is. */
int(rv_queue_clear)(rv_extension_handle self, uint32_t generation) RV_PLAYER_CHECK;

/* Plays the entry. The queue stays. `position_ms` is as in rv_player_options. */
int(rv_queue_play)(rv_extension_handle self, uint32_t index, uint32_t position_ms,
                   uint32_t generation) RV_PLAYER_CHECK;

/* Set `size` before the call. */
struct rv_queue_entry {
    uint32_t size;
    uint32_t id;
    uint32_t flags; /* RV_QUEUE_ONCE */
};

int(rv_queue_entry_get)(uint32_t index, struct rv_queue_entry *out) RV_PLAYER_CHECK;

/* The place of an entry now. RV_NOT_FOUND once it has left the queue. It walks the
 * queue, so it has no place in a draw callback. */
int(rv_queue_index_of)(uint32_t id, uint32_t *index,
                       uint32_t *generation) RV_PLAYER_CHECK;

/* The songs, videos and other items of the library, for code that walks all of
 * them. A record leads to the next one with rv_media_record_next. Records end with
 * their library: ask again when `library_generation` has changed. Set `size` before
 * the call. */
struct rv_media_records {
    uint32_t size;
    const void *first; /* NULL in an empty library */
    uint32_t count;
    uint32_t library_generation;
};

int(rv_media_records_get)(struct rv_media_records *out) RV_PLAYER_CHECK;

static inline const void *rv_media_record_next(const void *record)
{
    return RV_FIELD(record, MediaRecord_next, const void *);
}

/* As rv_player_item, for a record. */
int(rv_media_record_item)(const void *record,
                          struct rv_media_item *out) RV_PLAYER_CHECK;

/* A selection of `count` records. It borrows `records` and is used before the
 * caller returns. RV_CONFLICT for a library generation that has passed. */
int(rv_media_selection_records)(rv_extension_handle self, const void *const *records,
                                uint32_t count, uint32_t library_generation,
                                struct rv_media_selection *out) RV_PLAYER_CHECK;

#endif
