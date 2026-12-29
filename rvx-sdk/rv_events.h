/* SPDX-License-Identifier: GPL-3.0-only */

/* Events, the library `events` (API 3.0). A module names its
 * events in the manifest and handles them in the descriptor's callback
 * `void (*event)(uint32_t event, uint32_t value)`, on the UI task.
 *
 * An event means "this changed, read the state". Changes that come close
 * together give one call. An event never loads a module. */

#ifndef RV_EVENTS_H
#define RV_EVENTS_H
#include "rv_api.h"
#include <stdint.h>

/* A module receives the events of one burst in this order. `value` is 0
 * where the comment names none. */
enum rv_event {
    RV_EVENT_NONE,
    RV_EVENT_TRACK_ENDED, /* read the records with rv_event_track_ended */
    RV_EVENT_SONG,
    RV_EVENT_CHAPTER,
    RV_EVENT_ARTWORK,
    RV_EVENT_POSITION, /* about once a second; waits while the screen is dark */
    RV_EVENT_PLAY_STATE,
    RV_EVENT_PLAY_ORDER,
    RV_EVENT_QUEUE,
    RV_EVENT_VOLUME,    /* the level */
    RV_EVENT_HOLD_SWITCH, /* 1 locked, 0 unlocked */
    RV_EVENT_DISK_MODE, /* 1 started, 0 ended */
    RV_EVENT_LIBRARY,
    RV_EVENT_BACKLIGHT, /* the backlight state */
    RV_EVENT_WAKE,
    RV_EVENT_CLOCK_SET,
    RV_EVENT_MINUTE, /* local minutes after midnight; waits while the screen is dark,
                      * unless the manifest has the capability background */
    RV_EVENT_POWER,  /* the charger */
    RV_EVENT_ALARM,
    RV_EVENT_BATTERY, /* its level or the charger; needs a call of rv_battery_get before */
    RV_EVENT_RADIO,   /* of rv_radio_get or the presets; needs a call of rv_radio_get before */
    RV_EVENT_COUNT,
};

#define RV_EVENT_BIT(event) (1u << (event))

enum rv_track_ending {
    RV_TRACK_ENDING_NONE,
    RV_TRACK_ENDING_END,    /* played to its end, or far enough for Apple to count it */
    RV_TRACK_ENDING_SKIP,   /* next or previous */
    RV_TRACK_ENDING_CHANGE, /* another selection, or stop */
};

enum {
    /* A track brings the texts RV_MEDIA_TEXT_TITLE to RV_MEDIA_TEXT_COMPOSER. */
    RV_TRACK_TEXT_COUNT = RV_MEDIA_TEXT_COMPOSER + 1,
    RV_TRACK_TEXT_MAX = 256, /* one text with its NUL */
    RV_TRACK_TEXTS_BYTES = RV_TRACK_TEXT_COUNT * RV_TRACK_TEXT_MAX,
};

/* One track that ended. Times of day are seconds since 1970. The fields and the
 * endings are those of a log row in extensions/playback-log/main.c, by paviro,
 * lgreitis, MeowIce, brilliant-alien and Philomat3001. */
struct rv_track_ended {
    uint32_t size;             /* the caller sets it to sizeof(struct rv_track_ended) */
    uint32_t persistent_id[2]; /* low word first */
    uint32_t media_kind;
    uint32_t start_local, start_utc, end_local, end_utc;
    uint32_t listened_ms, length_ms, position_ms;
    uint32_t plays_before, plays, skips_before, skips;
    uint32_t sample_rate;
    uint32_t queue_position, queue_length; /* position from 1; 0 without a queue */
    uint16_t track, disc, year, bitrate;
    uint8_t ending;  /* enum rv_track_ending */
    uint8_t counted; /* 1 when Apple counted a play */
    uint8_t rating;  /* 0 to 100 */
    uint8_t shuffle; /* 0 or 1 */
    uint8_t repeat;  /* 0 off, 1 one, 2 all */
    uint8_t reserved;
    /* where each text starts in the caller's buffer */
    uint16_t text[RV_TRACK_TEXT_COUNT];
};

/* Switches events of the extension's loaded modules off and on again, for a feature
 * the user turns off. `events` holds RV_EVENT_BIT of each. A module listens to all
 * its events once its entry has returned: call this from `setting_changed`, which
 * runs with RV_SETTING_KEY_ALL after the load. RV_BAD_ARGUMENT when no loaded module
 * lists one of the events, so also in the entry. RV_CONFLICT when the core cannot
 * watch one now. Without a listener the core does no work for an event. */
int(rv_event_listen)(rv_extension_handle self, uint32_t events, int on);

/* The next track that ended, oldest first. Set out->size first. RV_NOT_FOUND when all
 * are read, RV_BAD_ARGUMENT for a wrong size or a `text` that is too small. `text`
 * takes the texts, RV_TRACK_TEXTS_BYTES are always enough. `lost` counts the tracks
 * dropped since the last read because they were not read in time. It may be NULL. */
int(rv_event_track_ended)(rv_extension_handle self, struct rv_track_ended *out,
                          char *text, uint32_t capacity, uint32_t *lost);

#endif
