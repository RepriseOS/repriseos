/* SPDX-License-Identifier: GPL-3.0-only */
/* Apple's media lists for a canvas: the table of the lists, what a row tells, what a
 * list keeps of the shared browser, and Resume above the chapters of an audiobook. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* The firmware's addresses fit 32 bits, the host's do not. */
#pragma GCC diagnostic ignored "-Waddress-of-packed-member"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/resident/patch.h"
#undef PATCH_ARM
#define PATCH_ARM
#include "../../../core/runtime/internal.h"
#include "../../../core/runtime/ui/native/native_ui.h"
#undef _Static_assert
#undef CORE_TEXT
#define CORE_TEXT(...) 0
#undef NATIVE_CALL
#define NATIVE_CALL(name) fake_##name
#define FAKE(type, name, ...) static type fake_##name(__VA_ARGS__)
/* What medialist.c calls for a menu or a choice, which this test does not reach. */
#define UNUSED(name) static __typeof__(name) *const fake_##name;

/* Apple's fields lie on 4 bytes. The arrays of the browser have their end 4 bytes behind
 * their start: there a pointer of the host lies at twice the offset. */
#define HOST_OFFSET(offset, type)                                                      \
    ((offset) * (sizeof(type) > 4 && (offset) >= MediaBrowser_artists ? 2 : 1))
#undef RV_FIELD
#define RV_FIELD(base, offset, type)                                                   \
    (((struct __attribute__((packed)) { __typeof__(type) at; } *)                      \
      ((uint8_t *)(base) + HOST_OFFSET(offset, type)))->at)
#undef RV_METHOD
#define RV_METHOD(object, offset, type) ((type)osos_method((void *)(object), offset))
#define SET(base, field, type, value) (RV_FIELD(base, field, type) = (value))

/* What the database knows of an item, and a playlist or a folder of such. */
struct host_record {
    uint8_t bytes[MediaRecord_flags_8f + 1];
    u32 artwork, bookmark;
    uint8_t video_kind, played, remembers;
};

struct host_list {
    struct host_list *children;
    u32 child_count, music, videos;
    struct host_record *first;
    uint8_t on_the_go, genius;
};
enum { BROWSER_BYTES = 0x2000 };
static _Alignas(8) uint8_t browser[BROWSER_BYTES], browser_owner[BROWSER_BYTES];
static _Alignas(8) uint8_t model[LibraryBrowser_bytes], selection_model[0x900];
static uintptr_t model_methods[LibraryBrowser_list_method / 4 + 1];
static struct host_record cover = {.artwork = 12};
static struct host_list all, mix, on_the_go = {.on_the_go = 1}, saved_genius = {.genius = 1}, collections, *left_list,
    children[2] = {{0}, {.music = 14, .videos = 15, .first = &cover}},
    folder = {.children = children, .child_count = 2, .music = 16, .videos = 17};
static struct host_list playlists[2] = {{.music = 9, .videos = 2, .first = &cover},
                                        {.children = children, .child_count = 2,
                                         .music = 18, .videos = 19}};
static struct host_list *library[] = {&all, &mix, &on_the_go, &folder};
static struct host_record *items_shown[4], *any_item, *playing;
static u32 shown_rows, allocations, matches_dropped, playlists_opened;
static int item_asked, items_alive, stopped = 1, alloc_fails, podcasts_gone;
/* What a row was asked for last: the properties of its two lines and their row. */
static int asked_row;
static u32 asked[2];
static const char *row_text = "text";
/* What the browser and the shared selection went through. */
static int items_built, marks[2], built_at_set;
static u32 marked, lists_set, order_at_set, albums_order;

/* A key of the navigator's properties is known by its address and never read. */
#define osos_import_alloc(bytes) (alloc_fails ? NULL : (allocations++, calloc(1, bytes)))
#define osos_import_free(allocation) (allocations--, free(allocation))
#define osos_media_item_init(item) (*(item) = (struct osos_media_item){0}, items_alive++)
#define osos_media_item_valid(item) ((item)->record != NULL)
#define osos_string_init_text(string, text) ((string)->data = (char *)(text))
#define osos_string_destroy(string) ((string)->data = NULL)
#define osos_player_get() NULL
/* Genius holds its songs itself, below Refresh and, until it is saved, Save Playlist. */
static int genius_saved;
static void *genius = &genius_saved;
#define osos_genius_get() genius
#define osos_genius_map_row(genius, row) ((row) - (genius_saved ? 1 : 2))
#define osos_genius_get_item(genius, row, item)                                        \
    ((item)->record = (void *)((row) < 4 ? items_shown[row] : NULL))
#define osos_player_current_item(player, item)                                         \
    ((item)->record = (struct osos_media_record *)playing)

#define RECORD(item) ((struct host_record *)((struct osos_media_item *)(item))->record)
#define VIEWED(view) RV_FIELD(view, MediaListView_list, struct host_list *)
#define GIVE(view, list) ((void)(RV_FIELD(view, MediaListView_list, void *) = (list)))
#define TEXT(string) RV_FIELD(string, 0, char *)
/* clang-format off */
FAKE(int, MediaItem_IsValid, struct MediaItem *i) { return RECORD(i) != NULL; }
FAKE(void, MediaItem_Destroy, struct MediaItem *i) { items_alive--; }
#define READ(name, of, value) static uint32_t fake_##name(of *x) { return value; }
READ(MediaItem_IsPlayed, struct MediaItem, RECORD(x)->played)
READ(MediaItem_HasKind8062, struct MediaItem, RECORD(x)->video_kind)
READ(MediaItem_RemembersPosition, struct MediaItem, RECORD(x)->remembers)
READ(MediaItem_GetBookmarkMs, struct MediaItem, RECORD(x)->bookmark)
READ(MediaListView_GetChildCount, void, VIEWED(x)->child_count)
READ(MediaListView_GetVideoCount, void, VIEWED(x)->videos) READ(MediaListView_GetMusicCount, void, VIEWED(x)->music)
FAKE(void *, MediaListView_Init, void *v, struct MediaList *list, uint8_t f) { GIVE(v, list); return v; }
FAKE(void *, MediaListView_InitFromValue, void *v, const void *value, uint8_t f) { GIVE(v, &playlists[RV_FIELD(value, BrowserValue_index, u32)]); return v; }
FAKE(void, MediaListView_GetChild, void *out, void *v, uint32_t i) { GIVE(out, &VIEWED(v)->children[i]); }
FAKE(int, MediaListView_IsValid, void *v) { return VIEWED(v) != NULL; }
FAKE(int, MediaListView_IsGenius, void *v) { return VIEWED(v)->genius; }
FAKE(void, MediaListView_GetName, struct NativeString *out, void *v) { *(char **)out = (char *)(VIEWED(v) == &mix ? "Rock Mix" : ""); }
FAKE(int, MediaListView_IsOnTheGo, void *v) { return VIEWED(v)->on_the_go; }
FAKE(struct MediaEntry *, PlaybackList_GetEntryByIndex, void *v, uint32_t i) { return (void *)VIEWED(v)->first; }
FAKE(void *, MediaEntry_GetRecord, struct MediaEntry *entry) { return entry; }
/* A list that opens on the browser drops the rows, names and choices. Only a count of
 * the songs builds the items again. */
