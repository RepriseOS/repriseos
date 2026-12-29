/* SPDX-License-Identifier: GPL-3.0-only */
#include "model_layout.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RECORD_BYTES 0x808
#define PLAYER_BYTES 0x1600
#define LIST_BYTES 0x1000

struct track { /* MediaPlayer_current_track, _prepared_track */
    struct MediaEntry *entry;
    uint32_t id, song, reserved[3];
    uint32_t index; /* MediaTrack_list_index */
    uint32_t started, loading, load_index, heard;
};

_Static_assert(offsetof(struct track, index) == MediaTrack_list_index, "");

struct model *model;
static uint32_t next_entry_id = 1; /* one counter for every list */

_Noreturn void model_fail(const char *file, int line, const char *condition)
{
    fprintf(stderr, "%s:%d: %s\n", file, line, condition);
    abort();
}

#define TRACK(field) RV_FIELD(model->player, field, struct track *)
#define INDEX RV_FIELD(model->player, MediaPlayer_current_index, int32_t)
#define STATE RV_FIELD(model->player, MediaPlayer_play_state, uint8_t)
#define VIEW (model->player + MediaPlayer_playback_view)

void *zeroed(size_t bytes)
{
    void *block = calloc(1, bytes);
    REQUIRE(block);
    return block;
}

struct MediaList *new_list(uint8_t flags)
{
    struct MediaList *list = model->freed_list;
    model->freed_list = NULL;
    if (list)
        memset(list, 0, LIST_BYTES);
    else
        list = zeroed(LIST_BYTES);
    struct MediaEntry *root = zeroed(MediaEntry_size);
    ROOT(list) = root;
    RV_FIELD(root, MediaEntry_list, struct MediaList *) = list;
    RV_FIELD(root, MediaEntry_flags, uint32_t) = MediaEntryFlags_Group;
    ID(root) = next_entry_id++;
    RV_FIELD(list, MediaList_track_data, void *) = model->track_data;
    FLAGS(list) = flags;
    return list;
}

static uint32_t random_below(uint32_t limit)
{
    model->random = model->random * 1103515245u + 12345u;
    return (model->random >> 8) % limit;
}

/* Lists and orders */

struct MediaList *model_list(void)
{
    return RV_FIELD(VIEW, MediaListView_list, struct MediaList *);
}

int MediaListView_IsValid(void *view)
{
    return RV_FIELD(view, MediaListView_list, void *) != NULL;
}

void MediaList_InvalidateOrderCache(struct MediaList *list, uint32_t mode)
{
    free(ORDER(list, mode));
    ORDER(list, mode) = NULL;
}

void MediaList_InvalidateAllOrderCaches(struct MediaList *list)
{
    MediaList_InvalidateOrderCache(list, MediaOrderMode_Database);
    MediaList_InvalidateOrderCache(list, MediaOrderMode_Shuffle);
}

static int by_rank(const void *a, const void *b)
{
    const struct MediaEntry *left = *(struct MediaEntry *const *)a,
                            *right = *(struct MediaEntry *const *)b;
    if (RANK(left) != RANK(right))
        return RANK(left) < RANK(right) ? -1 : 1;
    return ID(left) < ID(right) ? -1 : ID(left) > ID(right);
}

int MediaList_BuildOrderIndex(struct MediaList *list, uint32_t mode)
{
    if (ORDER(list, mode))
        return 0;
    uint32_t count = COUNT(ROOT(list)), i = 0;
    uint8_t *order = zeroed(MediaOrder_entries + (count + 1) * sizeof(void *));
    model->order_builds++;
    for (struct MediaEntry *e = FIRST(ROOT(list)); e; e = NEXT(e))
        ENTRIES(order)[i++] = e;
    REQUIRE(i == count);
    RV_FIELD(order, MediaOrder_count, uint32_t) = count;
    if (mode == MediaOrderMode_Shuffle)
        qsort(ENTRIES(order), count, sizeof(void *), by_rank);
    ORDER(list, mode) = order;
    return 0;
}

