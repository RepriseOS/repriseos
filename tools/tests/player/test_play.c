/* SPDX-License-Identifier: GPL-3.0-only */

/* A new queue: its options, its order, its start, and a queue that is saved and
 * comes back. */

#include "queue_test.h"
#include <stdio.h>

static struct player_queue store, *queue = &store;

static int play(const struct player_source *source,
                const struct rv_player_options *options)
{
    struct player_plan plan;
    int result = player_plan_make(&plan, options, source->count);
    return result ? result : LOCKED(player_queue_play(queue, PLAYER, source, &plan));
}

#define OPTIONS(...)                                                                   \
    (&(struct rv_player_options){.size = sizeof(struct rv_player_options), __VA_ARGS__})

static uint32_t list_flags(void)
{
    return RV_FIELD(model_list(), MediaList_flags, uint8_t);
}

static uint32_t list_repeat(void)
{
    return RV_FIELD(model_list(), MediaList_repeat_mode, uint32_t);
}

static void test_plan(void)
{
    struct player_plan plan;
    REQUIRE(player_plan_make(&plan, NULL, 5) == RV_OK);
    REQUIRE(!plan.start && !plan.position_ms && plan.shuffle == 3 && plan.repeat == 3 &&
            !plan.exact_order && !plan.paused);
    REQUIRE(player_plan_make(&plan,
                             OPTIONS(.start = 4, .position_ms = 7, .exact_order = 1,
                                     .paused = 1, .shuffle = RV_PLAYER_SHUFFLE_ALBUMS,
                                     .repeat = RV_PLAYER_REPEAT_ALL),
                             5) == RV_OK);
    REQUIRE(plan.start == 4 && plan.position_ms == 7 && plan.shuffle == 2 &&
            plan.repeat == MediaPlayerRepeat_All && plan.exact_order && plan.paused);
    REQUIRE(player_plan_make(&plan, OPTIONS(.start = 5), 5) == RV_BAD_ARGUMENT);
    REQUIRE(player_plan_make(&plan, OPTIONS(.start = RV_PLAYER_START_ANY), 5) == RV_OK);
    REQUIRE(player_plan_make(&plan, NULL, 0) == RV_BAD_ARGUMENT);
    REQUIRE(player_plan_make(&plan, OPTIONS(.shuffle = 4), 5) == RV_BAD_ARGUMENT);
    REQUIRE(player_plan_make(&plan, OPTIONS(.repeat = 4), 5) == RV_BAD_ARGUMENT);
    REQUIRE(player_plan_make(&plan, OPTIONS(.exact_order = 2), 5) == RV_BAD_ARGUMENT);
    struct rv_player_options old = {.size = 8};
    REQUIRE(player_plan_make(&plan, &old, 5) == RV_BAD_ARGUMENT);
}

