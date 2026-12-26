/* SPDX-License-Identifier: GPL-3.0-only */

/* The records of TRACK_ENDED. The rules for a track's start, its end and the time
 * listened are those of extensions/playback-log/main.c, by paviro, lgreitis, MeowIce,
 * brilliant-alien and Philomat3001.
 *
 * The hooks around a track's end run with MediaPlayer_mutex held. tracks_observe also
 * runs without it: Apple posts some player events unlocked. */

#include "feeds.h"
#include "osos.h"
#include "rv_media.h"

enum { HFS_TO_UNIX = 2082844800u };

static struct {
    void *track;
    const void *record;
    uint32_t last_us, listened_ms, rest_us, start_local, start_utc;
    uint8_t running, started, ended;
} heard;

/* Set while MediaPlayer_AdvanceTrack (next and previous) changes the track. */
static uint8_t advancing;

void tracks_start(void)
{
    heard.track = NULL;
    heard.running = heard.started = heard.ended = 0;
}

static void *current_track(void *player)
{
    return RV_FIELD(player, MediaPlayer_current_track, void *);
}

static struct MediaItem *item_of(void *track)
{
    return (struct MediaItem *)((uint8_t *)track + MediaTrack_item);
}

static int sounding(void *track)
{
    uint8_t state = RV_FIELD(track, MediaTrack_state, uint8_t);
    return state == MediaTrackState_Started || state == MediaTrackState_StartedLoaded;
}

static void clocks(uint32_t *local, uint32_t *utc)
{
    uint8_t date[DateTime_bytes] __attribute__((aligned(4))) = {0};
    NATIVE_CALL(RTC_ReadDateTime)((struct DateTime *)date);
    *local = (uint32_t)NATIVE_CALL(DateTime_ToUnixSeconds)(date, 0);
    *utc = NATIVE_CALL(DateTime_ToHfsSeconds)(date, 1) - HFS_TO_UNIX;
}

/* The player reports about once a second. The microsecond clock wraps after 71
 * minutes, and the difference holds across one wrap. */
static void tick(void)
{
    uint32_t now = NATIVE_CALL(Clock_GetMicroseconds)();
    if (heard.running) {
        uint32_t us = now - heard.last_us;
        uint32_t ms = us / 1000;
        heard.rest_us += us % 1000;
        ms += heard.rest_us / 1000;
        heard.rest_us %= 1000;
        heard.listened_ms =
            UINT32_MAX - heard.listened_ms < ms ? UINT32_MAX : heard.listened_ms + ms;
    }
    heard.last_us = now;
}

void tracks_observe(void *player)
{
    tick();
    void *track = current_track(player);
    const void *record =
        track ? RV_FIELD(track, MediaTrack_record, const void *) : NULL;
    if (track != heard.track || (track && record != heard.record) ||
        (track && heard.ended && sounding(track))) {
        heard.track = track;
        heard.record = record;
        heard.listened_ms = heard.rest_us = 0;
        heard.started = heard.ended = 0;
    }
    heard.running = track && !heard.ended && sounding(track) &&
                    RV_FIELD(player, MediaPlayer_play_state, uint8_t) == 1 &&
                    !RV_FIELD(player, MediaPlayer_scan_direction, uint8_t);
    if (heard.running && !heard.started) {
        clocks(&heard.start_local, &heard.start_utc);
        heard.started = 1;
    }
}

/* An IEEE single as an integer, without the float library. */
static uint32_t whole(uint32_t bits)
{
    int exponent = (int)(bits >> 23 & 0xff) - 127;
    if (bits >> 31 || exponent < 0 || exponent > 23)
        return 0;
    return ((bits & 0x7fffff) | 0x800000) >> (23 - exponent);
}

struct counts {
    uint32_t plays, skips;
};

static struct counts counts_of(struct MediaItem *item)
{
    return (struct counts){rv_media_item_value(item, MediaItem_play_count_method),
                           rv_media_item_value(item, MediaItem_skip_count_method)};
}

static const char *text_of(struct MediaItem *item, uint32_t method,
                           struct NativeString *string)
{
    typedef void (*Get)(struct MediaItem *, struct NativeString *);
    NATIVE_CALL(NativeString_InitEmpty)(string);
    RV_METHOD(item, method, Get)(item, string);
    return NATIVE_CALL(NativeString_GetUtf8)(string);
}

