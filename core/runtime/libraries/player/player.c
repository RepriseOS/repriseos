/* SPDX-License-Identifier: GPL-3.0-only */

/* The core library player: the calls of rv_player.h over Apple's player and the
 * queue of player_queue.h. Apple's player mutex is recursive and its own functions
 * take it again, so a call holds it from its first read to its last write. */

#include "runtime/internal.h"
#include "runtime/services/ui_timer.h"
#include "osos.h"
#include "player_queue.h"
#include "rv_events.h"
#include "rv_media.h"
#include "rv_sites.h"

enum {
    VOLUME_MAX = 255,
    SKIP_TRACK = 3, /* MediaPlayer_SkipForward and _SkipBackward: a whole track */
    SETTLE_MS = 10,
    SETTLE_BUSY_MS = 500,
    HOLD_MS = 250,
    HOLD_LOOKS = 8,
    OUTPUT_PAGES = 32, /* of AudioOutputQueue_page_tags */
};

static struct player_queue queue;

/* The set doubles when it grows, so the old block is half the new one. */
static void *resize(void *block, uint32_t bytes)
{
    uint8_t *to = bytes ? rvx_alloc(NULL, bytes) : NULL;
    if (bytes && !to)
        return NULL;
    for (uint32_t i = 0; block && i < bytes / 2; i++)
        to[i] = ((const uint8_t *)block)[i];
    if (block)
        rvx_free(NULL, block);
    return to;
}

/* The position of a paused start. AudioOutputQueue_Rebuild puts silence before the
 * song and stamps its pages 0. The position is the stamp of the next page, so it
 * would stay 0 until Play, and Apple saves it as the bookmark of an audiobook. */
static struct {
    struct rvx_ui_timer timer;
    uint32_t entry_id, position_ms;
    uint8_t looks; /* left, 0 with nothing to hold */
} held;

/* The entry of the last paused start. Its load may still wait in the audio task. */
static uint32_t cued_id;

static uint32_t current_id(void *player)
{
    int32_t index = RV_FIELD(player, MediaPlayer_current_index, int32_t);
    struct MediaEntry *entry =
        index < 0 ? NULL : player_entry_at(player, (uint32_t)index);
    return entry ? player_entry_id(entry) : 0;
}

static int holding(void *player)
{
    return held.looks && NATIVE_CALL(MediaPlayer_IsPaused)(player) &&
           current_id(player) == held.entry_id;
}

static uint32_t position_of(void *player)
{
    uint32_t position = NATIVE_CALL(MediaPlayer_GetPosition)(player);
    return !position && holding(player) ? held.position_ms : position;
}

/* The audio worker rebuilds the output at its own time, so this looks again. */
static void hold(struct rvx_ui_timer *timer)
{
    void *player = NATIVE_CALL(MediaPlayer_GetInstance)();
    NATIVE_CALL(Mutex_Lock)((uint8_t *)player + MediaPlayer_mutex);
    if (!holding(player))
        held.looks = 0;
    else if (!NATIVE_CALL(MediaPlayer_GetPosition)(player)) {
        uint8_t *output = NATIVE_CALL(AudioOutputQueue_Get)();
        uint32_t *stamps = &RV_FIELD(output, AudioOutputQueue_page_tags, uint32_t);
        for (uint32_t i = 0; i < OUTPUT_PAGES; i++)
            if (!stamps[i])
                stamps[i] = held.position_ms;
        RV_FIELD(output, AudioOutputQueue_played_ms, uint32_t) = held.position_ms;
    }
    NATIVE_CALL(Mutex_Unlock)((uint8_t *)player + MediaPlayer_mutex);
    if (held.looks && --held.looks)
        rvx_ui_timer_start(timer, HOLD_MS);
}

static void hold_start(void *player, uint32_t position_ms)
{
    held.looks = 0;
    if (!position_ms)
        return;
    held.timer.fired = hold;
    rvx_ui_timer_init(&held.timer);
    held.entry_id = current_id(player);
    held.position_ms = position_ms;
    held.looks = HOLD_LOOKS;
    rvx_ui_timer_start(&held.timer, HOLD_MS);
}

