/* SPDX-License-Identifier: GPL-3.0-only */
#include "events.h"
#include "osos-2.0.5.h"
#include "rv_api.h"
#include "track_ring.h"
#include <stddef.h>

#define BIT(name) RV_EVENT_BIT(RV_EVENT_##name)
/* A mark of the library itself: read the clock and start the minute timer. */
#define RETIME (1u << 31)

/* The fire comes this long after the minute starts, so the RTC shows the new
 * minute although its seconds and the timer do not run in step. */
enum { MINUTE_SLACK_MS = 50, MINUTES_PER_DAY = 1440 };

/* The size of struct rv_track_ended in SDK 3.0, the smallest a module passes.
 * It stays when the struct grows. */
enum { TRACK_ENDED_BYTES_3_0 = 96 };

_Static_assert(RV_EVENT_COUNT <= 31, "an event has a bit below RETIME");

/* Under the lock: pending, wanted, values, posted, dark, volume_known, ring.
 * The UI task alone writes wanted and dark, and reads them without the lock.
 * All else belongs to the UI task. */
static struct {
    const struct events_platform *platform;
    uint32_t pending, wanted, feeds;
    uint32_t values[RV_EVENT_COUNT];
    struct events_module *modules;
    /* While modules are called: the one in its callback and the one after it.
     * A removal corrects both. */
    struct events_module *current, *following;
    struct track_ring ring;
    uint32_t minute; /* minutes since 1970 at the last clock read */
    uint8_t posted, dark, volume_known, delivering, armed;
} events;

void events_start(const struct events_platform *platform)
{
    uint8_t *state = (uint8_t *)&events;
    for (uint32_t i = 0; i < sizeof events; i++)
        state[i] = 0;
    events.platform = platform;
}

/* POSITION keeps its mark while dark and is delivered when dark ends. */
static uint32_t deliverable(void)
{
    return events.pending & ~(events.dark ? BIT(POSITION) : 0);
}

/* Marks `bits` with the value of `event` and asks for a delivery when none is
 * on its way. The request comes after the lock. */
static void mark(uint32_t bits, uint32_t event, uint32_t value)
{
    uint32_t state = events.platform->lock();
    if (event == RV_EVENT_VOLUME) {
        if (events.volume_known && events.values[event] == value)
            bits = 0;
        events.volume_known = (events.wanted & BIT(VOLUME)) != 0;
    }
    events.values[event] = value;
    events.pending |= bits & (events.wanted | RETIME);
    int start = !events.posted && deliverable();
    if (start)
        events.posted = 1;
    events.platform->unlock(state);
    if (start)
        events.platform->post();
}

void events_feed(uint32_t event, uint32_t value)
{
    if (event == RV_EVENT_NONE || event >= RV_EVENT_COUNT)
        return;
    uint32_t bits = RV_EVENT_BIT(event);
    if (event == RV_EVENT_SONG || event == RV_EVENT_PLAY_ORDER)
        bits |= BIT(QUEUE);
    if (event == RV_EVENT_DISK_MODE && !value)
        bits |= BIT(CLOCK_SET) | BIT(MINUTE);
    if (event == RV_EVENT_CLOCK_SET || event == RV_EVENT_WAKE)
        bits |= BIT(MINUTE);
    mark(bits, event, value);
}

/* The feeds that serve the events in `wanted`. */
static uint32_t feeds_for(uint32_t wanted)
{
    if (wanted & BIT(QUEUE))
        wanted |= BIT(SONG) | BIT(PLAY_ORDER);
    if (wanted & BIT(MINUTE))
        wanted |= BIT(CLOCK_SET) | BIT(WAKE);
    if (wanted & BIT(CLOCK_SET))
        wanted |= BIT(DISK_MODE);
    return wanted & ~BIT(MINUTE);
}

