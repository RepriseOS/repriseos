/* SPDX-License-Identifier: GPL-3.0-only */

/* The edits of the new queue: places, results, ids, generations and play-once
 * entries. */

#include "queue_test.h"
#include <stdio.h>

static struct player_queue store, *queue = &store;

static uint32_t id_at(uint32_t index)
{
    struct rv_queue_entry entry = {.size = sizeof entry};
    REQUIRE(player_queue_entry_get(queue, PLAYER, index, &entry) == RV_OK);
    return entry.id;
}

static int once_at(uint32_t index)
{
    struct rv_queue_entry entry = {.size = sizeof entry};
    REQUIRE(player_queue_entry_get(queue, PLAYER, index, &entry) == RV_OK);
    return entry.flags == RV_QUEUE_ONCE;
}

/* As the library's feed and its UI part do after a song change. */
static uint32_t song_changed(void)
{
    LOCKED((player_queue_note(queue, PLAYER), 0));
    return LOCKED(player_queue_settle(queue, PLAYER));
}

static void test_insert(void)
{
    SOURCE(pair, 20, 21);
    SOURCE(one, 30);
    uint32_t id = 0;
    model_play_list(0, 4, 1, 0, 0);
    model_prepare_next();
    REQUIRE(INSERT(pair, RV_QUEUE_NEXT, 0, &id) == RV_OK);
    SONGS(0, 1, 20, 21, 2, 3);
    REQUIRE(id == id_at(2) && id_at(3) == id + 1);
    REQUIRE(INSERT(one, RV_QUEUE_END, 0, NULL) == RV_OK);
    REQUIRE(INSERT(pair, 0, 0, NULL) == RV_OK);
    SONGS(20, 21, 0, 1, 20, 21, 2, 3, 30);
    REQUIRE(model_index() == 3 && model_current_song() == 1 && model_status() == 1);
    REQUIRE(INSERT(one, 3, 0, NULL) == RV_OK);
    REQUIRE(INSERT(one, 5, 0, NULL) == RV_OK);
    REQUIRE(INSERT(one, 11, 0, NULL) == RV_OK);
    SONGS(20, 21, 0, 30, 1, 30, 20, 21, 2, 3, 30, 30);
    REQUIRE(INSERT(one, 13, 0, NULL) == RV_BAD_ARGUMENT);
    REQUIRE(INSERT(one, 0, 2, NULL) == RV_BAD_ARGUMENT);

    /* What cannot be queued is left out, a list of nothing else is refused. */
    SOURCE(mixed, UINT32_MAX, 40, UINT32_MAX, 41, UINT32_MAX);
    SOURCE(none, UINT32_MAX, UINT32_MAX);
    const struct player_source empty = {0, NULL, song_entry};
    model_play_list(0, 2, 0, 1, 0);
    uint32_t second = model_current_song() == 0 ? 1 : 0;
    REQUIRE(INSERT(mixed, RV_QUEUE_NEXT, 0, NULL) == RV_OK);
    SONGS(model_current_song(), 40, 41, second);
    uint32_t generation = GENERATION;
    REQUIRE(INSERT(none, RV_QUEUE_NEXT, 0, NULL) == RV_UNSUPPORTED);
    REQUIRE(INSERT(empty, RV_QUEUE_NEXT, 0, NULL) == RV_UNSUPPORTED);
    REQUIRE(GENERATION == generation);
}

static void test_remove(void)
{
    model_play_list(0, 8, 3, 0, 0);
    REQUIRE(REMOVE(5, 2) == RV_OK);
    SONGS(0, 1, 2, 3, 4, 7);
    REQUIRE(REMOVE(0, 2) == RV_OK);
    SONGS(2, 3, 4, 7);
    REQUIRE(model_index() == 1 && model_current_song() == 3);
    REQUIRE(REMOVE(3, 2) == RV_BAD_ARGUMENT && REMOVE(4, 1) == RV_BAD_ARGUMENT);
    REQUIRE(REMOVE(0, 0) == RV_BAD_ARGUMENT &&
            REMOVE(1, UINT32_MAX) == RV_BAD_ARGUMENT);
    REQUIRE(CLEAR() == RV_OK);
    SONGS(2, 3);
    uint32_t generation = GENERATION;
    REQUIRE(CLEAR() == RV_OK && GENERATION == generation);
}