static int install(void *player, uint32_t index)
{
    NATIVE_CALL(MediaPlayer_SetCurrentIndex)(player, (int)index, 1);
    return RV_FIELD(player, MediaPlayer_current_track, void *) != NULL;
}

/* 1 for the current entry while its track has not started. */
static int installed(void *player, uint32_t index)
{
    void *track = RV_FIELD(player, MediaPlayer_current_track, void *);
    return track && !RV_FIELD(track, MediaTrack_state, uint8_t) &&
           RV_FIELD(player, MediaPlayer_current_index, uint32_t) == index;
}

static void loaded(void)
{
    NATIVE_CALL(AudioWorker_WaitUntilIdle)(NATIVE_CALL(AudioWorker_Get)());
}

/* Whether a command of the player still waits in the audio task. The task takes all
 * commands off its queue before it applies them, so the flag is read second. */
static int audio_busy(void)
{
    uint8_t *worker = NATIVE_CALL(AudioWorker_Get)();
    return !NATIVE_CALL(AudioWorker_IsQueueEmpty)(worker) ||
           !*(volatile uint8_t *)(worker + AudioWorker_idle);
}

static int unloaded(void)
{
    return !*(void **)ADDR_Audio_StreamLoader;
}

/* Hands the current song to the audio task again, from the position. */
static void requeue(void *player, uint32_t position_ms)
{
    struct MediaTrack *track =
        RV_FIELD(player, MediaPlayer_current_track, struct MediaTrack *);
    uint32_t place = RV_FIELD(track, MediaTrack_list_index, uint32_t);
    void *worker = NATIVE_CALL(AudioWorker_Get)();
    NATIVE_CALL(MediaPlaybackSource_SetPendingStart)(
        *RV_FIELD(track, MediaTrack_playback_settings, void **), place, position_ms);
    if (NATIVE_CALL(MediaPlayer_IsPaused)(player))
        NATIVE_CALL(AudioWorker_QueueLoad)(worker, place);
    else
        NATIVE_CALL(AudioWorker_QueuePlay)(worker, place);
}

/* The first song after the boot waits until Apple's loader is ready, and a seek
 * before that stops the firmware. */
static void seek(void *player, uint32_t position_ms)
{
    held.looks = 0;
    if (!unloaded()) {
        NATIVE_CALL(MediaPlayer_Seek)(player, position_ms);
        return;
    }
    requeue(player, position_ms);
    hold_start(player, position_ms);
}

/* The audio task takes all its commands at once and resumes before it loads. A
 * Resume that meets the load of a paused start is lost. */
static int resume_waits(void *player)
{
    return cued_id && cued_id == current_id(player) &&
           NATIVE_CALL(MediaPlayer_IsPaused)(player) && (unloaded() || audio_busy());
}

/* A song that still loads is queued again to play. */
static void resume(void *player)
{
    int waits = resume_waits(player);
    uint32_t position_ms = waits ? position_of(player) : 0;
    cued_id = 0;
    NATIVE_CALL(MediaPlayer_Resume)(player);
    if (waits)
        requeue(player, position_ms);
}

static int watch_play(void);

/* Loads the track and leaves the output off, as MediaTrack_StartPaused does. That
 * one also seeks. The first song after the boot has no stream yet, and a seek
 * without a stream stops the firmware. The player counts as playing in between:
 * MediaPlayer_PlayIndex then starts the position timer and leaves the track alone,
 * and MediaPlayer_Pause ends the playing. */
