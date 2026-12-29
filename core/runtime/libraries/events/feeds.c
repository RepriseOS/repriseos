/* SPDX-License-Identifier: GPL-3.0-only */

/* The core library events: Apple's functions as feeds of events.c, and the calls of
 * rv_events.h. The runtime loads it with the first module whose manifest lists
 * events (rvx_events_add in library.c).
 *
 * A feed runs on the task Apple uses there, some with the player locked. It leaves a
 * note and asks for the delivery on the UI task. */

#include "feeds.h"
#include "osos.h"
#include "rv_media.h"
#include "rv_sites.h"
#include "runtime/hooks/core_sites.h"
#include "runtime/services/ui_timer.h"

enum {
    TRACK_BYTES = 4096,
    /* The screen counts as dark once the backlight was off for as long. */
    DARK_MS = 10000,
    PLAYER_EVENTS = 1 << RV_EVENT_SONG | 1 << RV_EVENT_CHAPTER | 1 << RV_EVENT_ARTWORK |
        1 << RV_EVENT_POSITION | 1 << RV_EVENT_PLAY_STATE | 1 << RV_EVENT_PLAY_ORDER,
    /* What waits while dark: MINUTE comes with WAKE (events.c). */
    DARK_EVENTS = 1 << RV_EVENT_POSITION | 1 << RV_EVENT_WAKE,
};

struct listener {
    struct events_module module;
    Pkg *pkg;
    const struct rvx_module *loaded;
    struct listener *next;
};

static struct listener *listeners;
static uint8_t *track_memory;
static uint8_t started, disk_mode, library_stale, observing, dark_bound;
static volatile uint8_t backlight_moved;

/* The song the player had at its last event. */
static struct {
    const void *track, *record;
} song;

/* Apple reports a song only when the place in the list changes, so not for the first
 * song of a list. */
static void check_song(void *player)
{
    const void *track = RV_FIELD(player, MediaPlayer_current_track, const void *);
    const void *record =
        track ? RV_FIELD(track, MediaTrack_record, const void *) : NULL;
    if (track == song.track && record == song.record)
        return;
    song.track = track;
    song.record = record;
    events_feed(RV_EVENT_SONG, 0);
}

static u32 on_player(void *player, u32 event, const void *next)
{
    if (observing)
        tracks_observe(player);
    check_song(player);
    events_feed_player(event);
    return rvx_next(next, (u32)player, event, 0, 0, 0, 0);
}

static u32 on_volume(void *volume, u32 level, u32 notify, const void *next)
{
    u32 result = rvx_next(next, (u32)volume, level, notify, 0, 0, 0);
    events_feed(RV_EVENT_VOLUME, RV_FIELD(volume, Volume_current, uint32_t));
    return result;
}

static u32 on_hold(void *system, u32 locked, const void *next)
{
    u32 result = rvx_next(next, (u32)system, locked, 0, 0, 0, 0);
    events_feed(RV_EVENT_HOLD_SWITCH, locked != 0);
    return result;
}

/* Waiting is the first state after a request was accepted. A reload an extension
 * asks for goes from Idle to Reloading and back. */
static u32 on_disk_mode(void *app, u32 state, const void *next)
{
    u32 result = rvx_next(next, (u32)app, state, 0, 0, 0, 0);
    if (state == DiskModeState_Waiting || state == DiskModeState_Entering ||
        state == DiskModeState_Active) {
        library_stale = 1;
        if (!disk_mode) {
            disk_mode = 1;
            events_feed(RV_EVENT_DISK_MODE, 1);
        }
    } else if (state == DiskModeState_Reloading) {
        library_stale = 1;
    } else if (state == DiskModeState_Idle) {
        if (disk_mode) {
            disk_mode = 0;
            events_feed(RV_EVENT_DISK_MODE, 0);
        }
        if (library_stale) {
            library_stale = 0;
            events_feed(RV_EVENT_LIBRARY, 0);
        }
    }
    return result;
}