static void test_remove_current(void)
{
    /* The next song plays; a paused player stays paused. */
    for (int paused = 0; paused < 2; paused++) {
        model_play_list(0, 6, 2, 0, 0);
        model->position_ms = 9000;
        LOCKED(model_start(PLAYER, 2, 9000, paused));
        REQUIRE(REMOVE(2, 1) == RV_OK);
        SONGS(0, 1, 3, 4, 5);
        REQUIRE(model_index() == 2 && model_current_song() == 3);
        REQUIRE(model_status() == (paused ? 2 : 1) && !model->position_ms);
        /* With songs on both sides. */
        REQUIRE(REMOVE(1, 3) == RV_OK);
        SONGS(0, 5);
        REQUIRE(model_index() == 1 && model_current_song() == 5);
    }
    /* The last one: the queue ends, or starts over with Repeat All. */
    REQUIRE(REMOVE(1, 1) == RV_OK);
    REQUIRE(!model_list() && !player_queue_count(PLAYER));
    model_check();
    model_play_list(0, 3, 2, 0, MediaPlayerRepeat_All);
    REQUIRE(REMOVE(2, 1) == RV_OK);
    SONGS(0, 1);
    REQUIRE(model_index() == 0 && model_current_song() == 0);
    REQUIRE(REMOVE(0, 2) == RV_OK);
    REQUIRE(!model_list());

    model_play_list(0, 3, 0, 0, 0);
    model->plays_refused = 1;
    REQUIRE(REMOVE(0, 1) == RV_CONFLICT);
    model->plays_refused = 0;
    SONGS(0, 1, 2);
    REQUIRE(model_current_song() == 0);

    /* Shuffled. */
    uint32_t order[6];
    model_play_list(0, 6, 4, 1, 0);
    model_advance();
    model_play_order(order, 6);
    REQUIRE(REMOVE(1, 2) == RV_OK);
    SONGS(order[0], order[3], order[4], order[5]);
    REQUIRE(model_current_song() == order[3] && model_index() == 1);
}

static void test_move(void)
{
    model_play_list(0, 6, 2, 0, 0);
    uint32_t id = id_at(5), current = id_at(2), index;
    REQUIRE(MOVE(5, 0) == RV_OK);
    SONGS(5, 0, 1, 2, 3, 4);
    REQUIRE(id_at(0) == id && model_index() == 3);
    REQUIRE(MOVE(0, 3) == RV_OK);
    SONGS(0, 1, 2, 5, 3, 4);
    /* The current song moves and plays on. */
    REQUIRE(MOVE(2, 5) == RV_OK);
    SONGS(0, 1, 5, 3, 4, 2);
    REQUIRE(model_index() == 5 && model_current_song() == 2 && model_status() == 1);
    REQUIRE(player_queue_index_of(PLAYER, current, &index) == RV_OK && index == 5);
    REQUIRE(player_queue_index_of(PLAYER, id, &index) == RV_OK && index == 2);
    REQUIRE(player_queue_index_of(PLAYER, 0, &index) == RV_NOT_FOUND);
    REQUIRE(MOVE(5, 0) == RV_OK);
    SONGS(2, 0, 1, 5, 3, 4);
    REQUIRE(MOVE(0, 6) == RV_BAD_ARGUMENT && MOVE(6, 0) == RV_BAD_ARGUMENT);
    uint32_t generation = GENERATION;
    REQUIRE(MOVE(2, 2) == RV_OK && GENERATION == generation);
    REQUIRE(id_at(3) == id);
    REQUIRE(REMOVE(3, 1) == RV_OK);
    REQUIRE(player_queue_index_of(PLAYER, id, &index) == RV_NOT_FOUND);
}

/* Every move of eight songs, in list order and shuffled, forwards and reversed. */
static void test_every_move(void)
{
    for (uint32_t kind = 0; kind < 12; kind++) {
        model_play_list(0, 8, 3, kind & 1, 0);
        if (kind & 2)
            model_reverse();
        for (uint32_t from = 0; from < 8; from++)
            for (uint32_t to = 0; to < 8; to++) {
                uint32_t before[8], after[8], n = 0;
                model_play_order(before, 8);
                REQUIRE(MOVE(from, to) == RV_OK);
                for (uint32_t i = 0; i < 8; i++) {
                    if (i == from)
                        continue;
                    if (n == to)
                        after[n++] = before[from];
                    after[n++] = before[i];
                }
                if (n < 8)
                    after[n] = before[from];
                SONGS(after[0], after[1], after[2], after[3], after[4], after[5],
                      after[6], after[7]);
                REQUIRE(model_current_song() == 3);
            }
    }
}