static int start_paused(void *player, uint32_t index, uint32_t position_ms)
{
    int paused = NATIVE_CALL(MediaPlayer_IsPaused)(player);
    if (!installed(player, index) && !install(player, index))
        return 0;
    struct MediaTrack *track =
        RV_FIELD(player, MediaPlayer_current_track, struct MediaTrack *);
    uint32_t place = RV_FIELD(track, MediaTrack_list_index, uint32_t);
    RV_FIELD(track, MediaTrack_state, uint8_t) = MediaTrackState_Started;
    NATIVE_CALL(MediaTrack_ApplyPlaybackSettings)(track);
    if (position_ms)
        NATIVE_CALL(MediaPlaybackSource_SetPendingStart)(
            *RV_FIELD(track, MediaTrack_playback_settings, void **), place,
            position_ms);
    NATIVE_CALL(AudioWorker_QueueLoad)(NATIVE_CALL(AudioWorker_Get)(), place);
    cued_id = current_id(player);
    /* Without the hook a Play button before the end of the load is lost. */
    (void)watch_play();
    if (paused)
        return 1;
    RV_FIELD(player, MediaPlayer_play_state, uint8_t) = 1;
    NATIVE_CALL(MediaPlayer_PlayIndex)(player, (int)index, 0, 0, 0);
    NATIVE_CALL(MediaPlayer_Pause)(player);
    return 1;
}

/* The queue starts at `index`, and nothing plays: player_queue_play stored the index.
 * MediaPlayer_PlayIndex takes a position only then. The menus hear of a new song only
 * from a change of the index. */
static void announce(void *player, uint32_t index)
{
    RV_FIELD(player, MediaPlayer_current_index, int32_t) = -1;
    NATIVE_CALL(MediaPlayer_SetCurrentIndex)(player, (int)index, 0);
}

static int start(void *player, uint32_t index, uint32_t position_ms, int paused)
{
    /* The first use creates the Now Playing model. One that the screen creates has
     * missed the song and shows no title. */
    NATIVE_CALL(NowPlayingModel_Get)();
    if (RV_FIELD(player, MediaPlayer_current_index, uint32_t) == index) {
        if (NATIVE_CALL(MediaPlayer_IsStopped)(player))
            announce(player, index);
        else if (!paused && !installed(player, index)) {
            seek(player, position_ms);
            resume(player);
            return 1;
        }
    } else if (!paused && position_ms && !install(player, index)) {
        /* MediaPlayer_PlayIndex drops a position beyond the end of the song that is
         * current before it. */
        return 0;
    }
    if (!paused) {
        /* MediaPlayer_PlayIndex starts the current entry only from a stop. */
        if (installed(player, index))
            RV_FIELD(player, MediaPlayer_play_state, uint8_t) = 0;
        return NATIVE_CALL(MediaPlayer_PlayIndex)(player, (int)index, 0, position_ms,
                                                  0);
    }
    if (!start_paused(player, index, position_ms))
        return 0;
    hold_start(player, position_ms);
    return 1;
}

static uint32_t shuffle_orders(struct MediaList *list)
{
    return RV_FIELD(list, MediaList_shuffle_generation, uint32_t);
}

static const struct player_platform platform = {
    .resize = resize,
    .start = start,
    .install = install,
    .loaded = loaded,
    .shuffle_orders = shuffle_orders,
};

/* The player, locked, or NULL while the library reloads or a computer has the
 * disk. */
static void *lock(void)
{
    void *app = *(void **)ADDR_App;
    if (!rvx_ready() || !app ||
        RV_FIELD(app, App_disk_mode_state, uint8_t) != DiskModeState_Idle)
        return NULL;
    if (!queue.platform)
        player_queue_init(&queue, &platform);
    void *player = NATIVE_CALL(MediaPlayer_GetInstance)();
    NATIVE_CALL(Mutex_Lock)((uint8_t *)player + MediaPlayer_mutex);
    return player;
}

static int unlock(void *player, int result)
{
    NATIVE_CALL(Mutex_Unlock)((uint8_t *)player + MediaPlayer_mutex);
    return result;
}

/* After an edit of the queue. A failed rv_player_play can leave it empty. */
static int edited(void *player, int result)
{
    static uint32_t told = 1; /* the first generation */
    int changed = result == RV_OK || queue.generation != told;
    told = queue.generation;
    unlock(player, result);
    if (changed)
        rvx_event_feed(RV_EVENT_QUEUE, 0);
    return result;
}

/* Play-once entries. The feed runs on whatever task changes the song, with the
 * player locked. The entry that ended leaves the queue on the UI task. */
