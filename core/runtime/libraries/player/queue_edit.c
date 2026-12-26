/* SPDX-License-Identifier: GPL-3.0-only */

/* Insert, remove, move and clear on Apple's playback list. Each edit walks the
 * list a fixed number of times, whatever the number of entries it changes.
 *
 * Adapted from extensions/playback-queue/queue.c by the RepriseOS contributors
 * lgreitis, paviro, MeowIce, alexballvideos-netizen, brilliant-alien and
 * zandercodes. Its insertion comes from the core's payload/play_next.c and
 * payload/queue_selection.c (34fad44, 11e5ba7, c997a51) by lgreitis and
 * brilliant-alien.
 *
 * Songs play in list order, or by MediaEntry_song_shuffle_rank when the list is
 * shuffled, and backwards when it is reversed. Every link and unlink drops the
 * order caches, so looking an entry up by index costs a walk after each. */

#include "player_queue.h"

static struct MediaEntry *root_of(struct MediaList *list)
{
    return RV_FIELD(list, MediaList_root, struct MediaEntry *);
}

static int shuffled(struct MediaList *list)
{
    return RV_FIELD(list, MediaList_flags, uint8_t) & MediaListFlags_Shuffled;
}

static int reversed(struct MediaList *list)
{
    return (RV_FIELD(list, MediaList_order_flags, uint8_t) &
            MediaListOrderFlags_Reversed) != 0;
}

static struct MediaEntry *neighbour(struct MediaEntry *entry, int backwards)
{
    return backwards ? RV_FIELD(entry, MediaEntry_previous, struct MediaEntry *)
                     : RV_FIELD(entry, MediaEntry_next, struct MediaEntry *);
}

static uint32_t *rank_of(struct MediaEntry *entry)
{
    return &RV_FIELD(entry, MediaEntry_song_shuffle_rank, uint32_t);
}

static int32_t *current_index(void *player)
{
    return &RV_FIELD(player, MediaPlayer_current_index, int32_t);
}

static int has_track(void *player)
{
    return RV_FIELD(player, MediaPlayer_current_track, void *) != NULL;
}

/* The songs of a shuffled list by ascending rank, until the next link. */
static struct MediaEntry **shuffle_order(void *player, struct MediaList *list)
{
    player_entry_at(player, 0);
    uint8_t *order = RV_FIELD(list, MediaList_shuffle_index, uint8_t *);
    return (struct MediaEntry **)(order + MediaOrder_entries);
}

/* Artwork is indexed by list position. The prepared next track holds its entry
 * and its index. Both go before a change. */
static void begin(void *player)
{
    NATIVE_CALL(ArtworkSession_Stop)((uint8_t *)player + MediaPlayer_artwork_session);
    NATIVE_CALL(MediaPlayer_ClearPreparedTrack)(player);
}

/* The playback source caches the track order. The track keeps its own copy of the
 * current index. */
static void finish(struct player_queue *queue, void *player)
{
    if (has_track(player)) {
        RV_FIELD(RV_FIELD(player, MediaPlayer_current_track, void *),
                 MediaTrack_list_index, int32_t) = *current_index(player);
        NATIVE_CALL(MediaPlayer_RebuildArtwork)(player);
    }
    NATIVE_CALL(MediaPlayer_ClearPreparedTrack)(player);
    NATIVE_CALL(Audio_SetPlaybackSource)(
        RV_FIELD(player, MediaPlayer_playback_source, void *));
    player_queue_sync(queue, player);
    player_queue_touch(queue);
}

/* The cursor that puts an entry before play order index `at`. `moving` is the
 * entry that leaves its place for it, or NULL; `after` is the entry that plays
 * before the new one, NULL for the first place. */
static struct MediaEntry *link_after(struct MediaList *list, struct MediaEntry *after,
                                     struct MediaEntry *moving)
{
    if (reversed(list))
        after =
            after ? neighbour(after, 1)
                  : RV_FIELD(root_of(list), MediaEntry_group_last, struct MediaEntry *);
    return after && after == moving ? neighbour(moving, 1) : after;
}