void events_feed_player(uint32_t code)
{
    uint32_t event = RV_EVENT_NONE;
    switch (code) {
    case MediaPlayerEvent_ItemChanged:
        event = RV_EVENT_SONG;
        break;
    case MediaPlayerEvent_ChapterChanged:
        event = RV_EVENT_CHAPTER;
        break;
    case MediaPlayerEvent_ArtworkChanged:
        event = RV_EVENT_ARTWORK;
        break;
    case MediaPlayerEvent_PositionChanged:
        event = RV_EVENT_POSITION;
        break;
    case MediaPlayerEvent_PlayStateChanged:
        event = RV_EVENT_PLAY_STATE;
        break;
    case MediaPlayerEvent_OrderIndexChanged:
    case MediaPlayerEvent_PlaybackOrderChanged:
    case MediaPlayerEvent_RepeatModeChanged:
        event = RV_EVENT_PLAY_ORDER;
        break;
    }
    events_feed(event, 0);
}

/* The bytes of `text` that fit a record's text, cut at a character. */
static uint8_t text_length(const char *text)
{
    uint32_t n = 0;
    while (text && text[n] && n < RV_TRACK_TEXT_MAX - 1)
        n++;
    while (n && text[n] && ((uint8_t)text[n] & 0xc0) == 0x80)
        n--;
    return (uint8_t)n;
}

void events_feed_track(struct rv_track_ended *record,
                       const char *const text[RV_TRACK_TEXT_COUNT])
{
    uint8_t lengths[RV_TRACK_TEXT_COUNT];
    for (uint32_t i = 0; i < RV_TRACK_TEXT_COUNT; i++)
        lengths[i] = text_length(text[i]);
    uint32_t state = events.platform->lock();
    track_ring_push(&events.ring, record, text, lengths);
    events.platform->unlock(state);
    mark(BIT(TRACK_ENDED), RV_EVENT_TRACK_ENDED, 0);
}

int events_track_memory(void *data, uint32_t bytes)
{
    if (data && (bytes < TRACK_RING_MIN || bytes & (bytes - 1)))
        return RV_BAD_ARGUMENT;
    uint32_t state = events.platform->lock();
    track_ring_set(&events.ring, data, bytes);
    events.platform->unlock(state);
    return RV_OK;
}

int events_track_read(struct events_module *module, struct rv_track_ended *out,
                      char *text, uint32_t capacity, uint32_t *lost)
{
    *lost = 0;
    if (!(module->wanted & BIT(TRACK_ENDED)))
        return RV_NOT_FOUND;
    if (out->size < TRACK_ENDED_BYTES_3_0)
        return RV_BAD_ARGUMENT;
    uint32_t state = events.platform->lock();
    int result =
        track_ring_read(&events.ring, &module->reader, out, text, capacity, lost);
    events.platform->unlock(state);
    return result;
}

static int receives_minute(const struct events_module *module)
{
    return module->wanted & BIT(MINUTE) && (!events.dark || module->background);
}

static int minute_needed(void)
{
    for (const struct events_module *m = events.modules; m; m = m->next)
        if (receives_minute(m))
            return 1;
    return 0;
}

static void minute_settle(void)
{
    if (events.armed && !minute_needed()) {
        events.armed = 0;
        events.platform->minute_timer(0);
    }
}

/* Reads the clock and starts the timer for the next minute. Returns MINUTE
 * when the minute changed since the read that armed the timer before. */
static uint32_t retime(void)
{
    if (!minute_needed())
        return 0;
    uint32_t now = events.platform->clock();
    uint32_t minute = now / 60;
    uint32_t changed = events.armed && minute != events.minute ? BIT(MINUTE) : 0;
    events.minute = minute;
    events.armed = 1;
    events.platform->minute_timer((60 - now % 60) * 1000 + MINUTE_SLACK_MS);
    return changed;
}

/* Stores what the modules want together and tells the platform which feeds
 * that takes. A feed finds its event wanted from its first call on. */
static void update_wanted(void)
{
    uint32_t wanted = 0;
    for (const struct events_module *m = events.modules; m; m = m->next)
        wanted |= m->wanted;
    uint32_t state = events.platform->lock();
    events.wanted = wanted;
    events.pending &= wanted | RETIME;
    if (!(wanted & BIT(VOLUME)))
        events.volume_known = 0;
    events.platform->unlock(state);
    uint32_t feeds = feeds_for(wanted);
    if (feeds != events.feeds)
        events.feeds = events.platform->feeds(feeds);
    minute_settle();
}