static void drop_choices(void)
{
    items_built = 0;
    memset(browser + MediaBrowser_selected_genre, 0xff, 8 * sizeof(int32_t));
    memset(browser + MediaBrowser_genre_filter, 0, MediaBrowser_season_filter - MediaBrowser_genre_filter);
    SET(browser, MediaBrowser_season_filter, int32_t, -1);
}
static void open_on(void *b, void *list) { assert(b == browser); SET(b, MediaBrowser_list, void *, list); }
FAKE(void *, MediaBrowser_GetOwner, void *b) { return browser_owner; }
FAKE(int, MediaBrowser_SelectListIndex, void *b, uint32_t i) { open_on(b, library[i]); drop_choices(); return 1; }
FAKE(int, MediaBrowser_SelectPodcasts, void *b) { if (!podcasts_gone) open_on(b, NULL); return 1; }
FAKE(int, MediaBrowser_SelectITunesU, void *b) { open_on(b, &collections); return 1; }
FAKE(void, MediaBrowser_ClearPodcasts, void *b) { drop_choices(); }
FAKE(void, MediaBrowser_ClearITunesU, void *b) {} FAKE(void, MediaBrowser_ClearSeries, void *b) {}
FAKE(void, MediaBrowser_ClearSeasons, void *b) {}
FAKE(int, MediaBrowser_InvalidateEntryMatches, void *b) { return (int)++matches_dropped; }
FAKE(void, MediaBrowser_SetPodcastsActive, void *b, uint8_t on) { assert(b == browser); marks[0] = on, marked++; }
FAKE(void, MediaBrowser_SetITunesUActive, void *b, uint8_t on) { assert(b == browser); marks[1] = on, marked++; }
FAKE(uint32_t, MediaBrowser_CountSongs, void *b) { assert(b == browser); items_built = 1; return shown_rows; }
FAKE(void *, BrowserValue_InitEmpty, void *v) { return v; } FAKE(void *, BrowserValue_Destroy, void *v) { return v; }
FAKE(uint32_t, MediaBrowser_GetRecordArtworkId, void *owner, void *r) { assert(owner == browser_owner); return ((struct host_record *)r)->artwork; }
/* The library view's methods. */
static void current_list_method(void *m, void *v) { GIVE(v, RV_FIELD(browser, MediaBrowser_list, void *)); }
static void select_list_method(void *m, void *v) { open_on(browser, VIEWED(v)); drop_choices(); playlists_opened++; }
static void video_playlist_method(void *value, void *m, u32 i) { SET(value, BrowserValue_index, u32, i); }
static u32 mixes = 2;
static u32 mix_count_method(void *m) { return mixes; }
static void mix_method(void *v, void *m, u32 i) { GIVE(v, i ? &folder : &mix); }
static void select_album_method(void *m, void *none)
{
    SET(browser, MediaBrowser_selected_album, int32_t, -1);
    SET(browser, MediaBrowser_album_filter, uint16_t, 0);
}
static void album_tracks_method(void *m, u32 row, uint32_t *tracks) { *tracks = 3 + row; }
static u32 album_artwork_method(void *m, u32 row) { return 40 + row; }
static int order_flag_method(void *m) { return 0; }
#define ITEM_AT(row) (!items_built ? NULL : any_item ? any_item : (row) < 4 ? items_shown[row] : NULL)
static void item_method(struct osos_media_item *item, void *m, int row) { item_asked = row, item->record = (void *)ITEM_AT(row); }
/* The shared selection. */
FAKE(void *, MediaListSelection_GetInstance, void) { return selection_model; }
#define CURRENT_ROW RV_FIELD(selection_model, MediaListSelection_current_row, int32_t)
FAKE(int, MediaListSelection_GetCurrentRow, void *s) { return CURRENT_ROW; }
FAKE(void, MediaListSelection_GetPlaylist, void *out, void *s, int i) { GIVE(out, &playlists[i]); }
FAKE(void, MediaListSelection_BuildPlaylistOrder, void *s) {}
FAKE(void *, LibraryModelRef_Get, void *reference) { return RV_FIELD(reference, 0, void *); }
/* Music videos get another category than the one asked for. */
enum { ASKED = 1, GIVEN = 9 };
FAKE(void, MediaListSelection_SetList, void *s, void *ref, uint32_t category, uint32_t option, uint8_t extra)
{
    lists_set++, built_at_set = items_built;
    order_at_set = RV_FIELD(browser, MediaBrowser_order_selector, u32);
    if (category == ASKED && RV_FIELD(browser, MediaBrowser_include_kinds, u32) == MediaKind_MusicVideo)
        category = GIVEN;
    SET(s, MediaListSelection_model, void *, RV_FIELD(ref, 0, void *));
    SET(s, MediaListSelection_category, uint8_t, (uint8_t)category);
    SET(s, MediaListSelection_all_row, uint8_t, (uint8_t)option);
    SET(s, MediaListSelection_extra, uint8_t, extra);
    CURRENT_ROW = -1;
}
static char *list_title = "Title";
FAKE(struct NativeString *, MediaListSelection_GetTitle, void *s) { return (void *)&list_title; }
FAKE(struct NativeString *, NativeString_InitUtf8, struct NativeString *s, const char *t) { TEXT(s) = (char *)t; return s; }
FAKE(struct NativeString *, NativeString_Assign, struct NativeString *s, const struct NativeString *t) { TEXT(s) = TEXT(t); return s; }
FAKE(struct NativeString *, NativeString_Destroy, struct NativeString *s) { return s; }
FAKE(char *, NativeString_GetUtf8, struct NativeString *s) { return TEXT(s); }
FAKE(void *, UI_GetResourceService, void) { return NULL; }
/* A string of the firmware is its id. */
FAKE(char *, ResourceService_GetString, void *service, uint32_t id) { static char s[12]; snprintf(s, sizeof s, "%u", id); return s; }
#define IS_STRING(text, id) (strtoul(text, NULL, 10) == (id))
/* The count of albums builds them, which can change the order. That of the chapters
 * builds nothing. */