int player_insert_block(struct player_queue *queue, void *player,
                        const struct player_source *source, uint32_t at, uint32_t flags,
                        uint32_t mark, struct MediaEntry **first,
                        struct MediaEntry **marked, uint32_t *inserted)
{
    struct MediaList *list = player_list(player);
    uint32_t count = player_queue_count(player), room = source->count;
    int reverse = reversed(list), shuffle = shuffled(list);
    uint32_t rank = reverse ? count - at : at;
    struct MediaEntry *cursor[] = {
        root_of(list),
        link_after(list, at ? player_entry_at(player, at - 1) : NULL, NULL)};
    if (shuffle && count) {
        /* Entries left out leave holes, which the order ignores. */
        struct MediaEntry **order = shuffle_order(player, list);
        for (uint32_t i = 0; i < count; i++)
            *rank_of(order[i]) = i < rank ? i : i + room;
    }

    void *track_data = RV_FIELD(list, MediaList_track_data, void *);
    struct MediaEntry *last = NULL;
    int result = RV_OK;
    uint32_t done = 0;
    *first = NULL;
    NATIVE_CALL(TrackData_AcquireStringCaches)(track_data);
    for (uint32_t i = 0; i < room; i++) {
        struct MediaEntry *entry = source->entry(source, i);
        if (!entry)
            continue;
        struct MediaEntry *copy =
            NATIVE_CALL(MediaList_CopyEntryAtPosition)(entry, list, cursor, 0);
        if (!copy) {
            result = RV_NO_MEMORY;
            break;
        }
        *rank_of(copy) = reverse ? rank + (room - 1 - i) : rank + i;
        done++;
        last = copy;
        if (!*first)
            *first = copy;
        if (i == mark && marked)
            *marked = copy;
        if (!reverse) /* backwards, each one goes before the last */
            cursor[1] = copy;
        if ((flags & RV_QUEUE_ONCE) &&
            !player_ids_add(&queue->once, player_entry_id(copy),
                            queue->platform->resize)) {
            result = RV_NO_MEMORY;
            break;
        }
    }
    if (result != RV_OK)
        for (struct MediaEntry *entry = last; done; done--) {
            struct MediaEntry *next = neighbour(entry, !reverse);
            NATIVE_CALL(MediaEntry_Remove)(entry);
            entry = next;
        }
    /* A receiver of the copy's message may build the order before the rank is
     * set. */
    if (shuffle)
        NATIVE_CALL(MediaList_InvalidateOrderCache)(list, MediaOrderMode_Shuffle);
    NATIVE_CALL(TrackData_ReleaseStringCaches)(track_data);
    *inserted = done;
    return result != RV_OK ? result : done ? RV_OK : RV_UNSUPPORTED;
}

/* `positional`: the edit names no index. */
static int check(struct player_queue *queue, void *player, uint32_t generation,
                 int positional)
{
    uint32_t now = player_queue_sync(queue, player);
    if (!generation)
        return positional ? RV_OK : RV_BAD_ARGUMENT;
    return generation == now ? RV_OK : RV_CONFLICT;
}

int player_queue_insert(struct player_queue *queue, void *player,
                        const struct player_source *source, uint32_t at, uint32_t flags,
                        uint32_t generation, uint32_t *first_id)
{
    int positional = at == RV_QUEUE_NEXT || at == RV_QUEUE_END;
    int result = check(queue, player, generation, positional);
    if (result != RV_OK)
        return result;
    if (flags & ~RV_QUEUE_ONCE)
        return RV_BAD_ARGUMENT;
    uint32_t wanted = 0;
    while (wanted < source->count && !source->entry(source, wanted))
        wanted++;
    if (wanted == source->count)
        return RV_UNSUPPORTED;
    if (!player_list(player) || !player_queue_editable(player)) {
        if (has_track(player))
            return RV_READ_ONLY;
        if (at && !positional)
            return RV_BAD_ARGUMENT;
        /* An empty list and its playback source, with no track loaded. */
        NATIVE_CALL(MediaPlayer_InitializePlaybackList)(player, 0,
                                                        MediaPlayerRepeat_Preference);
        if (!player_list(player))
            return RV_NO_MEMORY;
        player_queue_sync(queue, player);
    }
    uint32_t count = player_queue_count(player);
    if (at == RV_QUEUE_END)
        at = count;
    else if (at == RV_QUEUE_NEXT)
        at = has_track(player) ? (uint32_t)*current_index(player) + 1 : 0;
    if (at > count || source->count > INT32_MAX - count)
        return RV_BAD_ARGUMENT;

    struct MediaEntry *first;
    uint32_t inserted;
    if (*current_index(player) >= (int32_t)at)
        queue->platform->loaded();
    begin(player);
    result = player_insert_block(queue, player, source, at, flags, 0, &first, NULL,
                                 &inserted);
    if (result == RV_OK) {
        if (*current_index(player) >= (int32_t)at)
            *current_index(player) += (int32_t)inserted;
        if (first_id)
            *first_id = player_entry_id(first);
    }
    finish(queue, player);
    return result;
}