static void settle(struct rvx_ui_timer *timer)
{
    void *player = lock();
    if (!player)
        return;
    /* An index that moves waits for the audio task. Nothing needs the removal now,
     * so the removal waits and not the UI. */
    int busy = audio_busy();
    uint32_t removed = busy ? 0 : player_queue_settle(&queue, player);
    unlock(player, RV_OK);
    if (removed)
        rvx_event_feed(RV_EVENT_QUEUE, 0);
    if (busy)
        rvx_ui_timer_start(timer, SETTLE_BUSY_MS);
}

static struct rvx_ui_timer settle_timer = {.fired = settle};
static uint8_t watching;

static u32 notify(void *player, u32 event, const void *next)
{
    if (event == MediaPlayerEvent_ItemChanged && queue.once.count) {
        player_queue_note(&queue, player);
        if (queue.ended_count)
            rvx_ui_timer_start(&settle_timer, SETTLE_MS);
    }
    return rvx_next(next, (u32)player, event, 0, 0, 0, 0);
}

static const struct rvx_hook notify_hook = {RV_SITE_MediaPlayer_Notify_entry,
                                            (u32)notify, 0, RV_HOOK_MODE_FILTER, 0};

static int watch(void *player)
{
    if (!watching) {
        rvx_ui_timer_init(&settle_timer);
        if (rvx_bind_core(&notify_hook) != OK)
            return 0;
        watching = 1;
    }
    player_queue_note(&queue, player);
    return 1;
}

/* The Play button asks whether the player is stopped and leaves it alone then. A
 * queue built on an empty player starts here, and so does a paused start that still
 * loads. */
static u32 play_pressed(void *player, const void *next)
{
    NATIVE_CALL(Mutex_Lock)((uint8_t *)player + MediaPlayer_mutex);
    int waits = !has_track(player) && player_queue_count(player) &&
                player_queue_editable(player);
    if (waits) {
        waits = start(player, 0, 0, 0);
    } else if (resume_waits(player)) {
        resume(player);
        waits = 1;
    }
    NATIVE_CALL(Mutex_Unlock)((uint8_t *)player + MediaPlayer_mutex);
    return waits ? 1 : rvx_next(next, (u32)player, 0, 0, 0, 0, 0);
}

static const struct rvx_hook play_hook = {RV_SITE_MediaPlayer_ToggleStopped_call,
                                          (u32)play_pressed, 0, RV_HOOK_MODE_FILTER, 0};

static int watch_play(void)
{
    static uint8_t bound;
    if (!bound)
        bound = rvx_bind_core(&play_hook) == OK;
    return bound;
}

int rv_player_get(struct rv_player_state *out)
{
    if (!out || out->size < sizeof *out)
        return RV_BAD_ARGUMENT;
    void *player = lock();
    if (!player)
        return RV_NOT_READY;
    static const uint8_t repeats[] = {
        [MediaPlayerRepeat_Off] = RV_PLAYER_REPEAT_OFF,
        [MediaPlayerRepeat_One] = RV_PLAYER_REPEAT_ONE,
        [MediaPlayerRepeat_All] = RV_PLAYER_REPEAT_ALL,
    };
    int track = has_track(player);
    uint32_t repeat = 0, order = 0;
    if (player_list(player)) {
        repeat = NATIVE_CALL(MediaPlayer_GetRepeatMode)(player);
        order = NATIVE_CALL(MediaPlayer_GetPlaybackOrder)(player);
    }
    *out = (struct rv_player_state){
        .size = sizeof *out,
        .generation = player_queue_sync(&queue, player),
        .count = player_queue_count(player),
        .index = track ? RV_FIELD(player, MediaPlayer_current_index, int32_t) : -1,
        .volume = RV_FIELD(NATIVE_CALL(Volume_Get)(), Volume_current, uint32_t),
        .status = NATIVE_CALL(MediaPlayer_IsPlaying)(player)  ? RV_PLAYER_PLAYING
                  : NATIVE_CALL(MediaPlayer_IsPaused)(player) ? RV_PLAYER_PAUSED
                                                              : RV_PLAYER_STOPPED,
        .shuffle = (uint8_t)(RV_PLAYER_SHUFFLE_OFF + order),
        .repeat = repeat < sizeof repeats ? repeats[repeat] : RV_PLAYER_REPEAT_OFF,
        .editable = (uint8_t)player_queue_editable(player),
    };
    if (track) {
        uint32_t storage[MediaItem_bytes / 4];
        struct MediaItem *item = (struct MediaItem *)storage;
        NATIVE_CALL(MediaItem_InitFromRecord)(item, NULL, 0);
        NATIVE_CALL(MediaPlayer_GetCurrentItem)(player, item);
        out->position_ms = position_of(player);
        out->duration_ms = NATIVE_CALL(MediaItem_GetDurationMs)(item);
        NATIVE_CALL(MediaItem_Destroy)(item);
    }
    return unlock(player, RV_OK);
}