static int backlight_always_off(void)
{
    typedef u32 (*Get)(void *, u32, u32);
    void *service = NATIVE_CALL(PreferencesService_Get)();
    return service && RV_METHOD(service, Preferences_get_method,
                                Get)(service, Preference_BacklightTimer,
                                     Service_Preferences) == BacklightTimer_AlwaysOff;
}

static uint8_t backlight(void)
{
    return *(const volatile uint8_t *)ADDR_Backlight_state;
}

static void dark_settle(struct rvx_ui_timer *timer)
{
    (void)timer;
    events_dark_set(backlight() == BacklightState_Off && !backlight_always_off());
}

static struct rvx_ui_timer dark_timer = {.fired = dark_settle};

static void deliver(void)
{
    if (backlight_moved) {
        backlight_moved = 0;
        if (dark_bound)
            rvx_ui_timer_start(&dark_timer,
                               backlight() == BacklightState_Off ? DARK_MS : 1);
    }
    events_deliver();
}

static u32 on_backlight(u32 state, const void *next)
{
    uint8_t before = backlight();
    u32 result = rvx_next(next, state, 0, 0, 0, 0, 0);
    uint8_t now = backlight();
    if (now != before) {
        backlight_moved = 1; /* the timer belongs to the UI task */
        events_feed(RV_EVENT_BACKLIGHT, now);
        rvx_post_core(RVX_CORE_POST_EVENTS, deliver);
    }
    return result;
}

static u32 on_clock(u32 date, const void *next)
{
    u32 result = rvx_next(next, date, 0, 0, 0, 0, 0);
    events_feed(RV_EVENT_CLOCK_SET, 0);
    return result;
}

static u32 on_zone(u32 zone, u32 daylight, const void *next)
{
    u32 result = rvx_next(next, zone, daylight, 0, 0, 0, 0);
    events_feed(RV_EVENT_CLOCK_SET, 0);
    return result;
}

static int is_source(u32 index, u32 source)
{
    uint8_t mapped;
    return NATIVE_CALL(HardwareEvent_MapSource)(source, &mapped) && mapped == index;
}

/* The charger shares a dispatch with the hold switch, the headphones and the disk. */
static u32 on_hardware(u32 index, u32 argument, const void *next)
{
    u32 result = rvx_next(next, index, argument, 0, 0, 0, 0);
    if (!is_source(index, HardwareSource_HoldChanged) &&
        !is_source(index, HardwareSource_DiskGranted) &&
        !is_source(index, HardwareSource_DiskModeRequest) &&
        !is_source(index, HardwareSource_HeadphonesChanged))
        events_feed(RV_EVENT_POWER, 0);
    return result;
}

static u32 on_alarm(void *service, u32 a, u32 b, u32 c, const void *next)
{
    u32 result = rvx_next(next, (u32)service, a, b, c, 0, 0);
    events_feed(RV_EVENT_ALARM, 0);
    return result;
}

/* Apple tells the player nothing of a song added to On-The-Go. */
static u32 on_the_go(u32 app, u32 row, u32 browser, u32 save, const void *next)
{
    u32 added = rvx_next(next, app, row, browser, save, 0, 0);
    if (added)
        events_feed(RV_EVENT_QUEUE, 0);
    return added;
}

#define FILTER(site, function) {site, (u32)function, 0, RV_HOOK_MODE_FILTER, 0}
#define BIT(name) RV_EVENT_BIT(RV_EVENT_##name)