struct MediaEntry *MediaList_GetEntryByOrderIndex(struct MediaList *list, int mode,
                                                  uint32_t reverse, uint32_t index)
{
    uint32_t count = COUNT(ROOT(list));
    MediaList_BuildOrderIndex(list, mode);
    if (index >= count)
        return NULL;
    return ENTRIES(ORDER(list, mode))[reverse ? count - 1 - index : index];
}

int MediaList_GetEntryOrderIndex(void *entry, uint32_t mode, uint32_t reverse)
{
    struct MediaList *list = RV_FIELD(entry, MediaEntry_list, struct MediaList *);
    for (uint32_t i = 0; i < COUNT(ROOT(list)); i++)
        if (MediaList_GetEntryByOrderIndex(list, mode, reverse, i) == entry)
            return i;
    return -1;
}

struct MediaEntry *PlaybackList_GetEntryByIndex(void *view, uint32_t index)
{
    if (!MediaListView_IsValid(view))
        return NULL;
    struct MediaList *list = RV_FIELD(view, MediaListView_list, struct MediaList *);
    return MediaList_GetEntryByOrderIndex(
        list,
        FLAGS(list) & MediaListFlags_Shuffled ? MediaOrderMode_Shuffle
                                              : MediaOrderMode_Database,
        (ORDER_FLAGS(list) & MediaListOrderFlags_Reversed) != 0, index);
}

static void may_change(struct MediaList *list)
{
    if (list != model_list())
        return;
    REQUIRE(model->locks > 0);
    REQUIRE(!model->artwork);
}

void MediaList_LinkEntryAfterCursor(struct MediaEntry *entry, void *cursor,
                                    uint32_t all)
{
    struct MediaList *list = RV_FIELD(entry, MediaEntry_list, struct MediaList *);
    struct MediaEntry *root = ((struct MediaEntry **)cursor)[0],
                      *after = ((struct MediaEntry **)cursor)[1];
    may_change(list);
    REQUIRE(root == ROOT(list) && !RV_FIELD(entry, MediaEntry_parent, void *));
    if (after)
        REQUIRE(RV_FIELD(after, MediaEntry_parent, void *) == root && after != entry);
    RV_FIELD(entry, MediaEntry_parent, void *) = root;
    PREVIOUS(entry) = after;
    NEXT(entry) = after ? NEXT(after) : FIRST(root);
    if (NEXT(entry))
        PREVIOUS(NEXT(entry)) = entry;
    else
        LAST(root) = entry;
    if (after)
        NEXT(after) = entry;
    else
        FIRST(root) = entry;
    COUNT(root)++;
    if (all)
        MediaList_InvalidateAllOrderCaches(list);
    else
        MediaList_InvalidateOrderCache(list, MediaOrderMode_Database);
}

void MediaEntry_Unlink(struct MediaEntry *entry, uint32_t all)
{
    struct MediaList *list = RV_FIELD(entry, MediaEntry_list, struct MediaList *);
    struct MediaEntry *root = ROOT(list);
    may_change(list);
    REQUIRE(RV_FIELD(entry, MediaEntry_parent, void *) == root);
    if (PREVIOUS(entry))
        NEXT(PREVIOUS(entry)) = NEXT(entry);
    else
        FIRST(root) = NEXT(entry);
    if (NEXT(entry))
        PREVIOUS(NEXT(entry)) = PREVIOUS(entry);
    else
        LAST(root) = PREVIOUS(entry);
    RV_FIELD(entry, MediaEntry_parent, void *) = NULL;
    NEXT(entry) = PREVIOUS(entry) = NULL;
    COUNT(root)--;
    if (all)
        MediaList_InvalidateAllOrderCaches(list);
    else
        MediaList_InvalidateOrderCache(list, MediaOrderMode_Database);
}