int rv_player_item(int32_t index, struct rv_media_item *item)
{
    struct MediaItem *out = (struct MediaItem *)item;
    if (!out)
        return RV_BAD_ARGUMENT;
    NATIVE_CALL(MediaItem_InitFromRecord)(out, NULL, 0);
    if (index < -1)
        return RV_BAD_ARGUMENT;
    void *player = lock();
    if (!player)
        return RV_NOT_READY;
    if (index < 0) {
        if (has_track(player))
            NATIVE_CALL(MediaPlayer_GetCurrentItem)(player, out);
    } else if ((uint32_t)index < player_queue_count(player)) {
        NATIVE_CALL(MediaPlayer_GetItemAtIndex)(player, (uint32_t)index, out);
    }
    return unlock(player,
                  RV_FIELD(out, MediaItem_record, void *) ? RV_OK : RV_NOT_FOUND);
}

int rv_player_playing_set(rv_extension_handle self, int playing)
{
    if (!self)
        return RV_BAD_ARGUMENT;
    void *player = lock();
    if (!player)
        return RV_NOT_READY;
    int result = RV_OK;
    if (!playing)
        NATIVE_CALL(MediaPlayer_Pause)(player);
    else if (has_track(player))
        resume(player);
    else if (!player_queue_count(player))
        result = RV_NOT_FOUND;
    else
        result = start(player, 0, 0, 0) ? RV_OK : RV_CONFLICT;
    return unlock(player, result);
}

int rv_player_seek(rv_extension_handle self, uint32_t position_ms)
{
    if (!self)
        return RV_BAD_ARGUMENT;
    void *player = lock();
    if (!player)
        return RV_NOT_READY;
    if (!has_track(player))
        return unlock(player, RV_NOT_FOUND);
    seek(player, position_ms);
    return unlock(player, RV_OK);
}

int rv_player_skip(rv_extension_handle self, int direction)
{
    if (!self || (direction != 1 && direction != -1))
        return RV_BAD_ARGUMENT;
    void *player = lock();
    if (!player)
        return RV_NOT_READY;
    if (!has_track(player))
        return unlock(player, RV_NOT_FOUND);
    if (direction > 0)
        NATIVE_CALL(MediaPlayer_SkipForward)(player, SKIP_TRACK);
    else
        NATIVE_CALL(MediaPlayer_SkipBackward)(player, SKIP_TRACK);
    return unlock(player, RV_OK);
}

int rv_player_order_set(rv_extension_handle self, int shuffle, int repeat)
{
    static const uint8_t repeats[RV_PLAYER_REPEAT_COUNT] = {
        [RV_PLAYER_REPEAT_OFF] = MediaPlayerRepeat_Off,
        [RV_PLAYER_REPEAT_ONE] = MediaPlayerRepeat_One,
        [RV_PLAYER_REPEAT_ALL] = MediaPlayerRepeat_All,
    };
    if (!self || (unsigned)shuffle >= RV_PLAYER_SHUFFLE_COUNT ||
        (unsigned)repeat >= RV_PLAYER_REPEAT_COUNT)
        return RV_BAD_ARGUMENT;
    void *player = lock();
    if (!player)
        return RV_NOT_READY;
    if (!player_list(player))
        return unlock(player, RV_NOT_FOUND);
    int result = RV_OK;
    if (shuffle != RV_PLAYER_SHUFFLE_USER) {
        uint32_t order = (uint32_t)(shuffle - RV_PLAYER_SHUFFLE_OFF);
        if (has_track(player))
            loaded(); /* the current entry gets another index */
        NATIVE_CALL(MediaPlayer_SetPlaybackOrder)(player, order);
        if (NATIVE_CALL(MediaPlayer_GetPlaybackOrder)(player) != order)
            result = RV_UNSUPPORTED;
    }
    if (repeat != RV_PLAYER_REPEAT_USER) {
        NATIVE_CALL(MediaPlayer_SetRepeatMode)(player, repeats[repeat]);
        if (NATIVE_CALL(MediaPlayer_GetRepeatMode)(player) != repeats[repeat])
            result = RV_UNSUPPORTED;
    }
    return unlock(player, result);
}