/* A new list at the address of the one before it. */
static void test_reused_list(void)
{
    SOURCE(one, 20);
    model->reuse_lists = 1;
    model_play_list(0, 5, 1, 0, 0);
    song_changed();
    for (int i = 0; i < 3; i++) {
        struct MediaList *list = model_list();
        REQUIRE(INSERT(one, RV_QUEUE_NEXT, RV_QUEUE_ONCE, NULL) == RV_OK);
        uint32_t read = GENERATION;
        model_play_list(0, 6, 1, 0, 0);
        REQUIRE(model_list() == list);
        REQUIRE(GENERATION != read && !queue->once.count);
    }
}

static void test_generation(void)
{
    SOURCE(one, 20);
    model_play_list(0, 5, 1, 0, 0);
    uint32_t read = GENERATION;
    REQUIRE(read && GENERATION == read);
    uint8_t *const p = PLAYER;
#define STALE(call)                                                                    \
    do {                                                                               \
        REQUIRE(LOCKED(call) == RV_CONFLICT);                                          \
    } while (0)
#define ALL_STALE()                                                                    \
    do {                                                                               \
        STALE(player_queue_insert(queue, p, &one, 2, 0, read, NULL));                  \
        STALE(player_queue_insert(queue, p, &one, RV_QUEUE_END, 0, read, NULL));       \
        STALE(player_queue_remove(queue, p, 2, 1, read));                              \
        STALE(player_queue_move(queue, p, 2, 3, read));                                \
        STALE(player_queue_clear(queue, p, read));                                     \
        read = GENERATION;                                                             \
    } while (0)

    /* The library's own edit. */
    REQUIRE(LOCKED(player_queue_remove(queue, p, 4, 1, read)) == RV_OK);
    ALL_STALE();
    SONGS(0, 1, 2, 3);
    /* Another song. */
    model_advance();
    ALL_STALE();
    /* Another order, and a new one with the same settings. */
    model_set_shuffle(1);
    ALL_STALE();
    model_set_shuffle(0);
    ALL_STALE();
    /* Another list of the same size, at the same place. */
    model_play_list(0, 4, model_index(), 0, 0);
    ALL_STALE();
    /* Each part of the look alone: the count, the order, the index, the current
     * entry. */
    model_play_list(0, 4, 1, 0, 0);
    read = GENERATION;
    model_append(9);
    ALL_STALE();
    model_play_list(0, 5, 2, 0, 0);
    read = GENERATION;
    model_reverse();
    REQUIRE(model_index() == 2 && model_current_song() == 2);
    ALL_STALE();
    model_play_list(0, 5, 2, 0, 0);
    read = GENERATION;
    model_append(9);
    model_remove_before(0);
    REQUIRE(player_queue_count(p) == 5 && model_current_song() == 2);
    ALL_STALE();
    model_append(9);
    model_append(9);
    read = GENERATION;
    model_advance();
    model_append(9);
    model_remove_before(0);
    REQUIRE(player_queue_count(p) == 7 && model_index() == 1);
    ALL_STALE();
    /* An empty list that waits, and another one like it. */
    for (int i = 0; i < 2; i++) {
        LOCKED((MediaPlayer_InitializePlaybackList(p, 0, 0), 0));
        read = i ? read : GENERATION;
    }
    REQUIRE(LOCKED(player_queue_insert(queue, p, &one, 0, 0, read, NULL)) ==
            RV_CONFLICT);
    model_play_list(0, 4, 0, 0, 0);
    read = GENERATION;
    /* What the look cannot see. */
    player_queue_touch(queue);
    ALL_STALE();
    REQUIRE(LOCKED(player_queue_remove(queue, p, 9, 1, read)) == RV_BAD_ARGUMENT);

    /* Without a generation only an edit that names no index. */
    REQUIRE(LOCKED(player_queue_insert(queue, p, &one, 2, 0, 0, NULL)) ==
            RV_BAD_ARGUMENT);
    REQUIRE(LOCKED(player_queue_remove(queue, p, 2, 1, 0)) == RV_BAD_ARGUMENT);
    REQUIRE(LOCKED(player_queue_move(queue, p, 2, 3, 0)) == RV_BAD_ARGUMENT);
    model_advance();
    REQUIRE(LOCKED(player_queue_insert(queue, p, &one, RV_QUEUE_NEXT, 0, 0, NULL)) ==
            RV_OK);
    REQUIRE(LOCKED(player_queue_clear(queue, p, 0)) == RV_OK);

    /* A new shuffle order around the same current song at the same index. */
    model_play_list(0, 40, 0, 1, MediaPlayerRepeat_All);
    read = GENERATION;
    model_set_shuffle(0);
    model_set_shuffle(1);
    REQUIRE(model_index() == 0 && model_current_song() == 0);
    ALL_STALE();

    queue->generation = UINT32_MAX;
    player_queue_touch(queue);
    REQUIRE(queue->generation == 1);
}

