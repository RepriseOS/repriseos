/* SPDX-License-Identifier: GPL-3.0-only */

/* Media items and browsers of the model. */

#include "model_layout.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BROWSER_BYTES 0x2000

static void get_title(const void *item, struct NativeString *out)
{
    void *record = RV_FIELD(item, MediaItem_record, void *);
    char *text = zeroed(16);
    snprintf(text, 16, "song %u", RV_FIELD(record, RECORD_SONG, uint32_t));
    *(char **)out = text;
}

static void get_artist(const void *item, struct NativeString *out)
{
    void *record = RV_FIELD(item, MediaItem_record, void *);
    char *text = zeroed(16);
    snprintf(text, 16, "artist %u", RV_FIELD(record, RECORD_SONG, uint32_t) / 10);
    *(char **)out = text;
}

struct MediaItem *MediaItem_InitFromRecord(struct MediaItem *item, void *record,
                                           uint8_t flags)
{
    static void *vtable[0x400 / sizeof(void *)];
    (void)flags;
    vtable[MediaItem_title_method / sizeof(void *)] = (void *)get_title;
    vtable[MediaItem_artist_method / sizeof(void *)] = (void *)get_artist;
    memset(item, 0, MediaItem_bytes);
    RV_FIELD(item, 0, void *) = vtable;
    RV_FIELD(item, MediaItem_record, void *) = record;
    return item;
}

void MediaItem_Destroy(struct MediaItem *item)
{
    memset(item, 0xa5, MediaItem_bytes);
}

static uint32_t kind(struct MediaItem *item)
{
    void *record = RV_FIELD(item, MediaItem_record, void *);
    return record ? RV_FIELD(record, MediaRecord_media_kind, uint32_t) : 0;
}

uint32_t MediaItem_HasKind200000(struct MediaItem *item)
{
    return kind(item) & 0x200000;
}

uint32_t MediaItem_HasKind8(struct MediaItem *item)
{
    return kind(item) & 0x8;
}

uint32_t MediaItem_HasKind8062(struct MediaItem *item)
{
    return kind(item) & 0x8062;
}

int MediaPlayer_GetItemAtIndex(void *player, uint32_t index, struct MediaItem *item)
{
    REQUIRE(player == model->player);
    struct MediaEntry *entry =
        PlaybackList_GetEntryByIndex(model->player + MediaPlayer_playback_view, index);
    if (!entry)
        return 0;
    RV_FIELD(item, MediaItem_entry, void *) = entry;
    RV_FIELD(item, MediaItem_record, void *) = RECORD(entry);
    return 1;
}

struct NativeString *NativeString_InitEmpty(struct NativeString *string)
{
    *(char **)string = NULL;
    return string;
}

char *NativeString_GetUtf8(struct NativeString *string)
{
    return *(char **)string;
}

struct NativeString *NativeString_Destroy(struct NativeString *string)
{
    free(*(char **)string);
    return string;
}

/* A browser that stands on an album */

void *model_browser_new(uint32_t first, uint32_t count, int shuffle)
{
    uint8_t *browser = zeroed(BROWSER_BYTES);
    struct MediaList *list = new_list(0);
    struct MediaEntry **songs = zeroed((count + 1) * sizeof *songs);
    struct MediaEntry *cursor[] = {ROOT(list), NULL};
    for (uint32_t i = 0; i < count; i++)
        songs[i] = cursor[1] = add_record(list, model->records[first + i], cursor);
    if (shuffle)
        MediaList_SetShuffle(list, 1, 0);
    RV_FIELD(browser, MediaBrowser_songs, struct MediaEntry **) = songs;
    RV_FIELD(browser, 0, struct MediaList *) = list;
    return browser;
}

void model_browser_free(void *browser)
{
    destroy_list(RV_FIELD(browser, 0, struct MediaList *));
    free(RV_FIELD(browser, MediaBrowser_songs, void *));
    free(browser);
}

struct MediaList *MediaBrowser_GetCurrentList(void *browser)
{
    return RV_FIELD(browser, 0, struct MediaList *);
}

uint32_t MediaBrowser_CountSongs(void *browser)
{
    return COUNT(ROOT(MediaBrowser_GetCurrentList(browser)));
}

/* Every third song lies outside the selection. */
int MediaBrowser_EvaluateEntryFilters(void *browser, struct MediaEntry *entry,
                                      struct MediaList *list)
{
    (void)browser;
    (void)list;
    return model_song(entry) % 3 != 0;
}
