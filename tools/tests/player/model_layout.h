/* SPDX-License-Identifier: GPL-3.0-only */

/* The fields of Apple's objects, shared by the model's files. */

#ifndef PLAYER_TEST_MODEL_LAYOUT_H
#define PLAYER_TEST_MODEL_LAYOUT_H
#include "model.h"

/* The number of a song behind the record's own fields. */
#define RECORD_SONG 0x800

#define NEXT(e) RV_FIELD(e, MediaEntry_next, struct MediaEntry *)
#define PREVIOUS(e) RV_FIELD(e, MediaEntry_previous, struct MediaEntry *)
#define RECORD(e) RV_FIELD(e, MediaEntry_song_record, void *)
#define RANK(e) RV_FIELD(e, MediaEntry_song_shuffle_rank, uint32_t)
#define ID(e) RV_FIELD(e, MediaEntry_id, uint32_t)
#define FIRST(root) RV_FIELD(root, MediaEntry_group_first, struct MediaEntry *)
#define LAST(root) RV_FIELD(root, MediaEntry_group_last, struct MediaEntry *)
#define COUNT(root) RV_FIELD(root, MediaEntry_groups, uint32_t)
#define ROOT(list) RV_FIELD(list, MediaList_root, struct MediaEntry *)
#define FLAGS(list) RV_FIELD(list, MediaList_flags, uint8_t)
#define ORDER_FLAGS(list) RV_FIELD(list, MediaList_order_flags, uint8_t)
#define ORDER(list, mode)                                                              \
    RV_FIELD(list, MediaList_order_index + (mode) * sizeof(void *), uint8_t *)
#define ENTRIES(order) ((struct MediaEntry **)((order) + MediaOrder_entries))

void *zeroed(size_t bytes);
struct MediaList *new_list(uint8_t flags);
struct MediaEntry *add_record(struct MediaList *list, void *record, void *cursor);
void destroy_list(struct MediaList *list);

#endif
