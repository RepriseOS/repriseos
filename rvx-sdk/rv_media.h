/* SPDX-License-Identifier: GPL-3.0-only */

/* Media items, and the Apple objects a UI callback hands out: the player, song
 * models and screen controllers. A `const void *item` takes a struct
 * rv_media_item or Apple's struct MediaItem, which are the same memory. The
 * player's items and lists are read with the player locked. UI task. */

#ifndef RV_MEDIA_H
#define RV_MEDIA_H
#include "osos-2.0.5.h"
#include "rv_api.h"
#include "rv_libc.h"
#include <stddef.h>

_Static_assert(sizeof(struct rv_media_item) >= MediaItem_bytes, "rv_media_item");

/* The item for a call of Apple's. */
static inline struct MediaItem *rv_media_item(const void *item)
{
    return (struct MediaItem *)item;
}

/* The call that filled the item found one. It does not tell whether the library
 * has reloaded since: Apple's check passes every item of a list or the queue. */
static inline int rv_media_item_valid(const void *item)
{
    return item && RV_FIELD(item, MediaItem_record, void *) &&
           MediaItem_IsValid(rv_media_item(item));
}

/* Two items view the same record; the generation tells a record reused after
 * a library reload apart. */
static inline int rv_media_item_same(const void *a, const void *b)
{
    return RV_FIELD(a, MediaItem_record, void *) == RV_FIELD(b, MediaItem_record, void *) &&
           RV_FIELD(a, MediaItem_generation, uint32_t) ==
               RV_FIELD(b, MediaItem_generation, uint32_t);
}

/* The id of the item's cover for rv_cover_get, as rv_media_row gives it for a row. 0 for
 * none, and for a file outside the library. */
static inline uint32_t rv_media_item_artwork(const void *item)
{
    void *browser = App ? RV_FIELD(App, App_browser, void *) : NULL;
    if (!browser || !rv_media_item_valid(item))
        return 0;
    return MediaBrowser_GetRecordArtworkId(browser, RV_FIELD(item, MediaItem_record, void *));
}

/* A getter of the item's vtable that returns a word: MediaItem_duration_method,
 * MediaItem_year_method and the rest. */
static inline uint32_t rv_media_item_value(const void *item, uint32_t slot)
{
    typedef uint32_t (*getter)(const void *);
    return RV_METHOD(item, slot, getter)(item);
}

/* The texts that have no rv_media_text. `slot` is a getter of the item's vtable
 * that fills a NativeString, such as MediaItem_grouping_method. `string`
 * is initialised here and its UTF-8 returned, NULL when empty; the caller
 * destroys `string` once done with the text. */
static inline const char *rv_media_item_native_text(const void *item, uint32_t slot,
                                                    struct NativeString *string)
{
    typedef void (*getter)(const void *, struct NativeString *);
    NativeString_InitEmpty(string);
    RV_METHOD(item, slot, getter)(item, string);
    const char *text = NativeString_GetUtf8(string);
    return text && *text ? text : NULL;
}

/* A text of the item in UTF-8, cut to fit `capacity` with its NUL. Returns its
 * length, 0 for an empty text and for an item that is not valid. */
static inline uint32_t rv_media_item_text(const void *item, enum rv_media_text text,
                                          char *out, uint32_t capacity)
{
    static const uint8_t slots[] = {
        [RV_MEDIA_TEXT_TITLE] = MediaItem_title_method,
        [RV_MEDIA_TEXT_ARTIST] = MediaItem_artist_method,
        [RV_MEDIA_TEXT_ALBUM] = MediaItem_album_method,
        [RV_MEDIA_TEXT_GENRE] = MediaItem_genre_method,
        [RV_MEDIA_TEXT_COMPOSER] = MediaItem_composer_method,
    };
    if ((uint32_t)text >= sizeof slots || !rv_media_item_valid(item))
        return rv_copy_utf8(out, capacity, NULL);
    uintptr_t string[NativeString_bytes / sizeof(uint32_t)];
    uint32_t length = rv_copy_utf8(
        out, capacity,
        rv_media_item_native_text(item, slots[text], (struct NativeString *)string));
    NativeString_Destroy((struct NativeString *)string);
    return length;
}

