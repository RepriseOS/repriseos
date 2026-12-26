/* SPDX-License-Identifier: GPL-3.0-only */

/* A new queue from a selection, with its shuffle, repeat and start. The exact
 * order of a shuffled queue follows extensions#165 by mooseses. The test of an
 * item that can be queued is adapted from extensions/playback-queue/queue.c by
 * the RepriseOS contributors lgreitis, paviro, MeowIce, alexballvideos-netizen,
 * brilliant-alien and zandercodes. */

#include "player_queue.h"

/* The orders MediaPlayer_InitializePlaybackList takes. */
enum { SHUFFLE_OFF, SHUFFLE_SONGS, SHUFFLE_ALBUMS, SHUFFLE_PREFERENCE };

int player_plan_make(struct player_plan *plan, const struct rv_player_options *options,
                     uint32_t count)
{
    static const uint8_t shuffles[RV_PLAYER_SHUFFLE_COUNT] = {
        [RV_PLAYER_SHUFFLE_USER] = SHUFFLE_PREFERENCE,
        [RV_PLAYER_SHUFFLE_OFF] = SHUFFLE_OFF,
        [RV_PLAYER_SHUFFLE_SONGS] = SHUFFLE_SONGS,
        [RV_PLAYER_SHUFFLE_ALBUMS] = SHUFFLE_ALBUMS,
    };
    static const uint8_t repeats[RV_PLAYER_REPEAT_COUNT] = {
        [RV_PLAYER_REPEAT_USER] = MediaPlayerRepeat_Preference,
        [RV_PLAYER_REPEAT_OFF] = MediaPlayerRepeat_Off,
        [RV_PLAYER_REPEAT_ONE] = MediaPlayerRepeat_One,
        [RV_PLAYER_REPEAT_ALL] = MediaPlayerRepeat_All,
    };
    static const struct rv_player_options defaults = {.size = sizeof defaults};
    if (!options)
        options = &defaults;
    if (!count || options->size < sizeof *options ||
        options->shuffle >= RV_PLAYER_SHUFFLE_COUNT ||
        options->repeat >= RV_PLAYER_REPEAT_COUNT || options->exact_order > 1 ||
        options->paused > 1 ||
        (options->start >= count && options->start != RV_PLAYER_START_ANY))
        return RV_BAD_ARGUMENT;
    plan->start = options->start;
    plan->position_ms = options->position_ms;
    plan->shuffle = shuffles[options->shuffle];
    plan->repeat = repeats[options->repeat];
    plan->exact_order = options->exact_order;
    plan->paused = options->paused;
    return RV_OK;
}

static int fail(struct player_queue *queue, void *player, int result)
{
    NATIVE_CALL(MediaPlayer_ResetPlaybackList)(player);
    player_queue_sync(queue, player);
    player_queue_touch(queue);
    return result;
}

static int32_t place_of(struct MediaList *list, struct MediaEntry *entry)
{
    int shuffled = RV_FIELD(list, MediaList_flags, uint8_t) & MediaListFlags_Shuffled;
    int reversed = (RV_FIELD(list, MediaList_order_flags, uint8_t) &
                    MediaListOrderFlags_Reversed) != 0;
    return NATIVE_CALL(MediaList_GetEntryOrderIndex)(
        entry, shuffled ? MediaOrderMode_Shuffle : MediaOrderMode_Database, reversed);
}

int player_queue_play(struct player_queue *queue, void *player,
                      const struct player_source *source,
                      const struct player_plan *plan)
{
    int any = plan->start == RV_PLAYER_START_ANY;
    uint32_t probe = any ? 0 : plan->start;
    while (probe < source->count && !source->entry(source, probe)) {
        if (!any)
            return RV_UNSUPPORTED;
        probe++;
    }
    if (probe == source->count)
        return RV_UNSUPPORTED;

    uint32_t shuffle = plan->shuffle == SHUFFLE_PREFERENCE
                           ? NATIVE_CALL(MediaPlayer_GetShufflePreference)(player)
                           : plan->shuffle;
    NATIVE_CALL(MediaPlayer_InitializePlaybackList)(
        player, plan->exact_order ? shuffle : SHUFFLE_OFF, plan->repeat);
    if (!player_list(player))
        return fail(queue, player, RV_NO_MEMORY);
    struct MediaList *list = player_list(player);
    struct MediaEntry *first, *start = NULL;
    uint32_t inserted;
    int result = player_insert_block(queue, player, source, 0, 0, any ? 0 : plan->start,
                                     &first, any ? NULL : &start, &inserted);
    if (result != RV_OK)
        return fail(queue, player, result);
    int32_t *index = &RV_FIELD(player, MediaPlayer_current_index, int32_t);
    if (start)
        *index = place_of(list, start);
    if (shuffle && plan->exact_order) {
        /* The order is built; without the flag Apple shuffles it. */
        RV_FIELD(list, MediaList_flags, uint8_t) |= MediaListFlags_ShuffleOrderBuilt;
    } else if (shuffle) {
        /* Shuffles the songs around the current entry. */
        NATIVE_CALL(MediaList_SetShuffle)(list, 1, shuffle == SHUFFLE_ALBUMS);
        if (start)
            *index = place_of(list, start);
    }
    uint32_t place = start && *index >= 0 ? (uint32_t)*index : 0;
    *index = (int32_t)place;
    NATIVE_CALL(Audio_SetPlaybackSource)(
        RV_FIELD(player, MediaPlayer_playback_source, void *));
    if (!queue->platform->start(player, place, plan->position_ms, plan->paused))
        return fail(queue, player, RV_CONFLICT);
    player_queue_sync(queue, player);
    player_queue_touch(queue);
    return RV_OK;
}

/* The record comes first: the item's own entry may be one of the queue that this
 * call replaces. */
static struct MediaEntry *selection_entry(const struct player_source *source,
                                          uint32_t index, int queued)
{
    const struct rv_media_selection *selection = source->owner;
    void *storage[(MediaItem_bytes + sizeof(void *) - 1) / sizeof(void *)];
    struct MediaItem *item = (struct MediaItem *)storage;
    struct MediaEntry *entry = NULL;
    NATIVE_CALL(MediaItem_InitFromRecord)(item, NULL, 0);
    if (selection->get(selection, index, item) == RV_OK) {
        void *record = RV_FIELD(item, MediaItem_record, void *);
        if (record)
            entry = RV_FIELD(record, MediaRecord_entries, struct MediaEntry *);
        if (entry &&
            ((RV_FIELD(entry, MediaEntry_flags, uint32_t) & MediaEntryFlags_Group) ||
             NATIVE_CALL(MediaItem_HasKind8062)(item) ||
             (queued && (NATIVE_CALL(MediaItem_HasKind200000)(item) ||
                         NATIVE_CALL(MediaItem_HasKind8)(item)))))
            entry = NULL;
    }
    NATIVE_CALL(MediaItem_Destroy)(item);
    return entry;
}

static struct MediaEntry *entry_to_play(const struct player_source *source,
                                        uint32_t index)
{
    return selection_entry(source, index, 0);
}

static struct MediaEntry *entry_to_queue(const struct player_source *source,
                                         uint32_t index)
{
    return selection_entry(source, index, 1);
}

int player_source_from_selection(struct player_source *source,
                                 const struct rv_media_selection *selection, int queued)
{
    if (!selection || selection->size < sizeof *selection || !selection->count ||
        !selection->get)
        return RV_BAD_ARGUMENT;
    source->owner = selection;
    source->entry = queued ? entry_to_queue : entry_to_play;
    source->count = 0;
    return selection->count(selection, &source->count);
}