/* Removes `count` entries from play order index `index` on. A removed entry is
 * freed at once. */
static void remove_range(void *player, uint32_t index, uint32_t count)
{
    struct MediaList *list = player_list(player);
    int reverse = reversed(list);
    struct MediaEntry *entry;
    if (shuffled(list)) {
        uint32_t total = player_queue_count(player);
        uint32_t start = reverse ? total - index - count : index;
        struct MediaEntry **order = shuffle_order(player, list);
        for (uint32_t i = 0; i < total; i++)
            *rank_of(order[i]) = i;
        entry = RV_FIELD(root_of(list), MediaEntry_group_first, struct MediaEntry *);
        while (entry) {
            struct MediaEntry *next = neighbour(entry, 0);
            if (*rank_of(entry) - start < count)
                NATIVE_CALL(MediaEntry_Remove)(entry);
            entry = next;
        }
    } else {
        entry = player_entry_at(player, index);
        while (entry && count--) {
            struct MediaEntry *next = neighbour(entry, reverse);
            NATIVE_CALL(MediaEntry_Remove)(entry);
            entry = next;
        }
    }
    NATIVE_CALL(MediaList_NotifyChanged)(list);
}

int player_queue_remove(struct player_queue *queue, void *player, uint32_t index,
                        uint32_t count, uint32_t generation)
{
    int result = check(queue, player, generation, 0);
    if (result != RV_OK)
        return result;
    if (!player_queue_editable(player))
        return RV_READ_ONLY;
    uint32_t total = player_queue_count(player);
    if (!count || index >= total || count > total - index)
        return RV_BAD_ARGUMENT;
    uint32_t current = (uint32_t)*current_index(player); /* -1: beyond the end */
    int paused = NATIVE_CALL(MediaPlayer_IsPaused)(player);
    int replaced = has_track(player) && current - index < count;
    if (!replaced && has_track(player) && current > index)
        queue->platform->loaded();
    begin(player);
    if (replaced) {
        uint32_t next = index + count;
        if (next == total) {
            if (!index || !NATIVE_CALL(MediaPlayer_IsRepeatAll)(player)) {
                NATIVE_CALL(MediaPlayer_Stop)(player); /* drops the list */
                player_queue_sync(queue, player);
                player_queue_touch(queue);
                return RV_OK;
            }
            next = 0;
        }
        /* The entry stays until Apple has saved its position and installed the
         * next track. That one starts after the edit, with the index it then has. */
        if (!queue->platform->install(player, next)) {
            finish(queue, player);
            return RV_CONFLICT;
        }
        current = next;
    }
    remove_range(player, index, count);
    if (current != UINT32_MAX && current >= index)
        *current_index(player) =
            current - index < count ? -1 : (int32_t)(current - count);
    finish(queue, player);
    if (replaced &&
        !queue->platform->start(player, (uint32_t)*current_index(player), 0, paused))
        return RV_CONFLICT;
    return RV_OK;
}

int player_queue_clear(struct player_queue *queue, void *player, uint32_t generation)
{
    int result = check(queue, player, generation, 1);
    if (result != RV_OK)
        return result;
    if (!player_queue_editable(player))
        return RV_READ_ONLY;
    uint32_t count = player_queue_count(player);
    uint32_t first = has_track(player) ? (uint32_t)*current_index(player) + 1 : 0;
    if (first == count)
        return RV_OK;
    begin(player);
    remove_range(player, first, count - first);
    if (*current_index(player) >= (int32_t)first)
        *current_index(player) = -1;
    finish(queue, player);
    return RV_OK;
}

/* Where the entry at `index` is once `from` has moved to `to`. */
static uint32_t moved(uint32_t index, uint32_t from, uint32_t to)
{
    if (index == from)
        return to;
    if (index > from && index <= to)
        return index - 1;
    if (index < from && index >= to)
        return index + 1;
    return index;
}