static int count_slot(void *s, u32 type, u32 property, uintptr_t *count)
{
    assert(type == Property_Count);
    if (property == Property_AlbumName && albums_order)
        SET(browser, MediaBrowser_order_selector, u32, albums_order);
    *count = property == Property_ChapterTitle && !items_built ? 0 : shown_rows;
    return 1;
}
static int text_slot(void *s, u32 type, u32 property, int row, uintptr_t *text)
{
    assert(type == Property_String);
    asked[0] = asked[1], asked[1] = property, asked_row = row;
    *text = (uintptr_t)row_text;
    return 1;
}
static int (*count_site)(void *, u32, u32, uintptr_t *) = count_slot;
static int (*text_site)(void *, u32, u32, int, uintptr_t *) = text_slot;
#undef SITE_MediaListSelection_Property_slot
#define SITE_MediaListSelection_Property_slot (&count_site)
#undef SITE_MediaListSelection_IndexedProperty_slot
#define SITE_MediaListSelection_IndexedProperty_slot (&text_site)
/* The opener left the playlist, and Playlists adds Genius as it is entered. */
FAKE(int, NavigatorProperties_Has, void *p, void *key) { return ((struct osos_string *)key)->data == (char *)ADDR_NavigatorKey_PlaylistPtr; }
FAKE(void *, NavigatorProperties_GetPointer, void *p, void *key) { return left_list; }
FAKE(int, NavigatorProperties_GetInteger, void *p, void *key) { return 0; }
static uintptr_t playlists_methods[ScreenController_activate_method / 4 + 1];
#undef ADDR_PlaylistsController_vtable
#define ADDR_PlaylistsController_vtable playlists_methods
static void enter_method(void *c, u32 entering) { SET(c, MediaListController_genius_row, uint8_t, 1); }
static uintptr_t player_methods[MediaPlayerItemInterface_is_stopped_method / 4 + 1];
static uintptr_t *player = player_methods;
FAKE(void *, MediaPlayer_GetItemInterface, void) { return &player; }
static int stopped_method(void *p) { return stopped; }
UNUSED(App_RemoveOnTheGoEntry)
UNUSED(GeniusMix_GetInstance) UNUSED(GeniusMix_Load) UNUSED(GeniusMix_Unload)
UNUSED(GeniusMix_SelectNext) UNUSED(GeniusMix_SelectPrevious)
UNUSED(ContextMenuModel_Get) UNUSED(Controller_AssignEventMap) UNUSED(Controller_DispatchResourceEvent)
UNUSED(LibraryModelRef_Assign) UNUSED(MediaItem_GetDbid)
UNUSED(MediaListController_InvalidateOnTheGoCounts) UNUSED(MediaListSelection_NotifyPlaylists)
UNUSED(MediaListSelection_SetTitle) UNUSED(MediaListView_GetCount) UNUSED(MusicNowPlaying_DispatchAction)
UNUSED(Navigator_Get) UNUSED(ScreenDefinition_GetOrInsertLayout) UNUSED(UI_ClearLayoutEventTables)
UNUSED(UI_GetLayoutManager) UNUSED(UI_GetSelectionModel) UNUSED(UI_SetScreenState)
#include "../../../core/runtime/ui/menus.h"
#include "../../../core/runtime/ui/screens.h"
static struct frame canvas;
static struct { const void *controller; u32 screen; } apples[2];
u32 rvx_screen_id(void *c) { return c == apples[0].controller ? apples[0].screen : c == apples[1].controller ? apples[1].screen : 0; }
static void *top_controller;
struct frame *rvx_drawing;
struct rvx_media_list rvx_media_list;
struct installed *rvx_installed;
const struct rvx_library_export rvx_library_exports[1];
struct frame *rvx_shown(void) { return &canvas; } void *rvx_top_controller(void) { return top_controller; }
struct frame *rvx_frame_of(void *c) { abort(); } 
u32 rvx_slide_begin(int leaving) { abort(); } void rvx_slide_end(u32 slides) { abort(); }
void rvx_canvas_redraw(struct frame *f) { abort(); } void rvx_retire_later(void) { abort(); }
int rvx_open_core(const struct screen *s, void *a, void *c, int l) { abort(); }
int rvx_menu_action(void *c, const char *a, uint32_t v, int s) { abort(); }
char *core_put_text(char *out, const char *end, const char *value) { abort(); }
/* clang-format on */

/* Two of the four files each have a `kept` and a `prepared`. */
#define section(...)
#define kept browse_records
#include "../../../core/runtime/libraries/medialist/browse.c"
#undef kept
#include "../../../core/runtime/libraries/medialist/kinds.c"
#define prepared rows_owner
#include "../../../core/runtime/libraries/medialist/rows.c"
#undef prepared
#include "../../../core/runtime/libraries/medialist/medialist.c"