/* The MediaPlayer with its mutex taken, so the playback task cannot change the
 * current track or the playing list until rv_player_unlock. NULL while the iPod
 * starts, before the extension's `ready`: call rv_player_unlock only with a
 * player. */
static inline void *rv_player_lock(void)
{
    void *player = MediaPlayer_Instance;
    if (player)
        Mutex_Lock((uint8_t *)player + MediaPlayer_mutex);
    return player;
}

static inline void rv_player_unlock(void *player)
{
    Mutex_Unlock((uint8_t *)player + MediaPlayer_mutex);
}

/* 1 while the player plays; 0 when it is stopped or paused, and before `ready`. */
static inline int rv_player_playing(void)
{
    void *player = MediaPlayer_Instance;
    return player && MediaPlayer_IsPlaying(player);
}

/* Milliseconds since the power controller last restarted its backlight
 * timer. Every button or wheel input restarts it, on battery and on
 * external power, whatever the Backlight setting. Playback does not
 * restart it. The deadline is the restart plus one period. Counts up to
 * about 71 minutes, then starts again from 0. */
static inline uint32_t rv_input_idle_ms(void)
{
    const uint8_t *power = PowerController_Instance;
    if (!power)
        return 0;
    const uint8_t *timer = power + PowerController_backlight_timer;
    uint32_t restart = RV_FIELD(timer, EventTimer_deadline_us, uint32_t) -
                       RV_FIELD(timer, EventTimer_period_ms, uint32_t) * 1000;
    return (Clock_GetMicroseconds() - restart) / 1000;
}

/* 1 while the iPod's own button is down, 0 for the buttons of a remote. For
 * what repeats while a button stays down: start at RV_INPUT_KIND_LONG_PRESS,
 * ask in every tick and stop at 0, since no release follows a long press.
 * Stop at RV_INPUT_KIND_HOLD_SWITCH too. */
static inline int rv_button_down(enum rv_button button)
{
    static const uint8_t bits[] = {[RV_BUTTON_CENTER] = WheelButton_Center,
                                   [RV_BUTTON_MENU] = WheelButton_Menu,
                                   [RV_BUTTON_PREVIOUS] = WheelButton_Previous,
                                   [RV_BUTTON_NEXT] = WheelButton_Next,
                                   [RV_BUTTON_PLAY] = WheelButton_Play};
    uint32_t down = *(const volatile uint32_t *)(ADDR_WheelState + WheelState_buttons);
    return (uint32_t)button < sizeof bits && (down & bits[button]) != 0;
}

/* Turns the backlight off now, as its timer does. The next button or touch turns
 * it on, and the iPod still goes to sleep on time. A release turns it on as well:
 * call this for a release or a long press, not for a press. */
static inline void rv_backlight_off(void)
{
    PowerController_PostEvent(PowerController_Get(), PowerEvent_BacklightTimeout);
}

/* The playing item into `item`, invalid when nothing plays. */
static inline void rv_player_current(void *player, struct rv_media_item *item)
{
    MediaItem_InitFromRecord(rv_media_item(item), NULL, 0);
    MediaPlayer_GetCurrentItem(player, rv_media_item(item));
}

/* With the player locked: 1 when `item` views the record that plays, with *ms
 * its position. */
static inline int rv_player_position_of(void *player, const void *item, uint32_t *ms)
{
    struct rv_media_item current;
    rv_player_current(player, &current);
    int playing = rv_media_item_valid(&current) && rv_media_item_same(&current, item);
    if (playing)
        *ms = MediaPlayer_GetPosition(player);
    return playing;
}

/* Row `row` of a song model into `item`. */
static inline void rv_media_model_item(void *model, int32_t row,
                                       struct rv_media_item *item)
{
    /* Native struct return places the output pointer before this. */
    typedef void (*get_item)(struct MediaItem *, void *, int32_t);
    MediaItem_InitFromRecord(rv_media_item(item), NULL, 0);
    RV_METHOD(model, SongModel_get_item_method, get_item)(rv_media_item(item), model, row);
}

/* Pushes an Apple screen controller above `controller`, ctx->controller of a
 * UI callback. */
static inline void rv_controller_push(void *controller, void *screen)
{
    typedef void (*push)(void *, void *);
    RV_METHOD(controller, ScreenController_push_method, push)(controller, screen);
}

#endif