struct MediaEntry *add_record(struct MediaList *list, void *record, void *cursor)
{
    struct MediaEntry *entry = zeroed(MediaEntry_size);
    RV_FIELD(entry, MediaEntry_list, struct MediaList *) = list;
    ID(entry) = RANK(entry) = next_entry_id++;
    RECORD(entry) = record;
    RV_FIELD(entry, MediaEntry_song_next_record_entry, void *) =
        RV_FIELD(record, MediaRecord_entries, void *);
    RV_FIELD(record, MediaRecord_entries, void *) = entry;
    MediaList_LinkEntryAfterCursor(entry, cursor, 1);
    return entry;
}

void *MediaList_CopyEntryAtPosition(void *source, void *destination, void *cursor,
                                    uint32_t flags)
{
    (void)flags;
    REQUIRE(model->string_caches);
    if (!model->copies_left)
        return NULL;
    if (model->copies_left > 0)
        model->copies_left--;
    struct MediaEntry *entry = add_record(destination, RECORD(source), cursor);
    if (model->rebuild_on_copy)
        MediaList_BuildOrderIndex(destination, MediaOrderMode_Shuffle);
    return entry;
}

int MediaEntry_Remove(struct MediaEntry *entry)
{
    struct track *track = TRACK(MediaPlayer_current_track);
    REQUIRE(!track || track->entry != entry);
    MediaEntry_Unlink(entry, 1);
    void **link = &RV_FIELD(RECORD(entry), MediaRecord_entries, void *);
    while (*link != entry)
        link = &RV_FIELD(*link, MediaEntry_song_next_record_entry, void *);
    *link = RV_FIELD(entry, MediaEntry_song_next_record_entry, void *);
    free(entry);
    return 0;
}

void MediaList_NotifyChanged(struct MediaList *list)
{
    (void)list;
    model->notifications++;
}

void MediaList_SetShuffle(struct MediaList *list, uint32_t shuffle, uint32_t albums)
{
    FLAGS(list) = (FLAGS(list) & ~MediaListFlags_ShuffleAlbums) |
                  (albums ? MediaListFlags_ShuffleAlbums : 0);
    if ((FLAGS(list) & MediaListFlags_Shuffled) == shuffle)
        return;
    struct MediaEntry *current = INDEX >= 0 && list == model_list()
                                     ? PlaybackList_GetEntryByIndex(VIEW, INDEX)
                                     : NULL;
    FLAGS(list) = (FLAGS(list) & ~MediaListFlags_Shuffled) | shuffle;
    uint32_t count = COUNT(ROOT(list));
    FLAGS(list) &= ~MediaListFlags_ShuffleOrderBuilt;
    if (!shuffle || !count)
        return;
    FLAGS(list) |= MediaListFlags_ShuffleOrderBuilt;
    model->shuffle_orders++;
    MediaList_BuildOrderIndex(list, MediaOrderMode_Database);
    uint8_t *order = ORDER(list, MediaOrderMode_Database);
    ORDER(list, MediaOrderMode_Database) = NULL;
    uint32_t fixed = 0;
    for (uint32_t i = 0; current && i < count; i++)
        if (ENTRIES(order)[i] == current) {
            ENTRIES(order)[i] = ENTRIES(order)[0];
            ENTRIES(order)[0] = current;
            fixed = 1;
        }
    for (uint32_t i = count - 1; i > fixed; i--) {
        uint32_t other = fixed + random_below(i - fixed + 1);
        struct MediaEntry *entry = ENTRIES(order)[i];
        ENTRIES(order)[i] = ENTRIES(order)[other];
        ENTRIES(order)[other] = entry;
    }
    for (uint32_t i = 0; i < count; i++)
        RANK(ENTRIES(order)[i]) = i;
    free(order);
    MediaList_InvalidateOrderCache(list, MediaOrderMode_Shuffle);
}

void TrackData_AcquireStringCaches(void *track_data)
{
    REQUIRE(track_data == model->track_data);
    model->string_caches++;
}

void TrackData_ReleaseStringCaches(void *track_data)
{
    REQUIRE(track_data == model->track_data && model->string_caches--);
}