static void test_tables(void)
{
    enum { LISTS = RV_MEDIA_LIST_GENIUS_MIXES + 1 };
    assert(sizeof list_kinds / sizeof *list_kinds == LISTS);
    assert(sizeof rows / sizeof *rows == LISTS);
    for (u32 i = RV_MEDIA_LIST_NONE + 1; i < LISTS; i++) {
        assert(list_kinds[i].screen && list_kinds[i].definition);
        assert(!rows[i].title == (i == RV_MEDIA_LIST_GENIUS_MIXES));
        int event = i == RV_MEDIA_LIST_GENRES || i == RV_MEDIA_LIST_PODCASTS ||
                    i == RV_MEDIA_LIST_ITUNES_U || i == RV_MEDIA_LIST_TV_SEASONS;
        assert(!(list_kinds[i].flags & LIST_EVENT) == !event);
    }
}

/* The controllers of two lists. Their model lies on 8 bytes. */
static _Alignas(8) uint8_t controllers[2][0x208];
static struct rv_media_selection opened[2];
#define LIST(i) (controllers[i] + 4)

static void show(int i)
{
    canvas.ctx.selection = &opened[i];
    canvas.ctx.controller = top_controller = &opened[i];
}

static void close_list(int i)
{
    if (apples[i].controller)
        calls.closed(LIST(i));
    apples[i].controller = NULL;
}

static int open_as(int i, u32 list)
{
    close_list(i);
    apples[i].controller = LIST(i), apples[i].screen = list_kinds[list].screen;
    memset(controllers[i], 0, sizeof controllers[i]);
    SET(LIST(i), MediaListController_model, void *, model);
    int result = calls.replaced(list, LIST(i), &opened[i]);
    show(i);
    return result;
}

static struct rv_media_row row_at(u32 index)
{
    struct rv_media_row row;
    memset(&row, 0xff, sizeof row);
    row.size = sizeof row;
    int alive = items_alive;
    assert(rv_media_row(&opened[0], index, &row) == RV_OK);
    assert(items_alive == alive);
    return row;
}

static void has(u32 index, u32 kind, u32 items, u32 artwork, int unplayed, int video)
{
    struct rv_media_row row = row_at(index);
    assert(row.kind == kind && row.items == items && row.artwork == artwork);
    assert(row.unplayed == unplayed && row.video == video);
}

static void test_items(void)
{
    static struct host_record song = {.artwork = 5}, film = {.artwork = 6, .video_kind = 1};
    static struct host_record clip = {.artwork = 7, .played = 1};
    clip.bytes[MediaRecord_flags_8f] = MediaRecordFlags8F_Video;
    items_shown[0] = &song, items_shown[1] = &film, items_shown[2] = &clip;
    shown_rows = 4;
    static const u32 lists[] = {
        RV_MEDIA_LIST_PODCAST_EPISODES, RV_MEDIA_LIST_ITUNES_U_EPISODES,
        RV_MEDIA_LIST_MOVIES, RV_MEDIA_LIST_TV_EPISODES, RV_MEDIA_LIST_SONGS};
    for (u32 i = 0; i < sizeof lists / sizeof *lists; i++) {
        assert(open_as(0, lists[i]));
        has(0, RV_MEDIA_ROW_KIND_ITEM, 0, 5, i < 2, 0);
        has(1, RV_MEDIA_ROW_KIND_ITEM, 0, 6, i < 2, 1);
        has(2, RV_MEDIA_ROW_KIND_ITEM, 0, 7, 0, 1);
        has(3, RV_MEDIA_ROW_KIND_ITEM, 0, 0, 0, 0);
    }
    /* The row of All shifts the items, not the texts. */
    SET(LIST(0), MediaListController_list_option, uint8_t, 1);
    has(0, RV_MEDIA_ROW_KIND_ALL, 0, 0, 0, 0);
    has(2, RV_MEDIA_ROW_KIND_ITEM, 0, 6, 0, 1);
    assert(asked[0] == Property_SongTitle && asked[1] == Property_SongArtist);
    assert(asked_row == 2);
    /* A text ends after 159 bytes, before the character that is cut. */
    char longest[200] = {0};
    memset(longest, 'a', sizeof longest - 1);
    row_text = longest;
    assert(strlen(row_at(0).title) == 159);
    memcpy(longest + 158, "\xc3\xa9", 2);
    assert(strlen(row_at(0).title) == 158);
    row_text = "text";
}

