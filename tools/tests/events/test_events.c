/* SPDX-License-Identifier: GPL-3.0-only */

/* Host tests of the events library. The platform below checks the rules of
 * the hand-over: no post, timer, feed change, clock read or module call runs
 * under the lock, and all but the post run on the UI task. */

#include "events.h"
#include "osos-2.0.5.h"
#include "rv_api.h"
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define E(name) RV_EVENT_BIT(RV_EVENT_##name)

void test_ring_wrap(void); /* test_track_ring.c */

struct module {
    struct events_module node;
    unsigned calls[RV_EVENT_COUNT], total;
    uint32_t last[RV_EVENT_COUNT];
    char order[256]; /* event numbers as letters from 'A' for 1 */
    void (*on_event)(struct module *, uint32_t event);
};

static pthread_mutex_t lock_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t player_mutex = PTHREAD_MUTEX_INITIALIZER;
static _Thread_local int locked;
static pthread_t ui;
static atomic_int posted, posts;
static uint32_t feeds, feed_changes;
static uint32_t timer_left; /* milliseconds */
static uint64_t rtc_ms;
static unsigned clock_reads, fires, timer_starts;
static uint32_t *ring;

static void on_ui(void)
{
    assert(!locked && pthread_equal(pthread_self(), ui));
}

static uint32_t p_lock(void)
{
    assert(!locked);
    pthread_mutex_lock(&lock_mutex);
    locked = 1;
    return 0x5a;
}

static void p_unlock(uint32_t state)
{
    assert(locked && state == 0x5a);
    locked = 0;
    pthread_mutex_unlock(&lock_mutex);
}

/* One place: a second request before the delivery is an error. */
static void p_post(void)
{
    assert(!locked);
    posts++;
    assert(!atomic_exchange(&posted, 1));
}

static void p_call(struct events_module *node, uint32_t event, uint32_t value)
{
    on_ui();
    /* A callback may read the player. */
    pthread_mutex_lock(&player_mutex);
    pthread_mutex_unlock(&player_mutex);
    struct module *m = node->owner;
    m->calls[event]++;
    m->last[event] = value;
    if (m->total < sizeof m->order - 1)
        m->order[m->total] = (char)('A' + event - 1);
    m->total++;
    if (m->on_event)
        m->on_event(m, event);
}

static uint32_t feed_missing;

static uint32_t p_feeds(uint32_t now)
{
    on_ui();
    feed_changes++;
    now &= ~feed_missing;
    if ((now ^ feeds) & E(TRACK_ENDED)) {
        uint32_t *old = ring;
        ring = now & E(TRACK_ENDED) ? malloc(4096) : NULL;
        assert(events_track_memory(ring, 4096) == RV_OK);
        free(old);
    }
    feeds = now;
    return now;
}

static uint32_t p_clock(void)
{
    on_ui();
    clock_reads++;
    return (uint32_t)(rtc_ms / 1000);
}

static void p_timer(uint32_t ms)
{
    on_ui();
    assert(ms <= 60000 + 50);
    timer_left = ms;
    timer_starts += ms != 0;
}

static const struct events_platform platform = {p_lock,  p_unlock, p_post, p_call,
                                                p_feeds, p_clock,  p_timer};

static void reset(void)
{
    free(ring);
    ring = NULL;
    ui = pthread_self();
    posted = posts = 0;
    feeds = feed_changes = timer_left = 0;
    clock_reads = fires = timer_starts = 0;
    rtc_ms = 1700000000ull * 1000 + 40000; /* 22:14:00 */
    events_start(&platform);
}

/* One pass of the UI loop. */
static int pass(void)
{
    if (!atomic_exchange(&posted, 0))
        return 0;
    events_deliver();
    return 1;
}

static void settle(void)
{
    for (int i = 0; pass(); i++)
        assert(i < 10);
}

static void pass_time(uint32_t ms)
{
    while (timer_left && timer_left <= ms) {
        ms -= timer_left;
        rtc_ms += timer_left;
        timer_left = 0;
        fires++;
        events_minute();
        settle();
    }
    rtc_ms += ms;
    if (timer_left)
        timer_left -= ms;
}

static struct module *add(uint32_t declared, int background)
{
    struct module *m = calloc(1, sizeof *m);
    m->node.owner = m;
    m->node.declared = declared;
    m->node.background = (uint8_t)background;
    events_module_add(&m->node);
    return m;
}

static void drop(struct module *m)
{
    events_module_remove(&m->node);
    free(m);
}

static void forget(struct module *m)
{
    memset(m->calls, 0, sizeof m->calls);
    memset(m->order, 0, sizeof m->order);
    m->total = 0;
}

static void test_idle(void)
{
    reset();
    events_feed(RV_EVENT_SONG, 0);
    events_feed(RV_EVENT_NONE, 0);
    events_feed(RV_EVENT_COUNT, 0);
    events_dark_set(1);
    events_dark_set(0);
    assert(!posts && !feed_changes && !timer_starts && !clock_reads);
    struct module *none = add(0, 0);
    assert(!feed_changes && !posts);
    drop(none);
}

static void test_burst(void)
{
    reset();
    struct module *a = add(E(SONG) | E(QUEUE) | E(PLAY_STATE), 0);
    struct module *b = add(E(SONG), 0);
    assert(feeds == (E(SONG) | E(QUEUE) | E(PLAY_STATE) | E(PLAY_ORDER)));
    for (int i = 0; i < 5; i++) {
        events_feed_player(MediaPlayerEvent_PlayStateChanged);
        events_feed_player(MediaPlayerEvent_ItemChanged);
        events_feed_player(MediaPlayerEvent_OrderIndexChanged);
        events_feed_player(MediaPlayerEvent_ChapterChanged); /* nobody listens */
        events_feed_player(0);
    }
    assert(posts == 1 && !a->total);
    settle();
    assert(!strcmp(a->order, "BFH") && !strcmp(b->order, "B"));
    /* Switched off: no post, no feed. */
    assert(events_module_listen(&b->node, E(CHAPTER), 1) == RV_BAD_ARGUMENT);
    drop(a);
    assert(feeds == E(SONG));
    assert(events_module_listen(&b->node, E(SONG), 0) == RV_OK && !feeds);
    events_feed(RV_EVENT_SONG, 0);
    assert(!posted);
    drop(b);
}

static void test_player_codes(void)
{
    static const struct {
        uint32_t code;
        const char *order;
    } codes[] = {
        {MediaPlayerEvent_ItemChanged, "BH"},
        {MediaPlayerEvent_ChapterChanged, "C"},
        {MediaPlayerEvent_ArtworkChanged, "D"},
        {MediaPlayerEvent_PositionChanged, "E"},
        {MediaPlayerEvent_PlayStateChanged, "F"},
        {MediaPlayerEvent_OrderIndexChanged, "GH"},
        {MediaPlayerEvent_PlaybackOrderChanged, "GH"},
        {MediaPlayerEvent_RepeatModeChanged, "GH"},
    };

    reset();
    struct module *a = add((1u << RV_EVENT_COUNT) - 2, 0);
    settle();
    for (unsigned i = 0; i < sizeof codes / sizeof *codes; i++) {
        forget(a);
        events_feed_player(codes[i].code);
        settle();
        assert(!strcmp(a->order, codes[i].order));
    }
    drop(a);
}

enum { FEEDS = 20000 };

static atomic_int feeding;

/* Feeds hold Apple's player mutex, as the hooks on the player do. */
static void *feeder(void *event)
{
    for (int i = 1; i <= FEEDS; i++) {
        pthread_mutex_lock(&player_mutex);
        events_feed((uint32_t)(uintptr_t)event, (uint32_t)i);
        pthread_mutex_unlock(&player_mutex);
    }
    feeding--;
    return NULL;
}

static void test_two_tasks(void)
{
    reset();
    struct module *a = add(E(SONG) | E(HOLD_SWITCH), 0), *b = add(E(HOLD_SWITCH), 0);
    pthread_t one, two;
    /* Both tasks finish before the UI task runs: one delivery. */
    feeding = 2;
    pthread_create(&one, NULL, feeder, (void *)(uintptr_t)RV_EVENT_SONG);
    pthread_create(&two, NULL, feeder, (void *)(uintptr_t)RV_EVENT_HOLD_SWITCH);
    pthread_join(one, NULL);
    pthread_join(two, NULL);
    assert(posts == 1);
    settle();
    assert(a->total == 2 && b->total == 1 && b->last[RV_EVENT_HOLD_SWITCH] == FEEDS);
    /* Deliveries between the feeds: the last change always arrives. */
    forget(a);
    feeding = 2;
    pthread_create(&one, NULL, feeder, (void *)(uintptr_t)RV_EVENT_SONG);
    pthread_create(&two, NULL, feeder, (void *)(uintptr_t)RV_EVENT_HOLD_SWITCH);
    while (feeding)
        pass();
    pthread_join(one, NULL);
    pthread_join(two, NULL);
    settle();
    assert(a->last[RV_EVENT_SONG] == FEEDS && a->last[RV_EVENT_HOLD_SWITCH] == FEEDS);
    assert(a->calls[RV_EVENT_SONG] <= (unsigned)posts);
    drop(a);
    drop(b);
}

static struct module *victim;

static void unload_victim(struct module *m, uint32_t event)
{
    (void)m;
    (void)event;
    if (victim)
        drop(victim);
    victim = NULL;
}

static void unload_self(struct module *m, uint32_t event)
{
    (void)event;
    drop(m);
}

static void listen_off(struct module *m, uint32_t event)
{
    (void)event;
    events_module_listen(&m->node, E(PLAY_STATE), 0);
}

static void load_another(struct module *m, uint32_t event)
{
    (void)event;
    m->on_event = NULL;
    victim = add(E(SONG), 0);
}

static void feed_again(struct module *m, uint32_t event)
{
    m->on_event = NULL;
    events_feed(event, 0);
    /* A message loop inside a callback starts no second delivery. */
    pass();
    assert(m->total == 1);
}

static void test_unload(void)
{
    reset();
    struct module *a = add(E(SONG), 0), *b = add(E(SONG), 0);
    /* Between the feed and the delivery. */
    events_feed(RV_EVENT_SONG, 0);
    drop(b);
    settle();
    assert(a->total == 1);
    events_feed(RV_EVENT_SONG, 0);
    drop(a);
    assert(posted);
    a = add(E(SONG), 0); /* the mark went with its last listener */
    settle();
    assert(!a->total);

    /* A callback unloads itself with an event still to come. */
    b = add(E(SONG) | E(PLAY_STATE), 0);
    b->on_event = unload_self;
    struct module *c = add(E(SONG), 0);
    events_feed(RV_EVENT_SONG, 0);
    events_feed(RV_EVENT_PLAY_STATE, 0);
    settle();
    assert(a->total == 1 && c->total == 1);

    /* A callback unloads the module that comes next, and one before it. */
    victim = a;
    c->on_event = unload_victim;
    b = add(E(SONG), 0);
    events_feed(RV_EVENT_SONG, 0);
    settle();
    assert(!victim && b->total == 1 && c->total == 2);
    a = add(E(SONG), 0);
    forget(b);
    victim = a;
    events_feed(RV_EVENT_SONG, 0);
    settle();
    assert(!victim && b->total == 1 && c->total == 3);
    c->on_event = NULL;

    /* Loads another: that one waits for the next change. */
    b->on_event = load_another;
    events_feed(RV_EVENT_SONG, 0);
    settle();
    assert(victim && !victim->total);
    drop(victim);
    victim = NULL;
    drop(b);

    /* Switches a later event of the same burst off. */
    b = add(E(SONG) | E(PLAY_STATE), 0);
    b->on_event = listen_off;
    events_feed(RV_EVENT_SONG, 0);
    events_feed(RV_EVENT_PLAY_STATE, 0);
    settle();
    assert(!strcmp(b->order, "B"));
    drop(b);
    drop(c);

    /* A feed from a callback comes with the next delivery. */
    a = add(E(SONG), 0);
    a->on_event = feed_again;
    events_feed(RV_EVENT_SONG, 0);
    settle();
    assert(a->total == 2);
    drop(a);
    assert(!feeds);
}

static void test_volume(void)
{
    reset();
    struct module *a = add(E(VOLUME), 0);
    events_feed(RV_EVENT_VOLUME, 21);
    events_feed(RV_EVENT_VOLUME, 22);
    settle();
    events_feed(RV_EVENT_VOLUME, 22);
    assert(!posted && a->total == 1 && a->last[RV_EVENT_VOLUME] == 22);
    events_feed(RV_EVENT_VOLUME, 0);
    settle();
    assert(a->total == 2 && a->last[RV_EVENT_VOLUME] == 0);
    drop(a);
    /* A hook that was on its way when the feed was unbound. The level then
     * changes unseen. */
    events_feed(RV_EVENT_VOLUME, 5);
    a = add(E(VOLUME), 0);
    events_feed(RV_EVENT_VOLUME, 5);
    settle();
    assert(a->total == 1 && a->last[RV_EVENT_VOLUME] == 5);
    drop(a);
}

static void track_end(uint32_t number, const char *title)
{
    struct rv_track_ended r = {.persistent_id = {number, ~number},
                               .listened_ms = number * 1000,
                               .ending = RV_TRACK_ENDING_END};
    const char *text[RV_TRACK_TEXT_COUNT] = {[RV_MEDIA_TEXT_TITLE] = title,
                                             [RV_MEDIA_TEXT_COMPOSER] = "C\xc3\xa9sar"};
    events_feed_track(&r, text);
}

static uint32_t tracks_read[200], track_count, tracks_lost;

static void read_tracks(struct module *m, uint32_t event)
{
    if (event != RV_EVENT_TRACK_ENDED)
        return;
    struct rv_track_ended r = {.size = sizeof r};
    char text[RV_TRACK_TEXTS_BYTES];
    uint32_t lost;
    int result;
    while ((result = events_track_read(&m->node, &r, text, sizeof text, &lost)) ==
           RV_OK) {
        tracks_lost += lost;
        assert(r.persistent_id[1] == ~r.persistent_id[0]);
        assert(r.listened_ms == r.persistent_id[0] * 1000);
        assert(!text[r.text[RV_MEDIA_TEXT_ALBUM]]);
        assert(!strcmp(text + r.text[RV_MEDIA_TEXT_COMPOSER], "C\xc3\xa9sar"));
        tracks_read[track_count++] = r.persistent_id[0];
    }
    assert(result == RV_NOT_FOUND);
    tracks_lost += lost;
}

static void test_tracks_dark(void)
{
    reset();
    struct module *a = add(E(TRACK_ENDED) | E(SONG), 0);
    a->on_event = read_tracks;
    events_dark_set(1);
    /* The UI task gets no pass in between: one delivery with ten records. */
    track_count = tracks_lost = 0;
    for (uint32_t i = 1; i <= 10; i++) {
        track_end(i, "A title of the usual length");
        events_feed_player(MediaPlayerEvent_ItemChanged);
    }
    assert(posts == 1);
    settle();
    assert(!strcmp(a->order, "AB") && track_count == 10 && !tracks_lost);
    for (uint32_t i = 0; i < 10; i++)
        assert(tracks_read[i] == i + 1);
    /* One delivery per track. */
    for (uint32_t i = 11; i <= 20; i++) {
        track_end(i, "Title");
        settle();
    }
    assert(track_count == 20 && a->calls[RV_EVENT_TRACK_ENDED] == 11 && !tracks_lost);
    assert(!timer_starts && !clock_reads);
    drop(a);
    assert(!ring);
}

static void test_ring_overflow(void)
{
    reset();
    struct module *a = add(E(TRACK_ENDED), 0), *b = add(E(TRACK_ENDED), 0);
    char longest[400];
    memset(longest, 'x', sizeof longest - 1);
    longest[sizeof longest - 1] = 0;
    memcpy(longest + 254, "\xc3\xa9", 2); /* would be cut in the middle */
    for (uint32_t i = 1; i <= 100; i++)
        track_end(i, i & 1 ? longest : "short");
    a->on_event = read_tracks;
    track_count = tracks_lost = 0;
    settle();
    assert(track_count > 5 && track_count + tracks_lost == 100);
    for (uint32_t i = 0; i < track_count; i++)
        assert(tracks_read[i] == tracks_lost + i + 1);
    printf("  4096-byte ring kept %u of 100 records\n", (unsigned)track_count);

    /* The second module reads the same records later, one at a time. */
    struct rv_track_ended r = {.size = sizeof r};
    char text[RV_TRACK_TEXTS_BYTES];
    uint32_t lost, first = tracks_read[0];
    assert(events_track_read(&b->node, &r, text, 8, &lost) == RV_BAD_ARGUMENT);
    assert(lost == first - 1);
    assert(events_track_read(&b->node, &r, text, sizeof text, &lost) == RV_OK);
    assert(!lost && r.persistent_id[0] == first);
    if (!(first & 1))
        assert(events_track_read(&b->node, &r, text, sizeof text, &lost) == RV_OK);
    assert(strlen(text + r.text[RV_MEDIA_TEXT_TITLE]) == 254);

    /* A module built with SDK 3.0 passes that release's size. */
    struct {
        struct rv_track_ended r;
        uint32_t after;
    } old = {{.size = 95}, 0x12345678};

    assert(events_track_read(&b->node, &old.r, text, sizeof text, &lost) ==
           RV_BAD_ARGUMENT);
    old.r.size = 96;
    assert(events_track_read(&b->node, &old.r, text, sizeof text, &lost) == RV_OK);
    assert(old.r.size == 96 && old.after == 0x12345678);

    /* A module that starts now sees only later records. */
    struct module *c = add(E(TRACK_ENDED), 0);
    assert(events_track_read(&c->node, &r, text, sizeof text, &lost) == RV_NOT_FOUND);
    track_end(101, "last");
    assert(events_track_read(&c->node, &r, text, sizeof text, &lost) == RV_OK);
    assert(!lost && r.persistent_id[0] == 101);
    /* Read before the delivery: nothing is left to report. */
    forget(c);
    settle();
    assert(!c->total);

    /* Without memory each record is lost, and that is reported. */
    assert(events_track_memory(ring, 3000) == RV_BAD_ARGUMENT);
    assert(events_track_memory(NULL, 0) == RV_OK);
    track_end(102, "x");
    settle();
    assert(c->calls[RV_EVENT_TRACK_ENDED] == 1);
    assert(events_track_read(&c->node, &r, text, sizeof text, &lost) == RV_NOT_FOUND);
    assert(lost == 1);
    drop(a);
    drop(b);
    drop(c);
}

static void test_minute(void)
{
    reset();
    rtc_ms += 12345;
    struct module *a = add(E(MINUTE), 0);
    assert(feeds == (E(CLOCK_SET) | E(WAKE) | E(DISK_MODE)));
    assert(!clock_reads); /* loading reads no clock */
    settle();
    assert(a->total == 1 && a->last[RV_EVENT_MINUTE] == 22 * 60 + 14);
    assert(timer_left == 48050 && clock_reads == 1);
    pass_time(10 * 60000);
    assert(a->total == 11 && fires == 10 && clock_reads == 11);
    assert(a->last[RV_EVENT_MINUTE] == 22 * 60 + 24);
    /* A fire before the minute ends gives no event and another try. */
    rtc_ms -= 1000;
    pass_time(timer_left);
    assert(a->total == 11 && fires == 11 && timer_left && timer_left <= 1050);
    pass_time(1050);
    assert(a->total == 12);
    /* Midnight. */
    pass_time(100 * 60000);
    assert(a->last[RV_EVENT_MINUTE] == 5);
    /* A module that starts to listen between a minute and its fire takes the
     * event from no other. */
    rtc_ms += 60000 - rtc_ms % 60000;
    forget(a);
    struct module *b = add(E(MINUTE), 0);
    settle();
    assert(a->total == 1 && b->total == 1);
    drop(b);
    assert(timer_left);
    assert(events_module_listen(&a->node, E(MINUTE), 0) == RV_OK);
    assert(!timer_left && !feeds);
    fires = 0;
    pass_time(300000);
    assert(!fires);
    events_minute(); /* one that was in the queue when the timer stopped */
    assert(!posted && a->total == 1);
    events_module_listen(&a->node, E(MINUTE), 1);
    settle();
    assert(a->total == 2 && timer_left);
    drop(a);
    assert(!timer_left);
}

/* A hook that found no memory is asked for again with the next change. */
static void test_missing_feed(void)
{
    reset();
    feed_missing = E(HOLD_SWITCH);
    struct module *a = add(E(SONG) | E(HOLD_SWITCH), 0);
    assert(feeds == E(SONG) && feed_changes == 1);
    assert(events_module_listen(&a->node, E(HOLD_SWITCH), 1) == RV_CONFLICT);
    assert(events_module_listen(&a->node, E(HOLD_SWITCH), 1) == RV_CONFLICT && feed_changes == 3);
    assert(events_module_listen(&a->node, E(SONG), 1) == RV_OK);
    /* Another module's events have their hooks. */
    struct module *b = add(E(SONG) | E(VOLUME), 0);
    assert(events_module_listen(&b->node, E(VOLUME), 0) == RV_OK);
    assert(events_module_listen(&b->node, E(VOLUME), 1) == RV_OK);
    feed_missing = 0;
    assert(events_module_listen(&a->node, E(HOLD_SWITCH), 1) == RV_OK);
    assert(feeds == (E(SONG) | E(HOLD_SWITCH) | E(VOLUME)));
    drop(b);
    drop(a);
    assert(!feeds);
}

static void start_victim_minute(struct module *m, uint32_t event)
{
    (void)m;
    (void)event;
    assert(events_module_listen(&victim->node, E(MINUTE), 1) == RV_OK);
}

/* A callback switches MINUTE on for the module that comes next. That one gets
 * the time of a fresh clock read. */
static void test_minute_from_callback(void)
{
    reset();
    victim = add(E(MINUTE), 0);
    settle();
    events_module_listen(&victim->node, E(MINUTE), 0);
    forget(victim);
    rtc_ms += 5 * 60000;
    struct module *a = add(E(SONG), 0);
    a->on_event = start_victim_minute;
    events_feed(RV_EVENT_SONG, 0);
    settle();
    assert(victim->total == 1);
    assert(victim->last[RV_EVENT_MINUTE] == rtc_ms / 60000 % 1440);
    assert(timer_left);
    drop(a);
    drop(victim);
    victim = NULL;
}

static void test_clock_set(void)
{
    reset();
    struct module *a = add(E(MINUTE) | E(CLOCK_SET), 0);
    settle();
    pass_time(30000);
    forget(a);
    static const int64_t steps[] = {
        -45000,   /* back into the minute before */
        45000,    /* forward again */
        10000,    /* the same minute */
        -3600000, /* the time zone, one hour west */
        20700000, /* 5:45 east */
    };
    for (unsigned i = 0; i < sizeof steps / sizeof *steps; i++) {
        rtc_ms += (uint64_t)steps[i];
        events_feed(RV_EVENT_CLOCK_SET, 0);
        settle();
        assert(!strcmp(a->order, "OP"));
        assert(a->last[RV_EVENT_MINUTE] == rtc_ms / 60000 % 1440);
        assert(timer_left == 60050 - rtc_ms / 1000 % 60 * 1000);
        forget(a);
        pass_time(timer_left - 100);
        assert(!a->total);
        pass_time(100);
        assert(!strcmp(a->order, "P"));
        forget(a);
    }
    /* A clock set that no feed saw is noticed at the next fire. */
    rtc_ms -= 7200000;
    pass_time(60050);
    assert(!strcmp(a->order, "P"));
    /* The end of disk mode counts as a clock set, its start does not. */
    forget(a);
    events_feed(RV_EVENT_DISK_MODE, 1);
    assert(!posted);
    events_feed(RV_EVENT_DISK_MODE, 0);
    settle();
    assert(!strcmp(a->order, "OP"));
    drop(a);
}

static void test_dark(void)
{
    reset();
    struct module *a = add(E(MINUTE) | E(POSITION) | E(SONG) | E(BACKLIGHT), 0);
    settle();
    forget(a);
    events_feed(RV_EVENT_POSITION, 0);
    events_dark_set(1); /* the mark was set in the light */
    assert(!timer_left);
    settle();
    int before = posts;
    clock_reads = fires = 0;
    for (int i = 0; i < 300; i++) {
        pass_time(1000);
        events_feed_player(MediaPlayerEvent_PositionChanged);
        assert(!posted);
    }
    assert(posts == before && !fires && !clock_reads && !a->total);
    /* Other events arrive while dark, without the position. */
    events_feed(RV_EVENT_SONG, 0);
    settle();
    assert(!strcmp(a->order, "B"));
    forget(a);

    /* A background module gets each minute, the other one none. */
    struct module *b = add(E(MINUTE), 1);
    settle();
    assert(b->total == 1 && timer_left);
    pass_time(5 * 60000 + 1000);
    assert(b->total == 6 && !a->total && fires == 5);
    events_feed(RV_EVENT_WAKE, 0); /* awake, still dark */
    settle();
    assert(b->total == 7 && !a->total);

    /* Sleep: no timer runs. Then all that a wake brings, as one burst. */
    rtc_ms += 8 * 3600000;
    forget(b);
    before = posts;
    events_feed(RV_EVENT_WAKE, 0);
    events_feed(RV_EVENT_BACKLIGHT, 4);
    events_dark_set(0);
    events_feed(RV_EVENT_CLOCK_SET, 0);
    assert(posts == before + 1);
    settle();
    assert(!strcmp(a->order, "EMP") && !strcmp(b->order, "P"));
    assert(a->last[RV_EVENT_MINUTE] == rtc_ms / 60000 % 1440);
    assert(timer_left == 60050 - rtc_ms / 1000 % 60 * 1000);
    forget(a);
    events_dark_set(0);
    settle();
    assert(!a->total);
    /* Loaded while dark without background: no timer until dark ends. */
    drop(b);
    drop(a);
    events_dark_set(1);
    a = add(E(MINUTE), 0);
    settle();
    assert(!a->total && !timer_left);
    events_dark_set(0);
    settle();
    assert(a->total == 1 && timer_left);
    drop(a);
}

int main(void)
{
    static const struct {
        const char *name;
        void (*run)(void);
    } tests[] = {
        {"idle", test_idle},
        {"burst", test_burst},
        {"player codes", test_player_codes},
        {"burst from two tasks", test_two_tasks},
        {"unload around a delivery", test_unload},
        {"volume", test_volume},
        {"ten track ends while dark", test_tracks_dark},
        {"ring overflow", test_ring_overflow},
        {"ring wrap", test_ring_wrap},
        {"minute", test_minute},
        {"missing feed", test_missing_feed},
        {"minute from a callback", test_minute_from_callback},
        {"clock set and time zone", test_clock_set},
        {"dark to wake", test_dark},
    };

    for (unsigned i = 0; i < sizeof tests / sizeof *tests; i++) {
        tests[i].run();
        printf("ok %s\n", tests[i].name);
    }
    free(ring);
    return 0;
}