static void test_read_only(void)
{
    SOURCE(one, 20);
    model_play_list(0, 5, 1, 0, 0);
    RV_FIELD(model_list(), MediaList_flags, uint8_t) &= ~MediaListFlags_Unlisted;
    REQUIRE(!player_queue_editable(PLAYER));
    REQUIRE(INSERT(one, RV_QUEUE_END, 0, NULL) == RV_READ_ONLY);
    REQUIRE(REMOVE(2, 1) == RV_READ_ONLY && MOVE(2, 3) == RV_READ_ONLY);
    REQUIRE(CLEAR() == RV_READ_ONLY);
    SONGS(0, 1, 2, 3, 4);
}

static void test_empty(void)
{
    SOURCE(pair, 5, 6);
    uint32_t index;
    struct rv_queue_entry entry = {.size = sizeof entry};
    REQUIRE(GENERATION);
    REQUIRE(player_queue_editable(PLAYER));
    REQUIRE(REMOVE(0, 1) == RV_BAD_ARGUMENT && MOVE(0, 1) == RV_BAD_ARGUMENT);
    REQUIRE(CLEAR() == RV_OK && !player_queue_count(PLAYER));
    /* A refused call builds nothing. */
    REQUIRE(INSERT(pair, 5, 0, NULL) == RV_BAD_ARGUMENT && !model_list());
    REQUIRE(player_queue_entry_get(queue, PLAYER, 0, &entry) == RV_NOT_FOUND);
    REQUIRE(player_queue_index_of(PLAYER, 1, &index) == RV_NOT_FOUND);
    REQUIRE(!song_changed());

    /* It builds a queue that waits. */
    REQUIRE(INSERT(pair, RV_QUEUE_NEXT, 0, NULL) == RV_OK);
    SONGS(5, 6);
    REQUIRE(model_index() == -1 && model_status() == 0);
    REQUIRE(INSERT(pair, RV_QUEUE_NEXT, 0, NULL) == RV_OK);
    REQUIRE(MOVE(0, 3) == RV_OK && REMOVE(0, 1) == RV_OK);
    SONGS(5, 6, 5);
    REQUIRE(model_index() == -1 && CLEAR() == RV_OK);
    REQUIRE(!player_queue_count(PLAYER) && model_list());
    /* The list is there and empty. */
    REQUIRE(CLEAR() == RV_OK && REMOVE(0, 1) == RV_BAD_ARGUMENT);
    REQUIRE(INSERT(pair, 0, 0, NULL) == RV_OK);
    REQUIRE(LOCKED(model_start(PLAYER, 0, 0, 0)));
    SONGS(5, 6);
}

static void test_no_memory(void)
{
    SOURCE(four, 20, 21, 22, 23);
    for (int shuffle = 0; shuffle < 2; shuffle++)
        for (int reverse = 0; reverse < 2; reverse++) {
            uint32_t before[5];
            model_play_list(0, 5, 2, shuffle, 0);
            if (reverse)
                model_reverse();
            model_play_order(before, 5);
            model->copies_left = 2;
            REQUIRE(INSERT(four, RV_QUEUE_NEXT, RV_QUEUE_ONCE, NULL) == RV_NO_MEMORY);
            model->copies_left = -1;
            player_ids_clear(&queue->once, test_resize);
            no_memory = 1;
            REQUIRE(INSERT(four, 0, RV_QUEUE_ONCE, NULL) == RV_NO_MEMORY);
            no_memory = 0;
            SONGS(before[0], before[1], before[2], before[3], before[4]);
            for (uint32_t i = 0; i < 5; i++)
                REQUIRE(!once_at(i));
            REQUIRE(INSERT(four, 5, 0, NULL) == RV_OK);
            SONGS(before[0], before[1], before[2], before[3], before[4], 20, 21, 22,
                  23);
        }
}

