/* SPDX-License-Identifier: GPL-3.0-only */

/* What the queue is: whether it can be edited, its generation, its entries by
 * index and id, and the play-once entries that ended.
 *
 * The test of an editable list is adapted from extensions/playback-queue/queue.c
 * by the RepriseOS contributors lgreitis, paviro, MeowIce,
 * alexballvideos-netizen, brilliant-alien and zandercodes. */

#include "player_queue.h"

static void *view_of(void *player)
{
    return (uint8_t *)player + MediaPlayer_playback_view;
}

struct MediaList *player_list(void *player)
{
    void *view = view_of(player);
    if (!NATIVE_CALL(MediaListView_IsValid)(view))
        return NULL;
    struct MediaList *list = RV_FIELD(view, MediaListView_list, struct MediaList *);
    return list && RV_FIELD(list, MediaList_root, void *) ? list : NULL;
}

struct MediaEntry *player_entry_at(void *player, uint32_t index)
{
    return NATIVE_CALL(PlaybackList_GetEntryByIndex)(view_of(player), index);
}

uint32_t player_entry_id(const struct MediaEntry *entry)
{
    return entry ? RV_FIELD(entry, MediaEntry_id, uint32_t) : 0;
}

/* The core keeps a list's track count as a word at MediaEntry_groups. */
uint32_t player_queue_count(void *player)
{
    struct MediaList *list = player_list(player);
    return list ? RV_FIELD(RV_FIELD(list, MediaList_root, void *), MediaEntry_groups,
                           uint32_t)
                : 0;
}

int player_queue_editable(void *player)
{
    struct MediaList *list = player_list(player);
    if (!list)
        return 1;
    if (!(RV_FIELD(list, MediaList_flags, uint8_t) & MediaListFlags_Unlisted))
        return 0;
    uint32_t count = player_queue_count(player), index = 0;
    if (RV_FIELD(player, MediaPlayer_current_track, void *)) {
        index = RV_FIELD(player, MediaPlayer_current_index, uint32_t);
        if (index >= count) /* -1 as well */
            return 0;
    } else if (!count) {
        return 1;
    }
    struct MediaEntry *entry = player_entry_at(player, index);
    if (!entry ||
        RV_FIELD(entry, MediaEntry_parent, void *) !=
            RV_FIELD(list, MediaList_root, void *) ||
        (RV_FIELD(entry, MediaEntry_flags, uint32_t) & MediaEntryFlags_Group))
        return 0;
    if (!(RV_FIELD(list, MediaList_flags, uint8_t) & MediaListFlags_Shuffled))
        return 1;
    void *order = RV_FIELD(list, MediaList_shuffle_index, void *);
    return order && RV_FIELD(order, MediaOrder_count, uint32_t) == count;
}

void player_queue_init(struct player_queue *queue,
                       const struct player_platform *platform)
{
    *queue = (struct player_queue){.platform = platform, .generation = 1};
}

void player_queue_touch(struct player_queue *queue)
{
    if (!++queue->generation)
        queue->generation = 1;
}

/* The list's id is that of its root, which MediaList_InitializeStorage takes from
 * the counter of all entries. A new list can have a freed list's address, not its
 * id. */
uint32_t player_queue_sync(struct player_queue *queue, void *player)
{
    struct MediaList *list = player_list(player);
    int32_t index = -1;
    uint32_t count = 0, list_id = 0, current_id = 0, orders = 0;
    uint8_t order = 0;
    if (list) {
        count = player_queue_count(player);
        index = RV_FIELD(player, MediaPlayer_current_index, int32_t);
        list_id = player_entry_id(RV_FIELD(list, MediaList_root, struct MediaEntry *));
        if (index >= 0 && (uint32_t)index < count)
            current_id = player_entry_id(player_entry_at(player, (uint32_t)index));
        order = (RV_FIELD(list, MediaList_flags, uint8_t) &
                 (MediaListFlags_Shuffled | MediaListFlags_ShuffleAlbums)) |
                (RV_FIELD(list, MediaList_order_flags, uint8_t) &
                 MediaListOrderFlags_Reversed);
        if (queue->platform->shuffle_orders)
            orders = queue->platform->shuffle_orders(list);
    }
    if (list_id != queue->seen.list_id) {
        player_ids_clear(&queue->once, queue->platform->resize);
        queue->ended_count = queue->ended_overflow = 0;
    }
    if (list_id != queue->seen.list_id || count != queue->seen.count ||
        index != queue->seen.index || current_id != queue->seen.current_id ||
        order != queue->seen.order || orders != queue->seen.shuffle_orders)
        player_queue_touch(queue);
    queue->seen.list_id = list_id;
    queue->seen.count = count;
    queue->seen.index = index;
    queue->seen.current_id = current_id;
    queue->seen.order = order;
    queue->seen.shuffle_orders = orders;
    return queue->generation;
}

int player_queue_entry_get(struct player_queue *queue, void *player, uint32_t index,
                           struct rv_queue_entry *out)
{
    if (!out || out->size < sizeof *out)
        return RV_BAD_ARGUMENT;
    if (index >= player_queue_count(player))
        return RV_NOT_FOUND;
    out->id = player_entry_id(player_entry_at(player, index));
    out->flags = player_ids_has(&queue->once, out->id) ? RV_QUEUE_ONCE : 0;
    return out->id ? RV_OK : RV_NOT_FOUND;
}

int player_queue_index_of(void *player, uint32_t id, uint32_t *index)
{
    uint32_t count = id ? player_queue_count(player) : 0;
    for (uint32_t i = 0; i < count; i++)
        if (player_entry_id(player_entry_at(player, i)) == id) {
            *index = i;
            return RV_OK;
        }
    return RV_NOT_FOUND;
}

void player_queue_note(struct player_queue *queue, void *player)
{
    uint32_t now = 0;
    if (RV_FIELD(player, MediaPlayer_current_track, void *) && player_list(player)) {
        uint32_t index = RV_FIELD(player, MediaPlayer_current_index, uint32_t);
        if (index < player_queue_count(player))
            now = player_entry_id(player_entry_at(player, index));
    }
    uint32_t before = queue->playing_id;
    queue->playing_id = now;
    if (before == now || !before || !player_ids_has(&queue->once, before))
        return;
    if (queue->ended_count < PLAYER_ENDED_CAPACITY)
        queue->ended[queue->ended_count++] = before;
    else
        queue->ended_overflow = 1;
}