static void test_order(void)
{
    SOURCE(five, 10, 11, 12, 13, 14);
    model->shuffle_preference = 0;
    model->repeat_preference = MediaPlayerRepeat_All;
    REQUIRE(play(&five, NULL) == RV_OK);
    SONGS(10, 11, 12, 13, 14);
    REQUIRE(model_index() == 0 && model_status() == 1 && !(list_flags() & 1));
    REQUIRE(list_repeat() == MediaPlayerRepeat_All);
    REQUIRE(play(&five, OPTIONS(.start = 3, .position_ms = 1234,
                                .repeat = RV_PLAYER_REPEAT_OFF)) == RV_OK);
    REQUIRE(model_index() == 3 && model_current_song() == 13);
    REQUIRE(model->position_ms == 1234 && list_repeat() == MediaPlayerRepeat_Off);

    /* Shuffle keeps the chosen song and mixes the others. */
    uint32_t order[5], songs = 0;
    for (int mode = RV_PLAYER_SHUFFLE_USER; mode < RV_PLAYER_SHUFFLE_COUNT; mode++) {
        if (mode == RV_PLAYER_SHUFFLE_OFF)
            continue;
        model->shuffle_preference = 1;
        REQUIRE(play(&five, OPTIONS(.start = 3, .shuffle = (uint8_t)mode)) == RV_OK);
        REQUIRE(list_flags() & MediaListFlags_Shuffled);
        REQUIRE(!(list_flags() & MediaListFlags_ShuffleAlbums) ==
                (mode != RV_PLAYER_SHUFFLE_ALBUMS));
        REQUIRE(model_current_song() == 13 && model_index() == 0);
        REQUIRE(model_list_order(order, 5) == 5 && order[0] == 10 && order[4] == 14);
        model_check();
    }
    REQUIRE(play(&five, OPTIONS(.shuffle = RV_PLAYER_SHUFFLE_OFF)) == RV_OK);
    REQUIRE(!(list_flags() & MediaListFlags_Shuffled));

    /* Any start: the first songs differ from play to play. */
    for (int i = 0; i < 40; i++) {
        REQUIRE(play(&five, OPTIONS(.start = RV_PLAYER_START_ANY,
                                    .shuffle = RV_PLAYER_SHUFFLE_SONGS)) == RV_OK);
        REQUIRE(model_index() == 0);
        songs |= 1u << (model_current_song() - 10);
    }
    REQUIRE(songs == 31);

    /* Items that cannot play are left out; the start is still the one asked for. */
    SOURCE(mixed, UINT32_MAX, 10, UINT32_MAX, 11, 12);
    REQUIRE(play(&mixed, OPTIONS(.start = 3, .shuffle = RV_PLAYER_SHUFFLE_OFF)) ==
            RV_OK);
    SONGS(10, 11, 12);
    REQUIRE(model_current_song() == 11);
    REQUIRE(play(&mixed, OPTIONS(.start = 2)) == RV_UNSUPPORTED);
    SONGS(10, 11, 12);
    REQUIRE(model_current_song() == 11);
    REQUIRE(play(&mixed, OPTIONS(.start = RV_PLAYER_START_ANY, .paused = 1,
                                 .shuffle = RV_PLAYER_SHUFFLE_OFF)) == RV_OK);
    REQUIRE(model_current_song() == 10 && model_status() == 2);

    model->copies_left = 2;
    REQUIRE(play(&five, NULL) == RV_NO_MEMORY && !model_list());
    model->copies_left = -1;
}

/* Resume on Restart: the queue, the place in it and the position are read, the
 * iPod restarts, and they come back paused. */
static void test_resume(void)
{
    SOURCE(two, 40, 41);
    static const uint32_t first = 0;
    const struct player_source album = {30, &first, run_entry};
    for (uint32_t shuffle = 0; shuffle < 3; shuffle++) {
        REQUIRE(play(&album, OPTIONS(.start = 12, .shuffle = (uint8_t)(1 + shuffle))) ==
                RV_OK);
        for (int i = 0; i < 5; i++)
            model_advance();
        REQUIRE(INSERT(two, RV_QUEUE_NEXT, 0, NULL) == RV_OK);
        uint32_t saved[32], order[32], count = model_play_order(saved, 32);
        uint32_t index = (uint32_t)model_index(), song = model_current_song();
        REQUIRE(count == 32);

        struct model *before = model;
        model = NULL;
        model = model_new(64, 99);
        player_ids_clear(&queue->once, test_resize);
        player_queue_init(queue, &platform);
        model->shuffle_preference = 2 - shuffle;
        const struct player_source all = {count, saved, song_entry};
        REQUIRE(play(&all, OPTIONS(.start = index, .position_ms = 61000,
                                   .shuffle = (uint8_t)(1 + shuffle), .exact_order = 1,
                                   .repeat = RV_PLAYER_REPEAT_ALL, .paused = 1)) ==
                RV_OK);
        REQUIRE(model_play_order(order, 32) == 32 &&
                !memcmp(order, saved, sizeof saved));
        REQUIRE(model_index() == (int32_t)index && model_current_song() == song);
        REQUIRE(model_status() == 2 && model->position_ms == 61000);
        REQUIRE(!(list_flags() & MediaListFlags_Shuffled) == !shuffle);
        REQUIRE(!(list_flags() & MediaListFlags_ShuffleAlbums) == (shuffle != 2));
        REQUIRE(!(list_flags() & MediaListFlags_ShuffleOrderBuilt) == !shuffle);
        REQUIRE(!model->shuffle_orders);
        model_check();

        /* It plays to its end in that order and takes edits. */
        REQUIRE(MOVE(index + 1, index + 2) == RV_OK);
        REQUIRE(MOVE(index + 2, index + 1) == RV_OK);
        for (uint32_t i = index + 1; i < count; i++) {
            REQUIRE(model_advance());
            REQUIRE(model_current_song() == saved[i]);
        }
        /* The order that shuffle had mixed is not saved: off leaves this one. */
        if (shuffle) {
            model_set_shuffle(0);
            model_play_order(order, 32);
            REQUIRE(!memcmp(order, saved, sizeof saved));
        }
        struct model *after = model;
        model = before;
        model_free(after);
    }
}