static void test_once(void)
{
    SOURCE(pair, 20, 21);
    model_play_list(0, 3, 0, 0, 0);
    song_changed();
    REQUIRE(INSERT(pair, RV_QUEUE_NEXT, RV_QUEUE_ONCE, NULL) == RV_OK);
    SONGS(0, 20, 21, 1, 2);
    REQUIRE(!once_at(0) && once_at(1) && once_at(2) && !once_at(3));
    REQUIRE(MOVE(2, 4) == RV_OK && once_at(4) && !once_at(2) && MOVE(4, 2) == RV_OK);

    /* It leaves when the next song plays, and the gapless next track is right. */
    model_advance();
    REQUIRE(!song_changed());
    SONGS(0, 20, 21, 1, 2);
    model_advance();
    uint32_t generation = GENERATION;
    model_prepare_next();
    REQUIRE(song_changed() == 1);
    SONGS(0, 21, 1, 2);
    REQUIRE(GENERATION != generation && model_current_song() == 21);
    /* Back to the song before it, too. */
    model_back();
    REQUIRE(song_changed() == 1);
    SONGS(0, 1, 2);
    REQUIRE(model_current_song() == 0 && model_index() == 0);

    /* Two songs passed before the UI looks, one of them current again. */
    REQUIRE(INSERT(pair, RV_QUEUE_NEXT, RV_QUEUE_ONCE, NULL) == RV_OK);
    for (int i = 0; i < 3; i++) {
        model_advance();
        LOCKED((player_queue_note(queue, PLAYER), 0));
    }
    REQUIRE(LOCKED(player_queue_settle(queue, PLAYER)) == 2);
    SONGS(0, 1, 2);
    REQUIRE(INSERT(pair, RV_QUEUE_NEXT, RV_QUEUE_ONCE, NULL) == RV_OK);
    model_advance();
    REQUIRE(!song_changed());
    model_advance();
    LOCKED((player_queue_note(queue, PLAYER), 0));
    model_back();
    REQUIRE(song_changed() == 1); /* 21; 20 plays again */
    SONGS(0, 1, 20, 2);
    REQUIRE(model_current_song() == 20);

    /* The last one ends the queue, or starts it over. */
    SOURCE(one, 30);
    model_play_list(0, 1, 0, 0, 0);
    song_changed();
    REQUIRE(INSERT(one, RV_QUEUE_END, RV_QUEUE_ONCE, NULL) == RV_OK);
    model_advance();
    song_changed();
    REQUIRE(!model_advance() && !song_changed() && !model_list() && !queue->once.count);
    model_play_list(0, 2, 1, 0, MediaPlayerRepeat_All);
    song_changed();
    REQUIRE(INSERT(one, RV_QUEUE_END, RV_QUEUE_ONCE, NULL) == RV_OK);
    model_advance();
    song_changed();
    model_advance();
    REQUIRE(song_changed() == 1);
    SONGS(0, 1);
    REQUIRE(model_index() == 0);

    /* Repeat One plays it again and again. */
    model_play_list(0, 2, 0, 0, MediaPlayerRepeat_One);
    song_changed();
    REQUIRE(INSERT(one, RV_QUEUE_NEXT, RV_QUEUE_ONCE, NULL) == RV_OK);
    LOCKED(model_start(PLAYER, 1, 0, 0));
    song_changed();
    model_advance();
    LOCKED((player_queue_note(queue, PLAYER), 0));
    REQUIRE(!queue->ended_count && !song_changed());
    SONGS(0, 30, 1);

    /* Removed or replaced before it plays. */
    REQUIRE(REMOVE(1, 1) == RV_OK && !once_at(0) && !once_at(1));
    REQUIRE(INSERT(one, RV_QUEUE_NEXT, RV_QUEUE_ONCE, NULL) == RV_OK);
    model_play_list(0, 3, 0, 0, 0);
    REQUIRE(!song_changed() && !queue->once.count);
}

/* More songs than the ring holds pass before the UI looks. */
static void test_once_overflow(void)
{
    static const uint32_t first = 10;
    const struct player_source forty = {40, &first, run_entry};
    for (uint32_t shuffle = 0; shuffle < 2; shuffle++) {
        model_play_list(0, 3, 0, shuffle, 0);
        song_changed();
        REQUIRE(INSERT(forty, RV_QUEUE_NEXT, RV_QUEUE_ONCE, NULL) == RV_OK);
        for (int i = 0; i < 36; i++) {
            model_advance();
            LOCKED((player_queue_note(queue, PLAYER), 0));
        }
        REQUIRE(queue->ended_overflow);
        REQUIRE(LOCKED(player_queue_settle(queue, PLAYER)) == 35);
        REQUIRE(model_index() == 1 && model_current_song() == 45);
        REQUIRE(player_queue_count(PLAYER) == 8 && !queue->ended_count);
        model_check();
    }
}