int rv_player_volume_set(rv_extension_handle self, uint32_t level)
{
    if (!self || level > VOLUME_MAX)
        return RV_BAD_ARGUMENT;
    void *player = lock();
    if (!player)
        return RV_NOT_READY;
    unlock(player, RV_OK);
    NATIVE_CALL(App_ApplyVolume)(*(void **)ADDR_App, level);
    return RV_OK;
}

int rv_player_play(rv_extension_handle self, const struct rv_media_selection *list,
                   const struct rv_player_options *options)
{
    if (!self)
        return RV_BAD_ARGUMENT;
    void *player = lock();
    if (!player)
        return RV_NOT_READY;
    struct player_source source;
    struct player_plan plan;
    int result = player_source_from_selection(&source, list, 0);
    if (result == RV_OK && !source.count)
        result = RV_UNSUPPORTED;
    if (result == RV_OK)
        result = player_plan_make(&plan, options, source.count);
    if (result == RV_OK)
        result = player_queue_play(&queue, player, &source, &plan);
    return edited(player, result);
}

int rv_queue_play(rv_extension_handle self, uint32_t index, uint32_t position_ms,
                  uint32_t generation)
{
    if (!self || !generation)
        return RV_BAD_ARGUMENT;
    void *player = lock();
    if (!player)
        return RV_NOT_READY;
    int result = RV_OK;
    if (generation != player_queue_sync(&queue, player))
        result = RV_CONFLICT;
    else if (index >= player_queue_count(player))
        result = RV_BAD_ARGUMENT;
    else if (!start(player, index, position_ms, 0))
        result = RV_CONFLICT;
    return unlock(player, result);
}

int rv_queue_insert(rv_extension_handle self, const struct rv_media_selection *items,
                    uint32_t at, uint32_t flags, uint32_t generation,
                    uint32_t *first_id)
{
    if (!self)
        return RV_BAD_ARGUMENT;
    void *player = lock();
    if (!player)
        return RV_NOT_READY;
    struct player_source source;
    int result = player_source_from_selection(&source, items, 1);
    if (result == RV_OK && (flags & RV_QUEUE_ONCE) && !watch(player))
        result = RV_NO_MEMORY;
    if (result == RV_OK && !has_track(player) && !watch_play())
        result = RV_NO_MEMORY;
    if (result == RV_OK)
        result = player_queue_insert(&queue, player, &source, at, flags, generation,
                                     first_id);
    return edited(player, result);
}

int rv_queue_remove(rv_extension_handle self, uint32_t index, uint32_t count,
                    uint32_t generation)
{
    if (!self)
        return RV_BAD_ARGUMENT;
    void *player = lock();
    if (!player)
        return RV_NOT_READY;
    return edited(player,
                  player_queue_remove(&queue, player, index, count, generation));
}

int rv_queue_move(rv_extension_handle self, uint32_t from, uint32_t to,
                  uint32_t generation)
{
    if (!self)
        return RV_BAD_ARGUMENT;
    void *player = lock();
    if (!player)
        return RV_NOT_READY;
    return edited(player, player_queue_move(&queue, player, from, to, generation));
}

int rv_queue_clear(rv_extension_handle self, uint32_t generation)
{
    if (!self)
        return RV_BAD_ARGUMENT;
    void *player = lock();
    if (!player)
        return RV_NOT_READY;
    return edited(player, player_queue_clear(&queue, player, generation));
}

int rv_queue_entry_get(uint32_t index, struct rv_queue_entry *out)
{
    void *player = lock();
    if (!player)
        return RV_NOT_READY;
    return unlock(player, player_queue_entry_get(&queue, player, index, out));
}

