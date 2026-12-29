/* SPDX-License-Identifier: GPL-3.0-only */

/* The core library "events", without the firmware.
 *
 * A feed is a hook on one of Apple's functions. It calls events_feed on the
 * task Apple uses there. events_feed marks the event under the lock, releases
 * the lock and asks the platform for one call of events_deliver on the UI
 * task. events_deliver takes all marks at once and calls each loaded module
 * that listens. */

#ifndef EVENTS_H
#define EVENTS_H
#include "rv_events.h"

/* One loaded module that declares events. The loader owns the memory. It may
 * free it once events_module_remove returned. */
struct events_module {
    struct events_module *next;
    void *owner;       /* the platform's: the package and the callback */
    uint32_t declared; /* RV_EVENT_BIT of each event in the manifest */
    uint32_t wanted;   /* the declared ones it listens to now */
    uint32_t fresh;    /* due once although nothing changed: MINUTE */
    uint32_t reader;   /* its next track record */
    uint8_t background;
};

/* What the library needs from the runtime. No function here runs under the
 * lock, except unlock. */
struct events_platform {
    /* Masks what may interrupt a feed. Held for a few words, or for the copy
     * of one track record. */
    uint32_t (*lock)(void);
    void (*unlock)(uint32_t state);
    /* Asks for one events_deliver on the UI task, soon. Any task. It cannot
     * fail: the library asks again only after that events_deliver started, so
     * one place kept for it is enough. A lost request would end all events. */
    void (*post)(void);
    /* Calls the module's callback. UI task. */
    void (*call)(struct events_module *module, uint32_t event, uint32_t value);
    /* Binds the feeds in `feeds` (RV_EVENT_BIT) and unbinds all others. With
     * TRACK_ENDED it also gives the ring its memory. Returns the events of `feeds` that
     * have their feed; the next change asks for the others again. UI task. */
    uint32_t (*feeds)(uint32_t feeds);
    /* Local time in seconds since 1970, from the RTC. UI task. */
    uint32_t (*clock)(void);
    /* Starts the one-shot minute timer again with `ms`, 0 stops it. It calls
     * events_minute. UI task. */
    void (*minute_timer)(uint32_t ms);
};

void events_start(const struct events_platform *platform);

/* After the module's entry ran, and before its unload callback. Set `owner`,
 * `declared` and `background` first. The module listens to all it declares.
 * A module that starts to listen to MINUTE receives it once from the event
 * loop. RV_CONFLICT when a feed is missing: the module stays and gets the other
 * events. UI task, also from an event callback. */
int events_module_add(struct events_module *module);
void events_module_remove(struct events_module *module);
/* Switches declared events on or off, for a feature the user turns off. A feed
 * nobody listens to is unbound. RV_BAD_ARGUMENT for one it does not declare,
 * RV_CONFLICT as above. */
int events_module_listen(struct events_module *module, uint32_t events, int on);

/* From a feed. Any task that may wait, no interrupt handler. */
void events_feed(uint32_t event, uint32_t value);
/* Apple's player event (MediaPlayerEvent_*). Codes without an event do nothing. */
void events_feed_player(uint32_t code);
/* Texts are UTF-8, or NULL. One of over 255 bytes is cut at a character. */
void events_feed_track(struct rv_track_ended *record,
                       const char *const text[RV_TRACK_TEXT_COUNT]);

/* Memory for the track records: a power of two from TRACK_RING_MIN on, aligned
 * to 4, or NULL. The old memory is free after the call. */
int events_track_memory(void *data, uint32_t bytes);
/* rv_event_track_ended for the calling module. Sets *lost to the records that
 * were dropped since the module's last read. UI task. */
int events_track_read(struct events_module *module, struct rv_track_ended *out,
                      char *text, uint32_t capacity, uint32_t *lost);

/* What the platform calls on the UI task. */
void events_deliver(void);
void events_minute(void);
/* The core's dark state (backlight off for 10 s, unless it is set to Always Off) changed. */
void events_dark_set(int dark);

#endif