static const struct feed {
    uint32_t events;
    struct rvx_hook hook;
} feeds[] = {
    {PLAYER_EVENTS | BIT(TRACK_ENDED),
     FILTER(RV_SITE_MediaPlayer_Notify_entry, on_player)},
    {BIT(TRACK_ENDED), FILTER(RV_SITE_MediaPlayer_Event_entry, tracks_event)},
    {BIT(TRACK_ENDED), FILTER(RV_SITE_MediaPlayer_AdvanceFinish_call, tracks_skip)},
    {BIT(TRACK_ENDED), FILTER(RV_SITE_MediaPlayer_ReleaseFinish_call, tracks_release)},
    {BIT(TRACK_ENDED), FILTER(RV_SITE_MediaPlayer_AdvanceSelect_call, tracks_advance)},
    {BIT(TRACK_ENDED), FILTER(RV_SITE_TrackSession_Complete_entry, tracks_complete)},
    {BIT(QUEUE), FILTER(RV_SITE_MediaList_OnTheGoAdd_call, on_the_go)},
    {BIT(VOLUME), FILTER(RV_CORE_SITE_Volume_Apply_entry, on_volume)},
    {BIT(HOLD_SWITCH), FILTER(RV_SITE_SystemUI_HandleHoldChange_call, on_hold)},
    {BIT(DISK_MODE) | BIT(LIBRARY),
     FILTER(RV_CORE_SITE_App_SetDiskModeState_entry, on_disk_mode)},
    {BIT(BACKLIGHT) | DARK_EVENTS,
     FILTER(RV_CORE_SITE_Backlight_SetState_entry, on_backlight)},
    {BIT(CLOCK_SET), FILTER(RV_CORE_SITE_RTC_WriteClock_entry, on_clock)},
    {BIT(CLOCK_SET), FILTER(RV_CORE_SITE_RTC_SetZoneOffsets_entry, on_zone)},
    {BIT(POWER), FILTER(RV_CORE_SITE_HardwareEvent_Dispatch_entry, on_hardware)},
    {BIT(ALARM), FILTER(RV_CORE_SITE_AlarmsService_Trigger_slot, on_alarm)},
};

static uint32_t bound; /* bit n: feeds[n] */

/* What the disk mode hook would have seen up to now. */
static void read_disk_mode(void)
{
    const uint8_t *app = *(const uint8_t *const *)ADDR_App;
    uint8_t state = app ? app[App_disk_mode_state] : DiskModeState_Idle;
    disk_mode = state == DiskModeState_Waiting || state == DiskModeState_Entering ||
                state == DiskModeState_Active;
    library_stale = disk_mode || state == DiskModeState_Reloading;
}

/* Returns the events that have their hooks: a hook can find no memory or its site
 * taken. A record needs all of its hooks. */
static uint32_t bind(uint32_t wanted)
{
    int tracks = (wanted & BIT(TRACK_ENDED)) != 0;
    uint32_t missing = 0;
    if (tracks && !track_memory) {
        track_memory = rvx_alloc(NULL, TRACK_BYTES);
        if (track_memory)
            (void)!events_track_memory(track_memory, TRACK_BYTES);
        else
            tracks = 0;
    }
    if (!tracks)
        wanted &= ~BIT(TRACK_ENDED);
    else if (!observing)
        tracks_start();
    observing = (uint8_t)tracks;
    for (uint32_t i = 0; i < sizeof feeds / sizeof *feeds; i++) {
        uint32_t bit = 1u << i;
        int want = (feeds[i].events & wanted) != 0;
        if (want && !(bound & bit)) {
            if (feeds[i].events & BIT(DISK_MODE))
                read_disk_mode();
            if (rvx_bind_core(&feeds[i].hook) == OK) {
                bound |= bit;
            } else if (feeds[i].events & wanted & BIT(TRACK_ENDED)) {
                return bind(wanted & ~BIT(TRACK_ENDED));
            } else {
                /* Without the backlight's hook these run on in the dark. */
                missing |= feeds[i].events & wanted & ~DARK_EVENTS;
            }
        } else if (!want && (bound & bit)) {
            rvx_unbind_core(&feeds[i].hook);
            bound &= ~bit;
        }
    }
    if (!tracks && track_memory) {
        (void)!events_track_memory(NULL, 0);
        rvx_free(NULL, track_memory);
        track_memory = NULL;
    }
    dark_bound = (wanted & DARK_EVENTS) != 0;
    if (!dark_bound) {
        rvx_ui_timer_stop(&dark_timer);
        events_dark_set(0);
    } else if (backlight() == BacklightState_Off) {
        rvx_ui_timer_arm(&dark_timer, DARK_MS);
    }
    return wanted & ~missing;
}