int player_queue_move(struct player_queue *queue, void *player, uint32_t from,
                      uint32_t to, uint32_t generation)
{
    int result = check(queue, player, generation, 0);
    if (result != RV_OK)
        return result;
    if (!player_queue_editable(player))
        return RV_READ_ONLY;
    uint32_t count = player_queue_count(player);
    if (from < count && to == RV_QUEUE_END) {
        to = count - 1;
    } else if (from < count && to == RV_QUEUE_NEXT) {
        /* An entry before the current one leaves a gap that the current one fills. */
        uint32_t next = has_track(player) ? (uint32_t)*current_index(player) + 1 : 0;
        to = from < next ? next - 1 : next;
    }
    if (from >= count || to >= count)
        return RV_BAD_ARGUMENT;
    if (from == to)
        return RV_OK;
    struct MediaList *list = player_list(player);
    struct MediaEntry *entry = player_entry_at(player, from);
    uint32_t before = to > from ? to : to - 1; /* -1: the first place */
    int32_t current = *current_index(player);
    if (current >= 0 && moved((uint32_t)current, from, to) != (uint32_t)current)
        queue->platform->loaded();
    begin(player);
    struct MediaEntry *cursor[] = {
        root_of(list),
        link_after(list, to ? player_entry_at(player, before) : NULL, entry)};
    if (shuffled(list)) {
        struct MediaEntry **order = shuffle_order(player, list);
        uint32_t end = reversed(list) ? count - 1 : 0;
        for (uint32_t i = 0; i < count; i++) {
            uint32_t place = moved(end ? end - i : i, from, to);
            *rank_of(order[i]) = end ? end - place : place;
        }
    }
    /* The entry itself moves: its id stays, and a playing track keeps the entry it
     * holds. */
    NATIVE_CALL(MediaEntry_Unlink)(entry, 0);
    NATIVE_CALL(MediaList_LinkEntryAfterCursor)(entry, cursor, 0);
    NATIVE_CALL(MediaList_InvalidateAllOrderCaches)(list);
    NATIVE_CALL(MediaList_NotifyChanged)(list);
    if (*current_index(player) >= 0)
        *current_index(player) =
            (int32_t)moved((uint32_t)*current_index(player), from, to);
    finish(queue, player);
    return RV_OK;
}

static int ended(const struct player_queue *queue, uint32_t id)
{
    for (uint32_t i = 0; i < queue->ended_count; i++)
        if (queue->ended[i] == id)
            return 1;
    return 0;
}

/* After an overflow the play-once entries before the current one count as
 * ended. Each PLAYER_ENDED_CAPACITY removed entries cost a walk. */
uint32_t player_queue_settle(struct player_queue *queue, void *player)
{
    player_queue_sync(queue, player);
    if (!queue->ended_count)
        return 0;
    uint32_t removed = 0;
    if (player_queue_editable(player)) {
        struct MediaEntry *found[PLAYER_ENDED_CAPACITY];
        uint32_t start = 0, hits;
        do {
            uint32_t count = player_queue_count(player), before = 0;
            uint32_t current = has_track(player) ? (uint32_t)*current_index(player) : 0;
            hits = 0;
            for (uint32_t i = start; i < count && hits < PLAYER_ENDED_CAPACITY; i++) {
                struct MediaEntry *entry = player_entry_at(player, i);
                uint32_t id = player_entry_id(entry);
                start = i + 1;
                if ((has_track(player) && i == current) ||
                    !player_ids_has(&queue->once, id) ||
                    !(ended(queue, id) || (queue->ended_overflow && i < current)))
                    continue;
                before += (int32_t)i < *current_index(player);
                found[hits++] = entry;
            }
            if (!hits)
                break;
            if (before)
                queue->platform->loaded();
            if (!removed)
                begin(player);
            for (uint32_t i = 0; i < hits; i++)
                NATIVE_CALL(MediaEntry_Remove)(found[i]);
            NATIVE_CALL(MediaList_NotifyChanged)(player_list(player));
            *current_index(player) -= (int32_t)before;
            start -= hits;
            removed += hits;
        } while (hits == PLAYER_ENDED_CAPACITY);
        if (removed)
            finish(queue, player);
    }
    queue->ended_count = queue->ended_overflow = 0;
    return removed;
}