static void listen(struct events_module *module, uint32_t added)
{
    module->wanted |= added;
    if (added & BIT(TRACK_ENDED)) {
        uint32_t state = events.platform->lock();
        module->reader = events.ring.next;
        events.platform->unlock(state);
    }
    update_wanted();
    if (added & BIT(MINUTE) && receives_minute(module)) {
        module->fresh |= BIT(MINUTE);
        mark(RETIME, RV_EVENT_NONE, 0);
    }
}

/* RV_CONFLICT when an event of `wanted` lacks a feed. */
static int fed(uint32_t wanted)
{
    return feeds_for(wanted) & ~events.feeds ? RV_CONFLICT : RV_OK;
}

int events_module_add(struct events_module *module)
{
    module->wanted = module->fresh = 0;
    module->next = events.modules;
    events.modules = module;
    listen(module, module->declared);
    return fed(module->declared);
}

void events_module_remove(struct events_module *module)
{
    struct events_module **link = &events.modules;
    while (*link && *link != module)
        link = &(*link)->next;
    if (!*link)
        return;
    *link = module->next;
    if (events.current == module)
        events.current = NULL;
    if (events.following == module)
        events.following = module->next;
    module->wanted = 0;
    update_wanted();
}

int events_module_listen(struct events_module *module, uint32_t mask, int on)
{
    if (mask & ~module->declared)
        return RV_BAD_ARGUMENT;
    if (on) {
        if ((mask & ~module->wanted) || fed(mask) != RV_OK)
            listen(module, mask & ~module->wanted);
        return fed(mask);
    }
    if (mask & module->wanted) {
        module->wanted &= ~mask;
        update_wanted();
    }
    return RV_OK;
}

/* Whether the ring holds or lost a record the module has not read. */
static int track_unread(const struct events_module *module)
{
    uint32_t state = events.platform->lock();
    int unread = module->reader != events.ring.next;
    events.platform->unlock(state);
    return unread;
}

static void call_module(struct events_module *m, uint32_t bits, const uint32_t *values)
{
    uint32_t due = bits;
    /* `fresh` comes with RETIME. One set after this delivery took the marks
     * waits for the next, which reads the clock. */
    if (bits & RETIME) {
        due |= m->fresh;
        m->fresh = 0;
    }
    events.current = m;
    for (uint32_t event = 1; event < RV_EVENT_COUNT; event++) {
        /* A callback before this one may have switched the event off. */
        if (!(due & m->wanted & RV_EVENT_BIT(event)) ||
            (event == RV_EVENT_MINUTE && !receives_minute(m)) ||
            (event == RV_EVENT_TRACK_ENDED && !track_unread(m)))
            continue;
        events.platform->call(m, event, values[event]);
        if (events.current != m)
            return; /* removed, its memory may be free */
    }
}

/* Takes the marks and calls the modules. A module added meanwhile waits for
 * the next change. Inside a callback the marks stay for the delivery that
 * mark() asks for at the end. */
static void deliver(void)
{
    if (events.delivering)
        return;
    uint32_t values[RV_EVENT_COUNT];
    uint32_t state = events.platform->lock();
    uint32_t bits = deliverable();
    events.pending &= ~bits;
    for (uint32_t i = 0; i < RV_EVENT_COUNT; i++)
        values[i] = events.values[i];
    events.platform->unlock(state);
    events.delivering = 1;
    if (bits & (RETIME | BIT(MINUTE)))
        bits |= retime();
    values[RV_EVENT_MINUTE] = events.minute % MINUTES_PER_DAY;
    for (struct events_module *m = events.modules; m; m = events.following) {
        events.following = m->next;
        call_module(m, bits, values);
    }
    events.current = NULL;
    events.delivering = 0;
    mark(0, RV_EVENT_NONE, 0);
}

void events_deliver(void)
{
    uint32_t state = events.platform->lock();
    events.posted = 0;
    events.platform->unlock(state);
    deliver();
}

/* The timer already runs on the UI task, so the delivery needs no post. */
void events_minute(void)
{
    uint32_t state = events.platform->lock();
    events.pending |= RETIME;
    events.platform->unlock(state);
    deliver();
}

void events_dark_set(int dark)
{
    dark = dark != 0;
    if (dark == events.dark)
        return;
    uint32_t state = events.platform->lock();
    events.dark = (uint8_t)dark;
    events.platform->unlock(state);
    if (dark)
        minute_settle();
    else
        mark(BIT(MINUTE), RV_EVENT_NONE, 0);
}