static struct rv_media_item *made_from(struct rv_media_item *out, uint32_t song)
{
    RV_FIELD(out, MediaItem_record, void *) = model->records[song];
    return out;
}

static int count_items(const struct rv_media_selection *selection, uint32_t *count)
{
    (void)selection;
    *count = 6;
    return RV_OK;
}

static int get_item(const struct rv_media_selection *selection, uint32_t index,
                    struct rv_media_item *out)
{
    if (index == 5)
        return RV_NOT_FOUND;
    made_from(out, *(const uint32_t *)selection->owner + index);
    return RV_OK;
}

static void test_selection(void)
{
    uint32_t first = 20;
    struct rv_media_selection selection = {.size = sizeof selection,
                                           .owner = &first,
                                           .count = count_items,
                                           .get = get_item};
    struct player_source source;
    model_set_kind(21, MODEL_VIDEO);
    model_set_kind(22, MODEL_AUDIOBOOK);
    model_set_kind(23, MODEL_ITUNES_U);
    REQUIRE(player_source_from_selection(&source, &selection, 0) == RV_OK);
    REQUIRE(source.count == 6);
    REQUIRE(play(&source, OPTIONS(.start = 2, .shuffle = RV_PLAYER_SHUFFLE_OFF)) ==
            RV_OK);
    SONGS(20, 22, 23, 24);
    REQUIRE(model_current_song() == 22);
    /* The same songs again: their newest entries are those of the queue that
     * goes. */
    REQUIRE(play(&source, OPTIONS(.start = 0, .shuffle = RV_PLAYER_SHUFFLE_OFF)) ==
            RV_OK);
    SONGS(20, 22, 23, 24);
    REQUIRE(player_source_from_selection(&source, &selection, 1) == RV_OK);
    REQUIRE(INSERT(source, RV_QUEUE_NEXT, 0, NULL) == RV_OK);
    SONGS(20, 20, 24, 22, 23, 24);
    selection.get = NULL;
    REQUIRE(player_source_from_selection(&source, &selection, 1) == RV_BAD_ARGUMENT);
}

static void test_size(void)
{
    static const uint32_t first = 0;
    const struct player_source all = {65000, &first, run_entry};
    REQUIRE(play(&all, OPTIONS(.start = 64000, .exact_order = 1,
                               .shuffle = RV_PLAYER_SHUFFLE_SONGS)) == RV_OK);
    REQUIRE(model_index() == 64000 && model->order_builds < 12);
    REQUIRE(play(&all, OPTIONS(.start = 64000, .shuffle = RV_PLAYER_SHUFFLE_SONGS)) ==
            RV_OK);
    REQUIRE(model_current_song() == 64000 && model->order_builds < 24);
    model_check();
}

int main(void)
{
    void (*const tests[])(void) = {test_plan, test_order, test_resume, test_selection,
                                   test_size};
    for (uint32_t i = 0; i < sizeof tests / sizeof *tests; i++) {
        struct model *m = model_new(tests[i] == test_size ? 65000 : 64, i + 1);
        model = m;
        player_queue_init(queue, &platform);
        tests[i]();
        model_check();
        player_ids_clear(&queue->once, test_resize);
        model_free(m);
    }
    puts("play: options, exact order, restart and selections passed");
    return 0;
}