void destroy_list(struct MediaList *list)
{
    while (FIRST(ROOT(list)))
        MediaEntry_Remove(FIRST(ROOT(list)));
    MediaList_InvalidateAllOrderCaches(list);
    free(ROOT(list));
    if (model->reuse_lists && !model->freed_list)
        model->freed_list = list;
    else
        free(list);
}

/* The player */

void *MediaPlayer_GetInstance(void)
{
    return model->player;
}

int Mutex_Lock(void *mutex)
{
    REQUIRE(mutex == model->player + MediaPlayer_mutex);
    return ++model->locks;
}

int Mutex_Unlock(void *mutex)
{
    REQUIRE(mutex == model->player + MediaPlayer_mutex && model->locks > 0);
    return --model->locks;
}

static void end_track(uintptr_t field)
{
    free(TRACK(field));
    TRACK(field) = NULL;
}

int MediaPlayer_ClearPreparedTrack(void *player)
{
    REQUIRE(player == model->player);
    end_track(MediaPlayer_prepared_track);
    return 0;
}

int MediaPlayer_RebuildArtwork(void *player)
{
    REQUIRE(player == model->player);
    model->artwork = 1;
    return 1;
}

void ArtworkSession_Stop(void *session)
{
    REQUIRE((uint8_t *)session == model->player + MediaPlayer_artwork_session);
    model->artwork = 0;
}

void Audio_SetPlaybackSource(void *source)
{
    REQUIRE(source == RV_FIELD(model->player, MediaPlayer_playback_source, void *));
    model->source_sets++;
}

void MediaPlayer_ResetPlaybackList(void *player)
{
    REQUIRE(player == model->player && model->locks);
    struct MediaList *list = model_list();
    end_track(MediaPlayer_current_track);
    end_track(MediaPlayer_prepared_track);
    model->artwork = 0;
    if (list)
        destroy_list(list);
    RV_FIELD(VIEW, MediaListView_list, void *) = NULL;
    INDEX = -1;
    STATE = 0;
}

void MediaPlayer_Stop(void *player)
{
    MediaPlayer_ResetPlaybackList(player);
}

void MediaPlayer_InitializePlaybackList(void *player, uint32_t shuffle, uint32_t repeat)
{
    REQUIRE(shuffle <= 3 && repeat <= 3);
    MediaPlayer_ResetPlaybackList(player);
    struct MediaList *list = new_list(MediaListFlags_Unlisted);
    RV_FIELD(VIEW, MediaListView_list, void *) = list;
    if (repeat == 3)
        repeat = model->repeat_preference;
    if (shuffle == 3)
        shuffle = model->shuffle_preference;
    RV_FIELD(list, MediaList_repeat_mode, uint32_t) = repeat;
    MediaList_SetShuffle(list, shuffle != 0, shuffle == 2);
}

uint32_t MediaPlayer_GetShufflePreference(void *player)
{
    REQUIRE(player == model->player);
    return model->shuffle_preference;
}

int MediaPlayer_IsStopped(void *player)
{
    REQUIRE(player == model->player);
    return STATE == 0;
}

int MediaPlayer_IsPaused(void *player)
{
    REQUIRE(player == model->player);
    return STATE == 2;
}

int MediaPlayer_IsPlaying(void *player)
{
    REQUIRE(player == model->player);
    return STATE == 1;
}

int MediaPlayer_IsRepeatAll(void *player)
{
    REQUIRE(player == model->player);
    return model_list() && RV_FIELD(model_list(), MediaList_repeat_mode, uint32_t) ==
                               MediaPlayerRepeat_All;
}

static struct track *new_track(uint32_t index)
{
    struct MediaEntry *entry = PlaybackList_GetEntryByIndex(VIEW, index);
    struct track *track = zeroed(sizeof *track);
    REQUIRE(entry);
    *track = (struct track){
        .entry = entry, .id = ID(entry), .song = model_song(entry), .index = index};
    return track;
}