int rv_queue_index_of(uint32_t id, uint32_t *index, uint32_t *generation)
{
    if (!index)
        return RV_BAD_ARGUMENT;
    void *player = lock();
    if (!player)
        return RV_NOT_READY;
    if (generation)
        *generation = player_queue_sync(&queue, player);
    return unlock(player, player_queue_index_of(player, id, index));
}

/* The library of the main browser, or NULL. */
static void *track_data(void)
{
    void *app = *(void **)ADDR_App;
    if (!rvx_ready() || !app ||
        RV_FIELD(app, App_disk_mode_state, uint8_t) != DiskModeState_Idle)
        return NULL;
    void *browser = RV_FIELD(app, App_browser, void *);
    void *owner = browser ? NATIVE_CALL(MediaBrowser_GetOwner)(browser) : NULL;
    void *data = owner ? RV_FIELD(owner, MediaBrowser_track_data, void *) : NULL;
    return data && NATIVE_CALL(TrackData_IsValid)(data) ? data : NULL;
}

static uint32_t generation_of(const void *record)
{
    uint32_t storage[MediaItem_bytes / 4];
    struct MediaItem *item = (struct MediaItem *)storage;
    NATIVE_CALL(MediaItem_InitFromRecord)(item, (void *)record, 0);
    uint32_t generation = RV_FIELD(item, MediaItem_generation, uint32_t);
    NATIVE_CALL(MediaItem_Destroy)(item);
    return generation;
}

int rv_media_records_get(struct rv_media_records *out)
{
    if (!out || out->size < sizeof *out)
        return RV_BAD_ARGUMENT;
    void *data = track_data();
    if (!data)
        return RV_NOT_READY;
    const void *first = RV_FIELD(data, TrackData_records, const void *);
    *out = (struct rv_media_records){
        .size = sizeof *out,
        .first = first,
        .count = first ? RV_FIELD(data, TrackData_record_count, uint32_t) : 0,
        .library_generation = first ? generation_of(first) : 0,
    };
    return RV_OK;
}

int rv_media_record_item(const void *record, struct rv_media_item *item)
{
    struct MediaItem *out = (struct MediaItem *)item;
    if (!out)
        return RV_BAD_ARGUMENT;
    NATIVE_CALL(MediaItem_InitFromRecord)(out, NULL, 0);
    if (!record)
        return RV_BAD_ARGUMENT;
    void *data = track_data();
    if (!data)
        return RV_NOT_READY;
    if (RV_FIELD(record, MediaRecord_track_data, void *) != data)
        return RV_NOT_FOUND;
    NATIVE_CALL(MediaItem_InitFromRecord)(out, (void *)record, 0);
    return RV_OK;
}

static int records_count(const struct rv_media_selection *selection, uint32_t *count)
{
    *count = selection->value;
    return RV_OK;
}

static int records_get(const struct rv_media_selection *selection, uint32_t index,
                       struct rv_media_item *out)
{
    const void *const *records = selection->owner;
    /* A record of NULL leaves an item that is not valid. */
    int result =
        rv_media_record_item(index < selection->value ? records[index] : NULL, out);
    return index < selection->value ? result : RV_NOT_FOUND;
}

int rv_media_selection_records(rv_extension_handle self, const void *const *records,
                               uint32_t count, uint32_t library_generation,
                               struct rv_media_selection *out)
{
    if (!self || !records || !count || !out)
        return RV_BAD_ARGUMENT;
    struct rv_media_records library = {.size = sizeof library};
    int result = rv_media_records_get(&library);
    if (result != RV_OK)
        return result;
    if (library.library_generation != library_generation)
        return RV_CONFLICT;
    *out = (struct rv_media_selection){
        .size = sizeof *out,
        .owner = records,
        .value = count,
        .count = records_count,
        .get = records_get,
    };
    return RV_OK;
}

const struct rvx_library rvx_library __attribute__((used, section(".rvx.overlay"))) = {
    RVX_LIBRARY_MAGIC, rvx_library_exports, NULL, NULL, NULL};