#define ROWS(group, data)                                                              \
    (SET(browser, MediaBrowser_##group##_rows, void *, data),                          \
     SET(browser, MediaBrowser_##group##_rows_end, void *,                             \
         (uint8_t *)(data) + sizeof(data)))

/* Each array of groups ends before the last of their rows here. A playlist shows its
 * items and On-The-Go two rows above them. */
static void test_rows(void)
{
    static u32 podcasts[2][PodcastRow_bytes / 4] = {
        {[PodcastRow_episode_count / 4] = 7, [PodcastRow_artwork_id / 4] = 70},
        {[PodcastRow_episode_count / 4] = 8, [PodcastRow_artwork_id / 4] = 80}};
    static u32 series[2][SeriesRow_bytes / 4] = {
        [1] = {[SeriesRow_season_count / 4] = 2, [SeriesRow_episode_count / 4] = 24,
               [SeriesRow_artwork_id / 4] = 90}};
    static u32 seasons[2][SeasonRow_bytes / 4] = {
        [1] = {[SeasonRow_number / 4] = 3, [SeasonRow_episode_count / 4] = 11}};
    SET(podcasts[0], PodcastRow_new_episodes, uint8_t, 4);
    SET(podcasts[1], PodcastRow_video, uint8_t, 2);
    ROWS(podcast, podcasts);
    ROWS(itunes_u, podcasts[1]);
    ROWS(series, series);
    ROWS(season, seasons);
    enum { GROUP = RV_MEDIA_ROW_KIND_GROUP, PLAYLIST = RV_MEDIA_ROW_KIND_PLAYLIST,
           ITEM = RV_MEDIA_ROW_KIND_ITEM };
    static const struct {
        u32 list, index, kind, items, artwork;
        int unplayed, video;
        struct host_list *left; /* the playlist that opens */
    } want[] = {
        {RV_MEDIA_LIST_PODCASTS, 0, GROUP, 7, 70, 1, 0, NULL},
        {RV_MEDIA_LIST_PODCASTS, 1, GROUP, 8, 80, 0, 1, NULL},
        {RV_MEDIA_LIST_PODCASTS, 2, GROUP, 0, 0, 0, 0, NULL},
        {RV_MEDIA_LIST_ITUNES_U, 0, GROUP, 8, 80, 0, 1, NULL},
        {RV_MEDIA_LIST_ITUNES_U, 1, GROUP, 0, 0, 0, 0, NULL},
        {RV_MEDIA_LIST_TV_SHOWS, 1, GROUP, 24, 90, 0, 0, NULL},
        {RV_MEDIA_LIST_TV_SHOWS, 2, GROUP, 0, 0, 0, 0, NULL},
        {RV_MEDIA_LIST_TV_SEASONS, 1, GROUP, 11, 0, 0, 0, NULL},
        {RV_MEDIA_LIST_TV_SEASONS, 2, GROUP, 0, 0, 0, 0, NULL},
        {RV_MEDIA_LIST_VIDEO_PLAYLISTS, 0, PLAYLIST, 2, 12, 0, 0, NULL},
        {RV_MEDIA_LIST_VIDEO_PLAYLISTS, 1, RV_MEDIA_ROW_KIND_FOLDER, 19, 0, 0, 0, NULL},
        {RV_MEDIA_LIST_VIDEO_PLAYLIST_CONTENTS, 1, PLAYLIST, 15, 12, 0, 0, &folder},
        {RV_MEDIA_LIST_PLAYLIST_CONTENTS, 1, PLAYLIST, 14, 12, 0, 0, &folder},
        {RV_MEDIA_LIST_PLAYLISTS, 0, RV_MEDIA_ROW_KIND_GENIUS, 0, 0, 0, 0, NULL},
        {RV_MEDIA_LIST_PLAYLISTS, 1, PLAYLIST, 9, 12, 0, 0, NULL},
        {RV_MEDIA_LIST_VIDEO_PLAYLIST_CONTENTS, 1, ITEM, 0, 6, 0, 1, &mix},
        {RV_MEDIA_LIST_PLAYLIST_CONTENTS, 3, ITEM, 0, 6, 0, 1, &on_the_go},
        {RV_MEDIA_LIST_PLAYLIST_CONTENTS, 1, RV_MEDIA_ROW_KIND_ACTION, 0, 0, 0, 0,
         &on_the_go},
    };
    shown_rows = 3;
    for (u32 i = 0; i < sizeof want / sizeof *want; i++) {
        left_list = want[i].left;
        assert(open_as(0, want[i].list));
        has(want[i].index, want[i].kind, want[i].items, want[i].artwork,
            want[i].unplayed, want[i].video);
    }
    assert(IS_STRING(row_at(0).title, RES_MediaLists_SavePlaylist_String));
    assert(IS_STRING(row_at(1).title, RES_MediaLists_ClearPlaylist_String));
}

/* A Genius playlist has Refresh above its songs, and Save Playlist until it is saved. */
static void test_genius(void)
{
    static struct host_record song = {.artwork = 5}, second = {.artwork = 8};
    items_shown[0] = &song, items_shown[1] = &second;
    any_item = NULL;
    shown_rows = 2;
    struct osos_media_item item;
    struct rv_media_list_info info = {.size = sizeof info};
    u32 count;
    for (genius_saved = 0; genius_saved < 2; genius_saved++) {
        u32 songs = genius_saved ? 1 : 2;
        items_built = 0;
        assert(open_as(0, RV_MEDIA_LIST_GENIUS));
        assert(rv_media_list_get(&opened[0], &info) == RV_OK && info.count == 2 + songs);
        assert(IS_STRING(info.title, RES_MediaLists_Genius_String));
        has(0, RV_MEDIA_ROW_KIND_ACTION, 0, 0, 0, 0);
        assert(IS_STRING(row_at(0).title, RES_MediaLists_Refresh_String));
        if (!genius_saved)
            assert(IS_STRING(row_at(1).title, RES_MediaLists_SavePlaylist_String));
        assert(rows_action(&opened[0], 0) == ROWS_REFRESH);
        assert(rows_action(&opened[0], 1) == (genius_saved ? 0 : ROWS_SAVE_GENIUS));
        has(songs + 1, RV_MEDIA_ROW_KIND_ITEM, 0, 8, 0, 0);
        assert(asked[0] == Property_GeniusSongTitle && asked_row == 1);
        assert(!items_built); /* the library is not asked for its songs */
        assert(opened[0].count(&opened[0], &count) == RV_OK && count == 2);
        assert(opened[0].get(&opened[0], 1, (struct rv_media_item *)&item) == RV_OK);
        assert(RECORD(&item) == &second);
    }
    left_list = &saved_genius;
    assert(open_as(0, RV_MEDIA_LIST_PLAYLIST_CONTENTS));
    assert(IS_STRING(row_at(0).title, RES_MediaLists_Refresh_String));
    assert(rows_action(&opened[0], 0) == ROWS_REFRESH && !rows_action(&opened[0], 1));
    has(1, RV_MEDIA_ROW_KIND_ITEM, 0, 5, 0, 0);

    /* The mixes are playlists. Apple's screen has room for twelve. */
    assert(open_as(0, RV_MEDIA_LIST_GENIUS_MIXES));
    u32 set = lists_set;
    assert(rv_media_list_get(&opened[0], &info) == RV_OK && info.count == 2);
    assert(!strcmp(row_at(0).title, "Rock Mix") && !*row_at(0).subtitle);
    has(1, RV_MEDIA_ROW_KIND_FOLDER, 16, 0, 0, 0);
    assert(opened[0].count(&opened[0], &count) == RV_UNSUPPORTED && lists_set == set);
    mixes = 30;
    assert(rv_media_list_get(&opened[0], &info) == RV_OK && info.count == 12);
    items_alive = 0;
}

static void test_calls(void)
{
    /* Without a gap on the iPod, where a pointer has 4 bytes. */
    assert(offsetof(struct rv_media_row, items) == 3 * sizeof(char *));
    assert(offsetof(struct rv_media_row, reserved) -
               offsetof(struct rv_media_row, items) == 11);
    assert(offsetof(struct rv_media_list_info, title) == 8);
    assert(offsetof(struct rv_media_list_info, list) == 8 + sizeof(char *));

    shown_rows = 3;
    assert(open_as(0, RV_MEDIA_LIST_PODCASTS));
    struct rv_media_list_info info = {.size = sizeof info - 1};
    struct rv_media_row row = {.size = sizeof row - 1};
    assert(rv_media_list_get(&opened[0], &info) == RV_BAD_ARGUMENT);
    assert(rv_media_list_get(&opened[0], NULL) == RV_BAD_ARGUMENT);
    assert(rv_media_row(&opened[0], 0, &row) == RV_BAD_ARGUMENT);
    assert(rv_media_row(&opened[0], 0, NULL) == RV_BAD_ARGUMENT);
    info.size = sizeof info, row.size = sizeof row;
    assert(rv_media_list_get(NULL, &info) == RV_BAD_ARGUMENT);
    struct rv_media_selection other = opened[0];
    other.get = NULL;
    assert(rv_media_list_get(&other, &info) == RV_BAD_ARGUMENT);
    other = opened[0], other.size--;
    assert(rv_media_row(&other, 0, &row) == RV_BAD_ARGUMENT);
    assert(rv_media_list_get(&opened[0], &info) == RV_OK);
    assert(info.count == 3 && info.list == RV_MEDIA_LIST_PODCASTS);
    assert(IS_STRING(info.title, RES_MediaLists_Podcasts_String));
    assert(rv_media_row(&opened[0], 2, &row) == RV_OK);
    assert(rv_media_row(&opened[0], 3, &row) == RV_NOT_FOUND);
    assert(rv_media_row(&opened[0], UINT32_MAX, &row) == RV_NOT_FOUND);
    /* A list below another canvas reads its rows until that one takes them. */
    assert(open_as(1, RV_MEDIA_LIST_MOVIES));
    show(0);
    assert(rv_media_list_get(&opened[0], &info) == RV_OK);
    show(1);
    assert(rv_media_list_get(&opened[0], &info) == RV_OK);
    assert(rv_media_list_get(&opened[1], &info) == RV_OK);
    assert(info.list == RV_MEDIA_LIST_MOVIES);
    assert(rv_media_list_get(&opened[0], &info) == RV_CONFLICT);
}

static void test_audiobook_row(void)
{
    static struct host_record book = {.artwork = 3};
    static const int32_t chosen[] = {0, 5, INT32_MAX};
    struct osos_media_item item;
    u32 count;
    any_item = &book;
    shown_rows = 2;
    for (u32 i = 0; i < sizeof chosen / sizeof *chosen; i++) {
        CURRENT_ROW = chosen[i], items_built = 1; /* by Audiobooks, which is open */
        assert(open_as(0, RV_MEDIA_LIST_AUDIOBOOK_CHAPTERS));
        assert(item_asked == chosen[i] && browse_audiobook(LIST(0)) == chosen[i]);
        assert(RECORD(opened[0].item) == &book);
        CURRENT_ROW = 77; /* a list above */
        has(1, RV_MEDIA_ROW_KIND_CHAPTER, 0, 0, 0, 0);
        assert(CURRENT_ROW == chosen[i]);
        item_asked = -1;
        assert(opened[0].get(&opened[0], 0, (struct rv_media_item *)&item) == RV_OK);
        assert(item_asked == chosen[i]);
        assert(opened[0].get(&opened[0], 1, (struct rv_media_item *)&item) == RV_NOT_FOUND);
        assert(opened[0].count(&opened[0], &count) == RV_OK && count == 1);
    }
    CURRENT_ROW = -1;
    count = allocations;
    assert(!open_as(0, RV_MEDIA_LIST_AUDIOBOOK_CHAPTERS));
    assert(allocations == count - 1); /* the copy of the open before it */
}

static void test_resume(void)
{
    static struct host_record book, other;
    static const struct {
        u32 bookmark;
        uint8_t remembers, stopped;
        struct host_record *playing;
        uint8_t resumes;
    } cases[] = {
        {9999, 1, 1, NULL, 0},   {10000, 1, 1, NULL, 1}, {10000, 0, 1, NULL, 0},
        {0, 1, 1, &book, 0},     {0, 1, 0, &book, 1},    {0, 0, 0, &book, 1},
        {9999, 1, 0, &other, 0}, {0, 1, 0, NULL, 0},     {10000, 1, 0, &other, 1},
    };
    any_item = &book;
    shown_rows = 2;
    CURRENT_ROW = 0, items_built = 1;
    assert(open_as(0, RV_MEDIA_LIST_AUDIOBOOK_CHAPTERS));
    for (u32 i = 0; i < sizeof cases / sizeof *cases; i++) {
        book.bookmark = cases[i].bookmark, book.remembers = cases[i].remembers;
        stopped = cases[i].stopped, playing = cases[i].playing;
        struct rv_media_list_info info = {.size = sizeof info};
        assert(rv_media_list_get(&opened[0], &info) == RV_OK);
        assert(info.count == 2u + cases[i].resumes);
        struct rv_media_row row = row_at(0);
        int action = row.kind == RV_MEDIA_ROW_KIND_ACTION;
        assert(action == cases[i].resumes);
        assert(action == IS_STRING(row.title, RES_MediaLists_Resume_String));
        has(1, RV_MEDIA_ROW_KIND_CHAPTER, 0, 0, 0, 0);
    }
}

/* State `seed` of the browser. Every field, name and choice differs from another's. */
static uint8_t states[4][sizeof browser];

static void fill_browser(u32 seed, void *list)
{
    drop_choices();
    SET(browser, MediaBrowser_list, void *, list);
    SET(browser, MediaBrowser_include_kinds, u32, 10 + seed);
    SET(browser, MediaBrowser_exclude_kinds, u32, 20 + seed);
    SET(browser, MediaBrowser_order_selector, u32, 30 + seed);
    SET(browser, MediaBrowser_order_flag, uint8_t, (uint8_t)(40 + seed));
    SET(browser, MediaBrowser_compilation_albums, uint8_t, seed & 1);
    SET(browser, MediaBrowser_exclude_compilations, uint8_t, !(seed & 1));
    SET(browser, MediaBrowser_season_filter, int32_t, 50 + (int32_t)seed);
    *chosen_row(browser, SEASON) = (int32_t)(100 * seed + SEASON);
    for (u32 g = 0; g < NAMES; g++) {
        *chosen_row(browser, g) = (int32_t)(100 * seed + g);
        uint16_t *name = name_filter(browser, g);
        name[0] = seed == 1 && g == ARTIST ? 255 : seed == 2 && g == ALBUM ? 0 : 3 + g;
        for (u32 i = 1; i <= name[0]; i++)
            name[i] = (uint16_t)(1000 * seed + 10 * g + i % 7);
    }
    memcpy(states[seed], browser, sizeof browser);
}

/* Whether the browser shows the state again, with nothing chosen in the group `own`
 * and any order of the rows. */
static int shows(u32 seed, u32 own)
{
    static uint8_t want[sizeof browser];
    memcpy(want, states[seed], sizeof want);
    memcpy(want + MediaBrowser_order_selector, browser + MediaBrowser_order_selector,
           MediaBrowser_order_flag + 1 - MediaBrowser_order_selector);
    if (own < GROUPS)
        *chosen_row(want, own) = -1;
    if (own < NAMES)
        memset(name_filter(want, own), 0, 2 * (1 + 3 + own));
    if (own == SEASON)
        SET(want, MediaBrowser_season_filter, int32_t, -1);
    return !memcmp(want, browser, sizeof want);
}

#define restored(i) browse_restore(LIST(i), model, 0, NULL)
/* The list was not on the browser and is again, with its order, and then stays. */
#define BACK(i, seed)                                                                  \
    (restored(i) && shows(seed, GROUPS) && browse_order(LIST(i), browser) &&           \
     !memcmp(browser, states[seed], sizeof browser) && !restored(i))

static void test_browse(void)
{
    close_list(0);
    close_list(1);
    assert(!allocations);
    matches_dropped = 0;
    fill_browser(1, &mix);
    browse_keep(LIST(0), browser);
    assert(!restored(0) && !matches_dropped);
    fill_browser(2, &all);
    browse_keep(LIST(1), browser);
    assert(allocations == 2);

    /* Each of the two comes back over the other. */
    for (int i = 0; i < 2; i++) {
        assert(BACK(0, 1));
        assert(BACK(1, 2));
    }
    assert(matches_dropped == 4);
    /* One field that differs is enough. */
    static const u32 fields[] = {
        MediaBrowser_include_kinds, MediaBrowser_exclude_kinds, MediaBrowser_order_selector,
        MediaBrowser_season_filter, MediaBrowser_compilation_albums,
        MediaBrowser_exclude_compilations};
    for (u32 i = 0; i < sizeof fields / sizeof *fields; i++) {
        browser[fields[i]] ^= 1;
        assert(BACK(1, 2));
    }
    for (u32 g = 0; g < NAMES; g++) {
        uint16_t *name = name_filter(browser, g);
        name[name[0]] ^= 1;
        assert(BACK(1, 2));
    }
    SET(browser, MediaBrowser_list, void *, &on_the_go);
    assert(BACK(1, 2));
    /* The list's own group stays without a chosen row. */
    *chosen_row(browser, ARTIST) = 4;
    assert(browse_restore(LIST(1), model, MediaBrowser_selected_artist, NULL));
    assert(shows(2, ARTIST));
    assert(!browse_restore(LIST(1), model, MediaBrowser_selected_artist, NULL));
    assert(browse_restore(LIST(1), model, MediaBrowser_selected_season, NULL));
    assert(shows(2, SEASON));
    assert(!browse_restore(LIST(1), model, MediaBrowser_selected_season, NULL));
    /* The copy of a list that closed is gone, the other's is not. */
    browse_forget(LIST(1));
    browse_forget(LIST(1));
    assert(allocations == 1 && !restored(1) && !browse_order(LIST(1), browser));
    assert(browse_audiobook(LIST(1)) == -1);
    assert(restored(0) && shows(1, GROUPS));
    /* A playlist opens by its view. */
    struct view view;
    GIVE(&view, &mix);
    fill_browser(2, &all);
    playlists_opened = 0;
    assert(browse_restore(LIST(0), model, 0, &view) && playlists_opened == 1);
    assert(shows(1, GROUPS));
    /* Podcasts and iTunes U are no lists of the library. A list that is gone gives the
     * first one. */
    static struct host_list *const outside[] = {&collections, NULL};
    for (u32 i = 0; i < 2; i++) {
        fill_browser(3, outside[i]);
        browse_keep(LIST(0), browser);
        fill_browser(1, &mix);
        assert(allocations == 1 && restored(0) && shows(3, GROUPS));
    }
    fill_browser(1, &mix);
    podcasts_gone = 1;
    assert(restored(0) && RV_FIELD(browser, MediaBrowser_list, void *) == library[0]);
    /* Without memory a list has no copy, not an old one. */
    alloc_fails = 1;
    browse_keep(LIST(0), browser);
    assert(!allocations && !restored(0) && browse_audiobook(LIST(0)) == -1);
    alloc_fails = podcasts_gone = 0;
}

static void info_is(int i, u32 count)
{
    struct rv_media_list_info info = {.size = sizeof info};
    assert(rv_media_list_get(&opened[i], &info) == RV_OK && info.count == count);
}

/* A canvas shows again after another list took the browser, and reads an item first. */
static void test_items_again(void)
{
    static const u32 lists[] = {RV_MEDIA_LIST_SONGS, RV_MEDIA_LIST_MOVIES,
                                RV_MEDIA_LIST_VIDEO_PLAYLIST_CONTENTS,
                                RV_MEDIA_LIST_AUDIOBOOK_CHAPTERS};
    struct osos_media_item item;
    any_item = NULL, shown_rows = 2;
    left_list = &mix;
    for (u32 i = 0; i < 2 * sizeof lists / sizeof *lists; i++) {
        u32 list = lists[i / 2];
        fill_browser(1, &mix);
        CURRENT_ROW = 1, items_built = 1;
        assert(open_as(0, list));
        info_is(0, 2);
        fill_browser(2, &all);
        assert(open_as(1, RV_MEDIA_LIST_PODCASTS));
        info_is(1, 2);
        show(0);
        assert(!items_built);
        if (i % 2) {
            info_is(0, 2);
        } else {
            assert(opened[0].get(&opened[0], 0, (struct rv_media_item *)&item) == RV_OK);
            int row = list == RV_MEDIA_LIST_AUDIOBOOK_CHAPTERS;
            assert(RECORD(&item) == items_shown[row]);
        }
        assert(built_at_set && shows(1, GROUPS));
    }
    left_list = NULL;
}

/* Podcasts and iTunes U mark the playlist that plays while they are open. */
static void test_marks(void)
{
    close_list(0);
    close_list(1);
    for (int i = 0; i < 2; i++) {
        marks[0] = marks[1] = -1, marked = 0;
        assert(open_as(0, i ? RV_MEDIA_LIST_ITUNES_U : RV_MEDIA_LIST_PODCASTS));
        assert(marks[i] == 1 && marks[!i] == -1 && marked == 1);
        assert(open_as(1, i ? RV_MEDIA_LIST_ITUNES_U_EPISODES
                            : RV_MEDIA_LIST_PODCAST_EPISODES));
        close_list(1);
        assert(marks[i] == 1 && marked == 1);
        close_list(0);
        assert(!marks[i] && marks[!i] == -1 && marked == 2);
    }
    marked = 0;
    left_list = &mix;
    for (u32 list = 1; list < sizeof list_kinds / sizeof *list_kinds; list++)
        if (list != RV_MEDIA_LIST_PODCASTS && list != RV_MEDIA_LIST_ITUNES_U) {
            CURRENT_ROW = 0;
            assert(open_as(0, list));
            close_list(0);
        }
    assert(!marked);
}

static void test_category(void)
{
    fill_browser(1, &mix);
    SET(browser, MediaBrowser_include_kinds, u32, MediaKind_MusicVideo);
    assert(open_as(0, RV_MEDIA_LIST_MUSIC_VIDEOS));
    SET(LIST(0), MediaListController_category, uint8_t, ASKED);
    lists_set = 0;
    info_is(0, 2);
    assert(RV_FIELD(selection_model, MediaListSelection_category, uint8_t) == GIVEN);
    info_is(0, 2);
    assert(lists_set == 1);
    /* The canvas slides out, until Apple's list sets its category. */
    top_controller = &canvas;
    info_is(0, 2);
    SET(selection_model, MediaListSelection_category, uint8_t, ASKED);
    struct rv_media_list_info info = {.size = sizeof info};
    assert(rv_media_list_get(&opened[0], &info) == RV_CONFLICT && lists_set == 1);
    show(0);
    info_is(0, 2);
    assert(lists_set == 2);
}

static void test_order(void)
{
    fill_browser(1, &mix);
    u32 order = RV_FIELD(browser, MediaBrowser_order_selector, u32);
    assert(open_as(0, RV_MEDIA_LIST_ALBUMS));
    lists_set = 0, albums_order = 77;
    for (u32 i = 1; i <= 3; i++) {
        matches_dropped = 0;
        info_is(0, 2);
        assert(lists_set == i && order_at_set == order && matches_dropped == (i > 1));
        assert(RV_FIELD(browser, MediaBrowser_order_selector, u32) == albums_order);
        /* The order the build leaves is no other list's. */
        info_is(0, 2);
        has(1, RV_MEDIA_ROW_KIND_GROUP, 4, 41, 0, 0);
        assert(lists_set == i && matches_dropped == (i > 1));
        /* Another list leaves nothing but its order. */
        SET(browser, MediaBrowser_order_selector, u32, 5 + i);
    }
    albums_order = 0;
}

int main(void)
{
#define METHOD(methods, offset, function) (methods[(offset) / 4] = (uintptr_t)(function))
    METHOD(model_methods, LibraryBrowser_current_list_method, current_list_method);
    METHOD(model_methods, LibraryBrowser_select_list_method, select_list_method);
    METHOD(model_methods, LibraryBrowser_select_value_method, select_album_method);
    METHOD(model_methods, LibraryBrowser_album_tracks_method, album_tracks_method);
    METHOD(model_methods, LibraryBrowser_album_artwork_id_method, album_artwork_method);
    METHOD(model_methods, LibraryBrowser_get_order_flag_method, order_flag_method);
    METHOD(model_methods, LibraryBrowser_video_playlist_value_method, video_playlist_method);
    METHOD(model_methods, LibraryBrowser_genius_mix_count_method, mix_count_method);
    METHOD(model_methods, LibraryBrowser_genius_mix_method, mix_method);
    METHOD(model_methods, SongModel_get_item_method, item_method);
    METHOD(player_methods, MediaPlayerItemInterface_is_stopped_method, stopped_method);
    METHOD(playlists_methods, ScreenController_activate_method, enter_method);
    SET(model, 0, void *, model_methods);
    SET(model, LibraryBrowser_browser, void *, browser);
    SET(browser_owner, MediaBrowser_library, void *, library);
    SET(browser_owner, MediaBrowser_library_count, u32, sizeof library / sizeof *library);
    drop_choices();
    test_tables(), test_items(), test_rows(), test_genius(), test_calls();
    test_audiobook_row(), test_resume(), test_browse();
    test_items_again(), test_marks(), test_category(), test_order();
    close_list(0);
    assert(!allocations);
    return 0;
}