static void report(struct MediaItem *item, uint8_t state, uint32_t position_ms,
                   uint8_t ending, struct counts before)
{
    static const uint16_t methods[RV_TRACK_TEXT_COUNT] = {
        [RV_TRACK_TEXT_TITLE] = MediaItem_title_method,
        [RV_TRACK_TEXT_ARTIST] = MediaItem_artist_method,
        [RV_TRACK_TEXT_ALBUM] = MediaItem_album_method,
        [RV_TRACK_TEXT_GENRE] = MediaItem_genre_method,
        [RV_TRACK_TEXT_COMPOSER] = MediaItem_composer_method,
    };
    const uint8_t *record = RV_FIELD(item, MediaItem_record, const uint8_t *);
    if (!heard.listened_ms || !record)
        return;
    void *player = NATIVE_CALL(MediaPlayer_GetInstance)();
    void *view = (uint8_t *)player + MediaPlayer_playback_view;
    struct counts after = counts_of(item);
    struct rv_track_ended ended = {
        .persistent_id = {RV_FIELD(record, MediaRecord_dbid, uint32_t),
                          RV_FIELD(record, MediaRecord_dbid + 4, uint32_t)},
        .media_kind = RV_FIELD(record, MediaRecord_media_kind, uint32_t),
        .start_local = heard.start_local,
        .start_utc = heard.start_utc,
        .listened_ms = heard.listened_ms,
        .length_ms = NATIVE_CALL(MediaItem_GetDurationMs)(item),
        .position_ms = position_ms,
        .plays_before = before.plays,
        .plays = after.plays,
        .skips_before = before.skips,
        .skips = after.skips,
        .sample_rate = whole(RV_FIELD(record, MediaRecord_sample_rate, uint32_t)),
        .track = (uint16_t)rv_media_item_value(item, MediaItem_track_number_method),
        .disc = (uint16_t)rv_media_item_value(item, MediaItem_disc_number_method),
        .year = (uint16_t)rv_media_item_value(item, MediaItem_year_method),
        .bitrate = (uint16_t)rv_media_item_value(item, MediaItem_bitrate_method),
        .ending = ending,
        .counted = state == MediaTrackState_Counted || after.plays > before.plays,
        .rating = (uint8_t)rv_media_item_value(item, MediaItem_rating_method),
        .shuffle = NATIVE_CALL(MediaPlayer_IsShuffleEnabled)(player) != 0,
        .repeat = NATIVE_CALL(MediaPlayer_IsRepeatOne)(player)   ? 1
                  : NATIVE_CALL(MediaPlayer_IsRepeatAll)(player) ? 2
                                                                 : 0,
    };
    clocks(&ended.end_local, &ended.end_utc);
    if (NATIVE_CALL(MediaListView_IsValid)(view)) {
        ended.queue_position =
            RV_FIELD(player, MediaPlayer_current_index, uint32_t) + 1;
        ended.queue_length = NATIVE_CALL(MediaListView_GetCount)(view);
    }
    uint32_t storage[RV_TRACK_TEXT_COUNT][NativeString_bytes / 4];
    const char *text[RV_TRACK_TEXT_COUNT];
    for (uint32_t i = 0; i < RV_TRACK_TEXT_COUNT; i++)
        text[i] = text_of(item, methods[i], (struct NativeString *)storage[i]);
    events_feed_track(&ended, text);
    for (uint32_t i = 0; i < RV_TRACK_TEXT_COUNT; i++)
        NATIVE_CALL(NativeString_Destroy)((struct NativeString *)storage[i]);
}

/* Whether the end of `track` is one to report. */
static int ends(void *track)
{
    tick();
    return track && track == current_track(NATIVE_CALL(MediaPlayer_GetInstance)()) &&
           track == heard.track && heard.started && !heard.ended &&
           NATIVE_CALL(MediaItem_IsValid)(item_of(track));
}

/* Apple's finish updates the counters. The track outlives it in the caller. */
static u32 finish(void *track, u32 position_ms, uint8_t ending, const void *next)
{
    int reported = ends(track) && RV_FIELD(track, MediaTrack_state, uint8_t) !=
                                      MediaTrackState_Stopped;
    uint8_t state = 0;
    struct counts before = {0};
    if (reported) {
        heard.running = 0;
        heard.ended = 1;
        state = RV_FIELD(track, MediaTrack_state, uint8_t);
        before = counts_of(item_of(track));
    }
    u32 result = rvx_next(next, (u32)track, position_ms, 0, 0, 0, 0);
    if (reported)
        report(item_of(track), state, position_ms,
               state == MediaTrackState_Counted ? RV_TRACK_ENDING_END : ending, before);
    return result;
}

/* MediaPlayer_AdvanceTrack can finish the current track itself. */
u32 tracks_skip(void *track, u32 position_ms, const void *next)
{
    return finish(track, position_ms, RV_TRACK_ENDING_SKIP, next);
}

/* The natural end, next, previous, another selection or a stop. */
u32 tracks_release(void *track, u32 position_ms, const void *next)
{
    return finish(track, position_ms,
                  advancing ? RV_TRACK_ENDING_SKIP : RV_TRACK_ENDING_CHANGE, next);
}

u32 tracks_advance(void *player, u32 index, u32 flags, const void *next)
{
    advancing = 1;
    u32 result = rvx_next(next, (u32)player, index, flags, 0, 0, 0);
    advancing = 0;
    return result;
}

u32 tracks_event(void *player, u32 event, const void *next)
{
    tracks_observe(player);
    u32 result = rvx_next(next, (u32)player, event, 0, 0, 0, 0);
    tracks_observe(player);
    return result;
}

/* The song was played far enough for Apple to count it. */
u32 tracks_complete(void *track, const void *next)
{
    int reported = ends(track) && RV_FIELD(track, MediaTrack_state, uint8_t) ==
                                      MediaTrackState_StartedLoaded;
    struct counts before = reported ? counts_of(item_of(track)) : (struct counts){0};
    u32 result = rvx_next(next, (u32)track, 0, 0, 0, 0, 0);
    if (reported &&
        RV_FIELD(track, MediaTrack_state, uint8_t) == MediaTrackState_Counted) {
        heard.running = 0;
        heard.ended = 1;
        report(item_of(track), MediaTrackState_Counted,
               NATIVE_CALL(MediaItem_GetDurationMs)(item_of(track)),
               RV_TRACK_ENDING_END, before);
    }
    return result;
}