/* Every entry to the place after the current one and to the end. */
static void test_move_named(void)
{
    enum { COUNT = 6 };

    for (uint32_t shuffle = 0; shuffle < 2; shuffle++)
        for (uint32_t current = 0; current < COUNT; current++)
            for (uint32_t from = 0; from < COUNT; from++)
                for (uint32_t end = 0; end < 2; end++) {
                    model_play_list(0, COUNT, current, shuffle, 0);
                    song_changed();
                    uint32_t playing = (uint32_t)model_index(), at;
                    uint32_t moving = id_at(from), song = id_at(playing);
                    REQUIRE(MOVE(from, end ? RV_QUEUE_END : RV_QUEUE_NEXT) == RV_OK);
                    REQUIRE(player_queue_index_of(PLAYER, song, &at) == RV_OK);
                    REQUIRE(at == (uint32_t)model_index());
                    uint32_t want = end ? COUNT - 1 : from == playing ? at : at + 1;
                    REQUIRE(player_queue_index_of(PLAYER, moving, &at) == RV_OK);
                    REQUIRE(at == want);
                    model_check();
                }
    REQUIRE(MOVE(COUNT, RV_QUEUE_END) == RV_BAD_ARGUMENT);
}

/* A shuffled play-once queue that is cut in the middle, as playing a row of Up
 * Next does, and then cleared. */
static void test_once_size(void)
{
    static const uint32_t first = 1000;
    const struct player_source many = {60000, &first, run_entry};
    model_play_list(0, 100, 0, 0, 0);
    song_changed();
    REQUIRE(INSERT(many, RV_QUEUE_NEXT, RV_QUEUE_ONCE, NULL) == RV_OK);
    model_set_shuffle(1);
    REQUIRE(REMOVE(100, 30000) == RV_OK);
    REQUIRE(queue->once.count == 1);
    REQUIRE(CLEAR() == RV_OK);
    REQUIRE(player_queue_count(PLAYER) == 1);
}

/* 65,000 entries: each edit builds the order a fixed number of times. */
static void test_size(void)
{
    static const uint32_t first = 1000;
    const struct player_source many = {60000, &first, run_entry};
    for (uint32_t shuffle = 0; shuffle < 2; shuffle++) {
        model_play_list(0, 5000, 100, shuffle, MediaPlayerRepeat_All);
        song_changed();
        uint32_t builds = model->order_builds;
        REQUIRE(INSERT(many, RV_QUEUE_NEXT, RV_QUEUE_ONCE, NULL) == RV_OK);
        REQUIRE(player_queue_count(PLAYER) == 65000 && queue->once.count == 1);
        REQUIRE(MOVE(64999, 0) == RV_OK && MOVE(3, 60000) == RV_OK);
        uint32_t index, id = id_at(64000);
        REQUIRE(player_queue_index_of(PLAYER, id, &index) == RV_OK && index == 64000);
        model_advance();
        song_changed();
        model_advance();
        REQUIRE(song_changed() == 1);
        REQUIRE(REMOVE(20000, 30000) == RV_OK);
        REQUIRE(CLEAR() == RV_OK);
        REQUIRE(model->order_builds - builds < 40);
        model_check();
    }
}

int main(void)
{
    void (*const tests[])(void) = {
        test_insert,      test_remove,     test_remove_current, test_move,
        test_every_move,  test_generation, test_read_only,      test_empty,
        test_no_memory,   test_once,       test_once_overflow,  test_size,
        test_reused_list, test_once_size,  test_move_named};
    for (uint32_t i = 0; i < sizeof tests / sizeof *tests; i++) {
        struct model *m = model_new(
            tests[i] == test_size || tests[i] == test_once_size ? 65000 : 64, i + 1);
        model = m;
        player_queue_init(queue, &platform);
        tests[i]();
        model_check();
        player_ids_clear(&queue->once, test_resize);
        model_free(m);
    }
    puts("queue: edits, generations and play-once entries passed");
    return 0;
}