static uint32_t lock(void)
{
    return rvx_lock();
}

static void unlock(uint32_t state)
{
    rvx_unlock(state);
}

static void post(void)
{
    rvx_post_core(RVX_CORE_POST_EVENTS, deliver);
}

static void call(struct events_module *module, uint32_t event, uint32_t value)
{
    const struct listener *l = module->owner;
    u32 outer = rvx_enter(l->pkg);
    l->loaded->desc->event(event, value);
    rvx_leave(outer);
}

static void minute(struct rvx_ui_timer *timer)
{
    (void)timer;
    events_minute();
}

static struct rvx_ui_timer minute_clock = {.fired = minute};

static void minute_timer(uint32_t ms)
{
    if (ms)
        rvx_ui_timer_start(&minute_clock, ms);
    else
        rvx_ui_timer_stop(&minute_clock);
}

static const struct events_platform platform = {
    .lock = lock,
    .unlock = unlock,
    .post = post,
    .call = call,
    .feeds = bind,
    .clock = rvx_rtc_seconds,
    .minute_timer = minute_timer,
};

/* The library is also loaded for a package that only calls it. */
static void feed(uint32_t event, uint32_t value)
{
    if (started)
        events_feed(event, value);
}

static void deliver_now(void)
{
    if (started)
        deliver();
}

static int add(Pkg *p, const struct rvx_module *m, uint32_t declared, int background)
{
    struct listener *l = rvx_alloc(NULL, sizeof *l);
    if (!l)
        return 0;
    if (!started) {
        started = 1;
        rvx_ui_timer_init(&dark_timer);
        rvx_ui_timer_init(&minute_clock);
        events_start(&platform);
    }
    *l = (struct listener){
        .module = {.owner = l, .declared = declared, .background = (uint8_t)background},
        .pkg = p,
        .loaded = m,
        .next = listeners,
    };
    listeners = l;
    if (events_module_add(&l->module) != RV_OK)
        rv_log_error((rv_extension_handle)p, "an event has no hook");
    return 1;
}

static void forget(Pkg *p, const struct rvx_module *m)
{
    (void)p;
    for (struct listener **link = &listeners; *link; link = &(*link)->next)
        if ((*link)->loaded == m) {
            struct listener *l = *link;
            *link = l->next;
            events_module_remove(&l->module);
            rvx_free(NULL, l);
            return;
        }
}

static int idle(void)
{
    return !started;
}

int rv_event_listen(rv_extension_handle self, uint32_t events, int on)
{
    uint32_t declared = 0;
    for (const struct listener *l = listeners; l; l = l->next)
        if (l->pkg == (Pkg *)self)
            declared |= l->module.declared;
    if (!self || !events || events & ~declared)
        return RV_BAD_ARGUMENT;
    int result = RV_OK;
    for (struct listener *l = listeners; l; l = l->next)
        if (l->pkg == (Pkg *)self && l->module.declared & events &&
            events_module_listen(&l->module, l->module.declared & events, on != 0) !=
                RV_OK)
            result = RV_CONFLICT;
    return result;
}

int rv_event_track_ended(rv_extension_handle self, struct rv_track_ended *out,
                         char *text, uint32_t capacity, uint32_t *lost)
{
    if (!self || !out || !text)
        return RV_BAD_ARGUMENT;
    uint32_t dropped;
    for (struct listener *l = listeners; l; l = l->next)
        if (l->pkg == (Pkg *)self && l->module.declared & BIT(TRACK_ENDED))
            return events_track_read(&l->module, out, text, capacity,
                                     lost ? lost : &dropped);
    return RV_NOT_FOUND;
}

static const struct rvx_events_calls calls = {
    .add = add, .feed = feed, .deliver = deliver_now};

const struct rvx_library rvx_library __attribute__((used, section(".rvx.overlay"))) = {
    RVX_LIBRARY_MAGIC, rvx_library_exports, forget, idle, &calls};