/* The index waits for the audio task, which finds the song there later. */
static void start_track(void)
{
    struct track *track = TRACK(MediaPlayer_current_track);
    if (track->started)
        return;
    track->started = track->loading = 1;
    track->load_index = track->index;
}

void model_loaded(void)
{
    struct track *track = TRACK(MediaPlayer_current_track);
    if (!track || !track->loading)
        return;
    struct MediaEntry *entry =
        track->load_index < COUNT(ROOT(model_list()))
            ? PlaybackList_GetEntryByIndex(VIEW, track->load_index)
            : NULL;
    track->heard = entry ? model_song(entry) : UINT32_MAX;
    track->loading = 0;
}

int model_install(void *player, uint32_t index)
{
    if (model->plays_refused)
        return 0;
    MediaPlayer_SetCurrentIndex(player, (int)index, 1);
    return 1;
}

/* Tracks are told apart by MediaEntry_id. */
void MediaPlayer_SetCurrentIndex(void *player, int index, int restart)
{
    REQUIRE(player == model->player && index >= 0);
    struct MediaEntry *entry = PlaybackList_GetEntryByIndex(VIEW, index);
    struct track *current = TRACK(MediaPlayer_current_track),
                 *prepared = TRACK(MediaPlayer_prepared_track);
    REQUIRE(entry);
    if (current && current->id == ID(entry) && !restart) {
        MediaPlayer_ClearPreparedTrack(player);
    } else if (prepared && prepared->id == ID(entry)) {
        end_track(MediaPlayer_current_track);
        TRACK(MediaPlayer_current_track) = prepared;
        TRACK(MediaPlayer_prepared_track) = NULL;
    } else {
        /* The track that ends writes its position through its entry's record. */
        if (current)
            REQUIRE(ID(current->entry) == current->id);
        end_track(MediaPlayer_current_track);
        end_track(MediaPlayer_prepared_track);
        TRACK(MediaPlayer_current_track) = new_track(index);
    }
    /* A session that an edit stopped stays stopped until the rebuild. */
    if (!current)
        model->artwork = 1;
    INDEX = index;
}

int MediaPlayer_PlayIndex(void *player, int index, uint8_t flag, uint32_t start_ms,
                          uint32_t argument)
{
    (void)flag;
    (void)argument;
    if (!model_list() || index < 0 || (uint32_t)index >= COUNT(ROOT(model_list())))
        return 0;
    MediaPlayer_SetCurrentIndex(player, index, 0);
    start_track();
    STATE = 1;
    model->position_ms = start_ms;
    model->plays++;
    return 1;
}

int model_start(void *player, uint32_t index, uint32_t position_ms, int paused)
{
    if (model->plays_refused ||
        !MediaPlayer_PlayIndex(player, index, 0, position_ms, 0))
        return 0;
    if (paused)
        STATE = 2;
    return 1;
}

uint32_t model_shuffle_orders(struct MediaList *list)
{
    REQUIRE(list == model_list());
    return model->shuffle_orders;
}

/* The next index as MediaPlayer_FindNextPlayableEntry finds it, -1 at the end. */
static int32_t next_index(int start_pass)
{
    struct MediaList *list = model_list();
    uint32_t repeat = RV_FIELD(list, MediaList_repeat_mode, uint32_t);
    if (repeat == MediaPlayerRepeat_One)
        return INDEX;
    if ((uint32_t)INDEX + 1 < COUNT(ROOT(list)))
        return INDEX + 1;
    if (repeat != MediaPlayerRepeat_All)
        return -1;
    if (start_pass && (FLAGS(list) & MediaListFlags_Shuffled)) {
        FLAGS(list) &= ~MediaListFlags_Shuffled;
        int32_t index = INDEX;
        INDEX = -1;
        MediaList_SetShuffle(list, 1, FLAGS(list) & MediaListFlags_ShuffleAlbums);
        INDEX = index;
    }
    return 0;
}

