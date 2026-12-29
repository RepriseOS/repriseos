/* SPDX-License-Identifier: GPL-3.0-only */

/* A small model of Apple's playback list, player and library records, enough for
 * the queue code. Its behaviour is what RepriseOS/reversing documents in
 * media/lists.toml and media/player.toml. */

#ifndef PLAYER_TEST_MODEL_H
#define PLAYER_TEST_MODEL_H
#include "osos-2.0.5.h"
#include "rv_api.h"
#include <stdint.h>

/* A player with its library. Several can exist; the Apple functions work on the
 * one in use. */
struct model {
    uint8_t *player;
    uint8_t *track_data;
    struct MediaList *library;
    void **records; /* by song number */
    uint32_t record_count;
    int locks, artwork, string_caches;
    uint32_t random;
    uint32_t shuffle_preference, repeat_preference;
    uint32_t position_ms;
    uint32_t shuffle_orders; /* new shuffle orders so far */
    uint32_t order_builds, notifications, source_sets, plays, skips_left;
    int copies_left;     /* copies until one fails; -1: none fails */
    int rebuild_on_copy; /* a receiver of the copy's message builds the order */
    int plays_refused;
    int reuse_lists; /* a new list gets the address of the one freed before */
    struct MediaList *freed_list;
};

extern struct model *model;

struct model *model_new(uint32_t songs, uint32_t seed);
void model_free(struct model *m);

#define MODEL_VIDEO 0x2u
#define MODEL_AUDIOBOOK 0x8u
#define MODEL_ITUNES_U 0x200000u
void model_set_kind(uint32_t song, uint32_t kind);

struct MediaEntry *model_library_entry(uint32_t song);
struct MediaList *model_list(void); /* the player's, or NULL */
uint32_t model_song(const struct MediaEntry *entry);

/* Attaches a list of `count` songs from `first` on and plays the one at `index`,
 * as a selection from the library does. */
void model_play_list(uint32_t first, uint32_t count, uint32_t index, uint32_t shuffle,
                     uint32_t repeat);
/* The current song ends. 0 when the player stopped. */
int model_advance(void);
int model_back(void);
void model_prepare_next(void);
void model_reverse(void);
/* As Apple's own code edits the list: a song at its end, or an entry before the
 * current one gone. */
void model_append(uint32_t song);
void model_remove_before(uint32_t index);
void model_set_shuffle(uint32_t mode); /* with the player's current entry kept */

/* rv_media_selection to an album: a browser as Add to On-The-Go hands it. */
void *model_browser_new(uint32_t first, uint32_t count, int shuffled);
void model_browser_free(void *browser);

/* Song numbers into `out`, in play order and in list order. The count. */
uint32_t model_play_order(uint32_t *out, uint32_t capacity);
uint32_t model_list_order(uint32_t *out, uint32_t capacity);
int32_t model_index(void);
uint32_t model_current_song(void); /* UINT32_MAX without a track */
int model_status(void);            /* 0 stopped, 1 playing, 2 paused */

/* Aborts unless links, counts, the current track and its index agree. */
void model_check(void);

int model_start(void *player, uint32_t index, uint32_t position_ms, int paused);
int model_install(void *player, uint32_t index);
void model_loaded(void); /* the audio task takes the song at the index it got */
uint32_t model_shuffle_orders(struct MediaList *list);

#define REQUIRE(condition)                                                             \
    ((condition) ? (void)0 : model_fail(__FILE__, __LINE__, #condition))
_Noreturn void model_fail(const char *file, int line, const char *condition);

#endif