int model_advance(void)
{
    int32_t next = next_index(1);
    model->locks++;
    if (next < 0) {
        MediaPlayer_Stop(model->player);
    } else {
        MediaPlayer_SetCurrentIndex(model->player, next, 0);
        TRACK(MediaPlayer_current_track)->index = next;
        start_track();
        model->position_ms = 0;
    }
    model->locks--;
    return next >= 0;
}

int model_back(void)
{
    if (INDEX < 1)
        return 0;
    model->locks++;
    MediaPlayer_SetCurrentIndex(model->player, INDEX - 1, 0);
    start_track();
    model->locks--;
    return 1;
}

void model_prepare_next(void)
{
    if (INDEX < 0)
        return;
    int32_t next = next_index(0);
    if (next >= 0 && next != INDEX && !TRACK(MediaPlayer_prepared_track))
        TRACK(MediaPlayer_prepared_track) = new_track(next);
}

void model_append(uint32_t song)
{
    struct MediaEntry *cursor[] = {ROOT(model_list()), LAST(ROOT(model_list()))};
    model->locks++;
    model->artwork = 0;
    add_record(model_list(), model->records[song], cursor);
    model->artwork = 1;
    model->locks--;
}

/* Apple's player keeps the track's copy of the index in step with its own. */
static void set_index(int32_t index)
{
    INDEX = index;
    if (TRACK(MediaPlayer_current_track))
        TRACK(MediaPlayer_current_track)->index = (uint32_t)index;
}

void model_remove_before(uint32_t index)
{
    model_loaded();
    model->locks++;
    model->artwork = 0;
    MediaEntry_Remove(PlaybackList_GetEntryByIndex(VIEW, index));
    set_index(INDEX - 1);
    model->artwork = 1;
    model->locks--;
}

void model_reverse(void)
{
    model_loaded();
    ORDER_FLAGS(model_list()) ^= MediaListOrderFlags_Reversed;
    if (INDEX >= 0)
        set_index((int32_t)COUNT(ROOT(model_list())) - 1 - INDEX);
}

void model_set_shuffle(uint32_t mode)
{
    struct MediaEntry *current = PlaybackList_GetEntryByIndex(VIEW, INDEX);
    model_loaded();
    MediaList_SetShuffle(model_list(), mode != 0, mode == 2);
    for (uint32_t i = 0; current && i < COUNT(ROOT(model_list())); i++)
        if (PlaybackList_GetEntryByIndex(VIEW, i) == current)
            set_index((int32_t)i);
}

void model_play_list(uint32_t first, uint32_t count, uint32_t index, uint32_t shuffle,
                     uint32_t repeat)
{
    model->locks++;
    MediaPlayer_InitializePlaybackList(model->player, 0, repeat);
    struct MediaList *list = model_list();
    struct MediaEntry *cursor[] = {ROOT(list), NULL};
    for (uint32_t i = 0; i < count; i++)
        cursor[1] = add_record(list, model->records[first + i], cursor);
    INDEX = index;
    if (shuffle)
        model_set_shuffle(shuffle);
    MediaPlayer_PlayIndex(model->player, INDEX, 0, 0, 0);
    model->locks--;
}

/* The model itself */

struct model *model_new(uint32_t songs, uint32_t seed)
{
    struct model *before = model, *m = zeroed(sizeof *m);
    model = m;
    m->player = zeroed(PLAYER_BYTES);
    m->track_data = zeroed(8);
    m->random = seed;
    m->copies_left = -1;
    m->record_count = songs;
    m->records = zeroed((songs + 1) * sizeof *m->records);
    m->library = new_list(0);
    INDEX = -1;
    RV_FIELD(m->player, MediaPlayer_playback_source, void *) = m;
    struct MediaEntry *cursor[] = {ROOT(m->library), NULL};
    for (uint32_t i = 0; i < songs; i++) {
        m->records[i] = zeroed(RECORD_BYTES);
        RV_FIELD(m->records[i], RECORD_SONG, uint32_t) = i;
        RV_FIELD(m->records[i], MediaRecord_media_kind, uint32_t) = 1;
        cursor[1] = add_record(m->library, m->records[i], cursor);
    }
    if (before)
        model = before;
    return m;
}

void model_free(struct model *m)
{
    struct model *before = model;
    model = m;
    m->locks = 1;
    MediaPlayer_ResetPlaybackList(m->player);
    destroy_list(m->library);
    for (uint32_t i = 0; i < m->record_count; i++) {
        REQUIRE(!RV_FIELD(m->records[i], MediaRecord_entries, void *));
        free(m->records[i]);
    }
    free(m->freed_list);
    free(m->records);
    free(m->player);
    free(m->track_data);
    free(m);
    model = before == m ? NULL : before;
}

void model_set_kind(uint32_t song, uint32_t value)
{
    RV_FIELD(model->records[song], MediaRecord_media_kind, uint32_t) = value;
}

/* The record's oldest entry is the library's. */
struct MediaEntry *model_library_entry(uint32_t song)
{
    struct MediaEntry *entry =
        RV_FIELD(model->records[song], MediaRecord_entries, struct MediaEntry *);
    while (RV_FIELD(entry, MediaEntry_song_next_record_entry, struct MediaEntry *))
        entry = RV_FIELD(entry, MediaEntry_song_next_record_entry, struct MediaEntry *);
    return entry;
}

uint32_t model_song(const struct MediaEntry *entry)
{
    return RV_FIELD(RECORD(entry), RECORD_SONG, uint32_t);
}

uint32_t model_play_order(uint32_t *out, uint32_t capacity)
{
    uint32_t count = model_list() ? COUNT(ROOT(model_list())) : 0;
    REQUIRE(count <= capacity);
    for (uint32_t i = 0; i < count; i++)
        out[i] = model_song(PlaybackList_GetEntryByIndex(VIEW, i));
    return count;
}

uint32_t model_list_order(uint32_t *out, uint32_t capacity)
{
    uint32_t count = 0;
    if (model_list())
        for (struct MediaEntry *e = FIRST(ROOT(model_list())); e; e = NEXT(e)) {
            REQUIRE(count < capacity);
            out[count++] = model_song(e);
        }
    return count;
}

int32_t model_index(void)
{
    return INDEX;
}

uint32_t model_current_song(void)
{
    struct track *track = TRACK(MediaPlayer_current_track);
    return track ? track->song : UINT32_MAX;
}

int model_status(void)
{
    return STATE;
}

void model_check(void)
{
    struct MediaList *list = model_list();
    struct track *track = TRACK(MediaPlayer_current_track);
    REQUIRE(!model->locks && !model->string_caches);
    if (!list) {
        REQUIRE(!track && INDEX == -1);
        return;
    }
    uint32_t count = 0;
    struct MediaEntry *last = NULL;
    for (struct MediaEntry *e = FIRST(ROOT(list)); e; last = e, e = NEXT(e), count++) {
        REQUIRE(PREVIOUS(e) == last);
        REQUIRE(RV_FIELD(e, MediaEntry_parent, void *) == ROOT(list));
    }
    REQUIRE(LAST(ROOT(list)) == last && count == COUNT(ROOT(list)));
    REQUIRE(INDEX >= -1 && INDEX < (int32_t)count);
    if (track) {
        REQUIRE(INDEX >= 0);
        REQUIRE(PlaybackList_GetEntryByIndex(VIEW, INDEX) == track->entry);
        REQUIRE(ID(track->entry) == track->id && track->index == (uint32_t)INDEX);
        model_loaded();
        REQUIRE(track->started && track->heard == track->song);
        REQUIRE(model->artwork);
    }
    struct track *prepared = TRACK(MediaPlayer_prepared_track);
    if (prepared)
        REQUIRE(PlaybackList_GetEntryByIndex(VIEW, prepared->index) == prepared->entry);
}
