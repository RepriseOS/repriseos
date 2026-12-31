/* SPDX-License-Identifier: GPL-3.0-only */
/* An extension's screen in place of one of Apple's: which screen is which, and when
 * Apple's own opens. */
#include <assert.h>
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
#undef NATIVE_CALL
#define NATIVE_CALL(name) fake_##name
/* Apple's fields lie on 4 bytes. A `u32` field has 4 also where replace.c counts in
 * words of the host. */
#define FIELD_u32 uint32_t
#define FIELD_uint8_t uint8_t
#define FIELD_uint16_t uint16_t
#define FIELD_void void
#undef RV_FIELD
#define RV_FIELD(base, offset, type)                                                   \
    (((struct __attribute__((packed)) { FIELD_##type at; } *)((uint8_t *)(base) +      \
                                                              (offset)))               \
         ->at)

/* One of Apple's controllers, its library view and the browser of that. */
struct apple {
    _Alignas(8) uint8_t bytes[0x100];
    uint32_t screen;
};

static uint8_t layout_manager[0x100], navigator[0x40], app[App_disk_mode_state + 1];
static _Alignas(8) uint8_t model[LibraryBrowser_bytes + 8], browser[0x1000];
static void *app_pointer = app, *top;
static const char *request; /* what a row of a context menu left for the navigator */
static int items_alive, locked, video_kind;
static void *player_object = app;
static uint8_t record[MediaRecord_flags_8f + 1];
static void *playing = record;
#undef ADDR_App
#define ADDR_App (&app_pointer)
static _Alignas(8) uint8_t power[PowerController_screen + 8];
static void *power_pointer = power;
#undef ADDR_PowerController_Instance
#define ADDR_PowerController_Instance (&power_pointer)

static int needs_combination;

int rvx_combination_needed(void)
{
    return needs_combination;
}

#define osos_string_init_text(string, text) ((string)->data = (char *)(text))
#define osos_string_destroy(string) ((string)->data = NULL)
#define osos_media_item_init(item)                                                     \
    (*(item) = (struct osos_media_item){0}, items_alive++)
#define osos_media_item_valid(item) ((item)->record != NULL)
#define osos_player_get() player_object
#define osos_player_current_item(player, item)                                         \
    ((void)(player), (item)->record = playing)

static void *fake_UI_GetLayoutManager(void)
{
    return layout_manager;
}

static void *fake_LibraryModelRef_Get(void *reference)
{
    void *view;
    memcpy(&view, reference, sizeof view);
    return view;
}

static int fake_NavigatorProperties_Has(void *properties, void *key)
{
    return request && !strcmp(request, ((struct osos_string *)key)->data);
}

static uint32_t fake_MediaItem_HasKind8062(struct MediaItem *item)
{
    return video_kind;
}

static void fake_MediaItem_Destroy(struct MediaItem *item)
{
    items_alive--;
}

static int jump_blocked;

static void *fake_NowPlayingModel_Get(void)
{
    return NULL;
}

static void fake_NowPlayingModel_BlockIdleJump(void *m)
{
    jump_blocked++;
}

static void fake_NowPlayingModel_AllowIdleJump(void *m)
{
    jump_blocked--;
}

/* What the way back and Apple's plain lists call, which this test does not reach. */
#define UNUSED(name) static __typeof__(name) *const fake_##name;
UNUSED(ScreenDefinition_GetOrInsertLayout)
UNUSED(Controller_AssignEventMap)
UNUSED(UI_ClearLayoutEventTables)

/* Apple's pop of the top controller. */
static uint32_t controllers_popped;

static void fake_Navigator_PopControllers(void *n, uint32_t after_first, uint32_t b,
                                          uint32_t screen)
{
    assert(n == navigator && after_first == (controllers_popped != 0));
    memcpy(&top, ((struct apple *)top)->bytes + ScreenController_below, sizeof top);
    controllers_popped++;
}

#include "../../../core/runtime/hooks/core_sites.h"
#include "../../../core/runtime/libraries/pages/page.h"
#include "../../../core/runtime/services/ui_timer.h"

/* A hook holds its handler in a word, which is a pointer of the host here. */
struct host_hook {
    uintptr_t site, value;
    int16_t priority;
    uint8_t mode, reserved;
};

static const struct host_hook *push_hook, *pop_hook;

static int host_bind(const struct host_hook *hook)
{
    if (hook->site == RV_CORE_SITE_Navigator_Push_slot)
        push_hook = hook;
    else
        pop_hook = hook;
    return RV_OK;
}

static void host_unbind(const struct host_hook *hook)
{
    abort();
}

/* Apple's push, the only method behind a hook here. */
static u32 apple_pushes, pops_passed;

static uintptr_t host_next(const void *next, uintptr_t n, uintptr_t controller,
                           uintptr_t flags, uintptr_t d, uintptr_t e, uintptr_t f)
{
    if (!flags) { /* Navigator_PopUntilScreen, whose second argument is a screen */
        pops_passed++;
        return 0;
    }
    assert(n == (uintptr_t)navigator && flags == 7);
    memcpy(((struct apple *)controller)->bytes + ScreenController_below, &top,
           sizeof top);
    top = (void *)controller;
    apple_pushes++;
    return 1;
}

struct frame *rvx_top;
struct rvx_stand_in rvx_stand_in;
const struct context *rvx_origin;

void *rvx_top_controller(void)
{
    return top;
}

u32 rvx_screen_id(void *controller)
{
    return controller ? ((struct apple *)controller)->screen : 0;
}

static void *framed; /* a frame's controller */
static struct frame *frame_of_framed;

struct frame *rvx_frame_of(void *controller)
{
    if (!controller || controller != framed)
        return NULL;
    return frame_of_framed ? frame_of_framed : (struct frame *)framed;
}

int rvx_locked(void)
{
    return locked;
}

/* The media lists: a list has rows while it has a library. */
static u32 listed, lists_closed;
static int without_rows;
static struct rv_media_selection listed_rows;

static int list_replaced(u32 list, void *controller, struct rv_media_selection *out)
{
    listed = list;
    if (without_rows)
        return 0;
    listed_rows = (struct rv_media_selection){.size = sizeof *out, .owner = controller};
    *out = listed_rows;
    return 1;
}

static void list_closed(const void *controller)
{
    assert(controller == listed_rows.owner);
    lists_closed++;
}

static const struct rvx_media_list_calls media = {.replaced = list_replaced,
                                                  .closed = list_closed};

const struct rvx_media_list_calls *rvx_media_list_library(void)
{
    return &media;
}

int rvx_media_list_need(Pkg *p)
{
    return 1;
}

/* The extension's screen opens. */
static u32 own_opens, opened_for;
static const void *opened_rows;
static int open_result;

int rvx_open(Pkg *p, const char *id, void *arg, void *controller)
{
    assert(!strcmp(id, "own") && controller == top && rvx_stand_in.opening);
    own_opens++;
    opened_for = rvx_stand_in.screen;
    opened_rows = rvx_origin->selection ? rvx_origin->selection->owner : NULL;
    return open_result;
}

u32 rvx_enter(const Pkg *p)
{
    return 0;
}

void rvx_leave(u32 outer)
{
}

void *page_stand_in_aside(void)
{
    return NULL;
}

void page_recording_opened(void *controller)
{
    (void)controller;
}

void page_stand_in_back(void *kept)
{
}

static void fake_NavigatorProperties_Keep(void *properties,
                                          const struct osos_string *all)
{
}

static int draws_lists, pages_opened;

int page_draws_lists(void)
{
    return draws_lists;
}

void page_search_closed(const struct frame *f)
{
}

struct page_wishes page_asked;
static int apple_runs;

int page_apple_runs(void)
{
    return apple_runs;
}

const struct screen *page_apple_screen(void *controller)
{
    static const struct screen page = {.kind = RV_SCREEN_KIND_DYNAMIC_LIST};
    return &page;
}

void page_note_drop(void)
{
}

int rvx_open_core(const struct screen *s, void *arg, void *controller, int stock_look)
{
    pages_opened++;
    own_opens++;
    return RV_OK;
}

static int may_open;

int page_may_open(void)
{
    return may_open;
}

static u32 chosen_item;

int page_choose_stock(u32 item)
{
    chosen_item = item;
    return RV_OK;
}

static int trials, trial_result;

static int take_trial(const Pkg *p)
{
    trials++;
    return trial_result;
}

const struct rvx_trial_calls *rvx_trial_library(int load)
{
    static const struct rvx_trial_calls trial = {.take = take_trial};
    return &trial;
}

static uint32_t switches; /* the settings that are on, a bit each */

int rv_setting_int_get(rv_extension_handle self, uint16_t key)
{
    return switches >> key & 1;
}

static int warnings;

uint32_t rv_log_write(rv_extension_handle self, uint32_t level, const char *format, ...)
{
    warnings++;
    return 0;
}

struct frame *rvx_drawing;

const Pkg *page_interface(void)
{
    return NULL;
}

int rv_interface_set(rv_extension_handle self, const char *screen, uint32_t kinds)
{
    abort();
}

static struct frame *popped;

void rvx_pop_later(struct frame *f)
{
    popped = f;
}

static struct frame *shown_frame;

struct frame *rvx_shown(void)
{
    return shown_frame;
}

static int radio_in;

int page_radio_connected(void)
{
    return radio_in;
}

static int waits;

static struct frame *slideshow;

struct frame *page_slideshow_below(uint32_t screen)
{
    return screen == RES_PhotosMenu_Screen ? slideshow : NULL;
}

void page_slideshow_makes_way(void *controller)
{
}

void page_drawn_opens(void *controller)
{
}

void rvx_ui_timer_arm(struct rvx_ui_timer *timer, uint32_t ms)
{
    waits++;
}

void rvx_ui_timer_start(struct rvx_ui_timer *timer, uint32_t ms)
{
    waits++;
}

#define rvx_hook host_hook
#define rvx_bind_core host_bind
#define rvx_unbind_core host_unbind
#define rvx_next host_next
#define u32 uintptr_t
/* page.h has these with the narrow `u32`. */
#define page_on_stack page_is_open
#define page_place_of place_of_frame
#include "../../../core/runtime/libraries/pages/replace.c"
#undef u32

static const struct {
    uint32_t screen, which, list;
} table[] = {
    {RES_MainMenus_Main_Screen, RV_PLACE_HOME, 0},
    {RES_MainMenus_Music_Screen, RV_PLACE_MUSIC, 0},
    {RES_NowPlaying_Screen, RV_PLACE_NOW_PLAYING, 0},
    {RES_MediaLists_Playlists_Screen, RV_PLACE_PLAYLISTS, RV_MEDIA_LIST_PLAYLISTS},
    {RES_MediaLists_Artists_Screen, RV_PLACE_ARTISTS, RV_MEDIA_LIST_ARTISTS},
    {RES_MediaLists_Albums_Screen, RV_PLACE_ALBUMS, RV_MEDIA_LIST_ALBUMS},
    {RES_MediaLists_Songs_Screen, RV_PLACE_SONGS, RV_MEDIA_LIST_SONGS},
    {RES_MediaLists_Genres_Screen, RV_PLACE_GENRES, RV_MEDIA_LIST_GENRES},
    {RES_MediaLists_Composers_Screen, RV_PLACE_COMPOSERS, RV_MEDIA_LIST_COMPOSERS},
    {RES_MediaLists_NestedPlaylists_Screen, RV_PLACE_PLAYLIST_CONTENTS,
     RV_MEDIA_LIST_PLAYLIST_CONTENTS},
    {RES_MediaLists_Podcasts_Screen, RV_PLACE_PODCASTS, RV_MEDIA_LIST_PODCASTS},
    {RES_MediaLists_PodcastEpisodes_Screen, RV_PLACE_PODCAST_EPISODES,
     RV_MEDIA_LIST_PODCAST_EPISODES},
    {RES_MediaLists_iTunesU_Screen, RV_PLACE_ITUNES_U, RV_MEDIA_LIST_ITUNES_U},
    {RES_MediaLists_iTunesUEpisodes_Screen, RV_PLACE_ITUNES_U_EPISODES,
     RV_MEDIA_LIST_ITUNES_U_EPISODES},
    {RES_MediaLists_Audiobooks_Screen, RV_PLACE_AUDIOBOOKS, RV_MEDIA_LIST_AUDIOBOOKS},
    {RES_MediaLists_AudiobookChapters_Screen, RV_PLACE_AUDIOBOOK_CHAPTERS,
     RV_MEDIA_LIST_AUDIOBOOK_CHAPTERS},
    {RES_MediaLists_Movies_Screen, RV_PLACE_MOVIES, RV_MEDIA_LIST_MOVIES},
    {RES_MediaLists_TVShows_Screen, RV_PLACE_TV_SHOWS, RV_MEDIA_LIST_TV_SHOWS},
    {RES_MediaLists_TVSeasons_Screen, RV_PLACE_TV_SEASONS, RV_MEDIA_LIST_TV_SEASONS},
    {RES_MediaLists_TVEpisodes_Screen, RV_PLACE_TV_EPISODES, RV_MEDIA_LIST_TV_EPISODES},
    {RES_MediaLists_VideoPlaylists_Screen, RV_PLACE_VIDEO_PLAYLISTS,
     RV_MEDIA_LIST_VIDEO_PLAYLISTS},
    {RES_MediaLists_MixedVideoTracks_Screen, RV_PLACE_VIDEO_PLAYLIST_CONTENTS,
     RV_MEDIA_LIST_VIDEO_PLAYLIST_CONTENTS},
    {RES_MediaLists_Genius_Screen, RV_PLACE_GENIUS, RV_MEDIA_LIST_GENIUS},
    {RES_MediaLists_GeniusMixes_Screen, RV_PLACE_GENIUS_MIXES,
     RV_MEDIA_LIST_GENIUS_MIXES},
    {RES_MediaLists_Rentals_Screen, RV_PLACE_RENTALS, RV_MEDIA_LIST_RENTALS},
    {RES_ChargingMode_Screen, RV_PLACE_CHARGING, 0},
    {RES_NowPlaying_Idle_Screen, RV_PLACE_IDLE_CLOCK, 0},
    {RES_PhotosMenu_Screen, RV_PLACE_PHOTOS, 0},
    {RES_ExtrasMenu_Screen, RV_PLACE_EXTRAS, 0},
    {RES_SettingsMenu_Main_Screen, RV_PLACE_SETTINGS, 0},
    {RES_VideosMenu_Screen, RV_PLACE_VIDEOS, 0},
    {RES_Radio_Screen, RV_PLACE_RADIO, 0},
    {RES_CoverFlow_Screen, RV_PLACE_COVER_FLOW, 0},
    {RES_Search_Main_Screen, RV_PLACE_SEARCH, 0},
    {RES_Calendar_Monthly_Screen, RV_PLACE_CALENDAR, 0},
    {RES_Clock_Screen, RV_PLACE_CLOCKS, 0},
    {RES_Stopwatch_Screen, RV_PLACE_STOPWATCH, 0},
    {RES_Stopwatch_SessionSummary_Screen, RV_PLACE_STOPWATCH_SESSION, 0},
    {RES_Settings_DateTime_SetDate_Screen, RV_PLACE_DATE, 0},
    {RES_Settings_DateTime_SetTime_Screen, RV_PLACE_TIME, 0},
    {RES_Settings_DateTime_SetTimeZone_Screen, RV_PLACE_TIME_ZONE, 0},
    {RES_Alarms_Set_Alarm_Date_Screen, RV_PLACE_ALARM_DATE, 0},
    {RES_Alarms_Set_Alarm_Time_Screen, RV_PLACE_ALARM_TIME, 0},
};

static struct apple controller_of(uint32_t screen)
{
    struct apple c = {.screen = screen};
    void *view = model;
    memcpy(c.bytes + MediaListController_model, &view, sizeof view);
    return c;
}

static void library_of(uint32_t kinds)
{
    void *b = browser;
    memcpy(model + LibraryBrowser_browser, &b, sizeof b);
    memcpy(browser + MediaBrowser_include_kinds, &kinds, sizeof kinds);
    memset(browser + MediaBrowser_exclude_kinds, 0xff, sizeof kinds);
}

static void is(uint32_t screen, uint32_t which, uint32_t list)
{
    struct apple c = controller_of(screen);
    uintptr_t shown_list = 99;
    assert(shown_by(&c, &shown_list) == which && shown_list == list);
}

static void test_screens(void)
{
    /* Music Videos shares the screens of Artists and Songs and has no row. Games cannot
     * be replaced. */
    assert(sizeof table / sizeof *table == RV_PLACE_COUNT - 3);
    library_of(MediaKind_Music);
    for (unsigned i = 0; i < sizeof table / sizeof *table; i++)
        is(table[i].screen, table[i].which, table[i].list);
    is(0, RV_PLACE_NONE, 0);
    is(RES_RentalInfo_Screen, RV_PLACE_NONE, 0);
    is(RES_MediaLists_GeniusPlaylist_Screen, RV_PLACE_PLAYLIST_CONTENTS,
       RV_MEDIA_LIST_PLAYLIST_CONTENTS); /* a saved one */
    library_of(MediaKind_Music | MediaKind_MusicVideo);
    is(RES_MediaLists_Artists_Screen, RV_PLACE_ARTISTS, RV_MEDIA_LIST_ARTISTS);
    is(RES_MediaLists_Songs_Screen, RV_PLACE_SONGS, RV_MEDIA_LIST_SONGS);

    library_of(MediaKind_MusicVideo);
    is(RES_MediaLists_Artists_Screen, RV_PLACE_MUSIC_VIDEOS,
       RV_MEDIA_LIST_MUSIC_VIDEO_ARTISTS);
    is(RES_MediaLists_Songs_Screen, RV_PLACE_MUSIC_VIDEOS, RV_MEDIA_LIST_MUSIC_VIDEOS);
    is(RES_MediaLists_Albums_Screen, RV_PLACE_ALBUMS, RV_MEDIA_LIST_ALBUMS);

    /* A list without a library is one of music. */
    memset(model, 0, sizeof model);
    is(RES_MediaLists_Songs_Screen, RV_PLACE_SONGS, RV_MEDIA_LIST_SONGS);
    struct apple bare = {.screen = RES_MediaLists_Artists_Screen};
    uintptr_t list;
    assert(shown_by(&bare, &list) == RV_PLACE_ARTISTS);
    assert(list == RV_MEDIA_LIST_ARTISTS);
    library_of(MediaKind_Music);
}

/* Pushes `c` over `below`: 1 when the extension's screen opened, 0 for Apple's. */
static int own_shows(struct apple *c, void *below)
{
    typedef uintptr_t (*Push)(void *, void *, uintptr_t, const void *);
    uint32_t own = own_opens, apples = apple_pushes;
    top = below;
    memcpy(navigator + Navigator_top_controller, &top, sizeof top);
    listed = 0, opened_rows = NULL;
    uintptr_t result = ((Push)push_hook->value)(navigator, c, 7, NULL);
    assert(!rvx_origin && !rvx_stand_in.controller && !rvx_stand_in.opening);
    assert(result == apple_pushes - apples);
    assert(own_opens - own + apple_pushes - apples == 1 || open_result != RV_OK);
    return !result;
}

static struct screen own_screen = {.id = "own", .kind = RV_SCREEN_KIND_CANVAS};
static struct rvx_descriptor descriptor = {.screens = &own_screen, .screen_count = 1};
static struct rvx_module module = {.desc = &descriptor};
static struct rvx_manifest manifest;
static struct rvx_package extension = {.modules = &module, .manifest = &manifest},
                          another = {.modules = &module, .manifest = &manifest};

static int replace(struct rvx_package *p, uint32_t which, const char *id)
{
    const struct rv_binding b = {.place = (uint8_t)which, .screen = id};
    const char *own;
    int result = id ? may_bind(p, &b, &own) : RV_OK;
    if (result == RV_OK) {
        replaced[which].owner = id ? p : NULL;
        replaced[which].id = id ? own : NULL;
    }
    return result;
}

/* Without a radio the screen in place of Apple's closes, also after one above it did. */
static void test_radio(void)
{
    struct frame f = {.stock_screen = RES_Radio_Screen};
    page_radio_pass();
    shown_frame = &f;
    radio_in = 1;
    page_radio_pass();
    radio_in = 0;
    f.covered = 1;
    page_radio_pass();
    assert(!popped);
    f.covered = 0;
    page_radio_pass();
    assert(popped == &f);
    popped = NULL;
    f.stock_screen = RES_PhotosMenu_Screen;
    page_radio_pass();
    assert(!popped);
    shown_frame = NULL;
}

static void test_replace(void)
{
    assert(replace(&extension, RV_PLACE_NONE, "own") == RV_BAD_ARGUMENT);
    assert(replace(&extension, RV_PLACE_COUNT, "own") == RV_BAD_ARGUMENT);
    assert(replace(&extension, RV_PLACE_GAMES, "own") == RV_BAD_ARGUMENT);
    assert(replace(&extension, RV_PLACE_PODCASTS, "none") == RV_NOT_FOUND);
    /* The power controller's screens take a canvas, the others any kind. */
    own_screen.kind = RV_SCREEN_KIND_LIST;
    for (uint32_t i = RV_PLACE_MUSIC; i < RV_PLACE_GAMES; i++)
        assert(replace(&extension, i, "own") ==
               (i == RV_PLACE_CHARGING || i == RV_PLACE_IDLE_CLOCK ? RV_BAD_ARGUMENT
                                                                   : RV_OK));
    own_screen.kind = RV_SCREEN_KIND_CANVAS;
    for (uint32_t i = RV_PLACE_MUSIC; i < RV_PLACE_GAMES; i++)
        assert(replace(&extension, i, "own") == RV_OK);

    struct apple below = {.screen = RES_RentalInfo_Screen};
    for (unsigned i = 1; i < sizeof table / sizeof *table; i++) {
        struct apple c = controller_of(table[i].screen);
        assert(own_shows(&c, &below) && opened_for == table[i].screen);
        assert(listed == table[i].list);
        assert(opened_rows == (table[i].list ? &c : NULL));
    }
    struct apple c = controller_of(RES_RentalInfo_Screen);
    assert(!own_shows(&c, &below));
    top = &below;
    assert(page_on_stack(RES_RentalInfo_Screen));
    assert(!page_on_stack(RES_VoiceMemos_Main_Menu_Screen));

    /* A list without its rows stays Apple's. */
    without_rows = 1;
    c = controller_of(RES_MediaLists_AudiobookChapters_Screen);
    assert(!own_shows(&c, &below));
    c = controller_of(RES_MainMenus_Music_Screen);
    assert(own_shows(&c, &below));
    without_rows = 0;

    /* Music Videos goes to its own screen, also with Songs given back. */
    c = controller_of(RES_MediaLists_Songs_Screen);
    assert(replace(&extension, RV_PLACE_SONGS, NULL) == RV_OK);
    assert(!own_shows(&c, &below));
    library_of(MediaKind_MusicVideo);
    assert(own_shows(&c, &below) && listed == RV_MEDIA_LIST_MUSIC_VIDEOS);
    library_of(MediaKind_Music);
    assert(replace(&extension, RV_PLACE_SONGS, "own") == RV_OK);

    /* Apple's list opens after a failure, and its rows are given up. */
    uint32_t closed = lists_closed;
    assert(own_shows(&c, &below) && lists_closed == closed);
    open_result = RV_NO_MEMORY;
    assert(!own_shows(&c, &below) && lists_closed == closed + 1);
    open_result = RV_OK;
}

static void test_refused(void)
{
    struct apple below = {.screen = RES_MainMenus_Music_Screen};
    struct apple c = controller_of(RES_MediaLists_Artists_Screen);
    uint16_t *transition = rvx_saved_transition();
    assert(replace(&extension, RV_PLACE_GENIUS, "own") == RV_OK);
    assert(own_shows(&c, &below));
    navigator[Navigator_popping] = 1;
    assert(!own_shows(&c, &below) && !listed);
    navigator[Navigator_popping] = 0;
    c.bytes[ScreenController_pass_through] = 1;
    assert(!own_shows(&c, &below) && !listed);
    c.bytes[ScreenController_pass_through] = 0;
    locked = 1;
    assert(!own_shows(&c, &below) && !listed);
    locked = 0;
    app[App_disk_mode_state] = DiskModeState_Idle + 1;
    assert(!own_shows(&c, &below) && !listed);
    app[App_disk_mode_state] = DiskModeState_Idle;
    *transition = Transition_Instant;
    assert(own_shows(&c, &below));

    /* The way back leaves out a list that opened hidden. */
    *transition = Transition_Hidden;
    assert(!own_shows(&c, &below) && !listed);
    *transition = Transition_Standard;
    assert(!c.bytes[ScreenController_pass_through]);
    struct apple songs = controller_of(RES_RentalInfo_Screen);
    assert(!own_shows(&songs, &c) && c.bytes[ScreenController_pass_through]);
    c.bytes[ScreenController_pass_through] = 0;

    /* Browse Album goes through Apple's lists to the songs. */
    request = "SelectAlbum";
    assert(!own_shows(&c, &below));
    songs = controller_of(RES_MediaLists_Songs_Screen);
    assert(own_shows(&songs, &below));
    /* So does Start Genius, through Playlists. */
    request = "StartGenius";
    songs = controller_of(RES_MediaLists_Genius_Screen);
    assert(!own_shows(&c, &below) && own_shows(&songs, &below));
    request = NULL;
    assert(own_shows(&c, &below));
}

static void test_video(void)
{
    struct apple below = {.screen = RES_MainMenus_Music_Screen};
    struct apple c = controller_of(RES_NowPlaying_Screen);
    jump_blocked = 0;
    assert(own_shows(&c, &below) && jump_blocked == 1);
    video_kind = 1;
    assert(!own_shows(&c, &below));
    video_kind = 0;
    record[MediaRecord_flags_8f] = MediaRecordFlags8F_Video;
    assert(!own_shows(&c, &below));
    record[MediaRecord_flags_8f] = (uint8_t)~MediaRecordFlags8F_Video;
    assert(own_shows(&c, &below));
    video_kind = 1;
    playing = NULL;
    assert(own_shows(&c, &below));
    player_object = NULL;
    playing = record;
    assert(own_shows(&c, &below));
    assert(!items_alive);
}

static void *held_screen(void)
{
    void *held;
    memcpy(&held, power + PowerController_screen, sizeof held);
    return held;
}

/* Closes the screen in place of `c` while the power controller holds `held`. */
static void close_own(struct apple *c, void *held)
{
    struct frame f = {.stock_screen = c->screen, .stock_controller = c};
    memcpy(power + PowerController_screen, &held, sizeof held);
    listed_rows.owner = c;
    page_stand_in_closed(&f);
}

static void test_closed(void)
{
    struct apple other = controller_of(RES_ChargingMode_Screen);
    top = NULL;
    for (unsigned i = 1; i < sizeof table / sizeof *table; i++) {
        struct apple c = controller_of(table[i].screen);
        int opened_by_power = table[i].which == RV_PLACE_CHARGING ||
                              table[i].which == RV_PLACE_IDLE_CLOCK;
        uint32_t closed = lists_closed;
        close_own(&c, &c);
        assert(held_screen() == (opened_by_power ? NULL : &c));
        /* Only a list has a library view to give up. */
        assert(lists_closed - closed == (table[i].list != 0));
        close_own(&c, &other);
        assert(held_screen() == &other);
    }
    struct apple plain = controller_of(RES_RentalInfo_Screen);
    uint32_t closed = lists_closed;
    close_own(&plain, NULL);
    assert(lists_closed == closed);
    power_pointer = NULL;
    close_own(&other, NULL);
    power_pointer = power;
}

/* Apple's lists as pages. One Apple opens hidden stays its own, but the list of the
 * stopwatch is there for the way back. */
static void test_pages(void)
{
    struct apple list = {.screen = RES_Alarms_Menu_Screen},
                 log = {.screen = RES_Stopwatch_Menu_Screen};
    struct apple below = {.screen = RES_MainMenus_Main_Screen};
    uint16_t *transition = rvx_saved_transition();
    draws_lists = 1;
    pages_opened = 0;
    assert(own_shows(&list, &below) && own_shows(&log, &below) && pages_opened == 2);
    *transition = Transition_Hidden;
    assert(!own_shows(&list, &below) && pages_opened == 2);
    assert(own_shows(&log, &below) && pages_opened == 3);
    log.bytes[ScreenController_pass_through] = 1;
    assert(!own_shows(&log, &below) && pages_opened == 3);
    *transition = Transition_Standard;
    draws_lists = 0;
}

/* A page of Apple's goes back to a screen that is not open. */
static void test_pop(void)
{
    uintptr_t (*pop)(void *, uintptr_t, uintptr_t, const void *) =
        (uintptr_t (*)(void *, uintptr_t, uintptr_t, const void *))pop_hook->value;
    struct apple below = {.screen = RES_ExtrasMenu_Screen};
    top = &below;
    apple_runs = 1;
    pops_passed = 0;
    assert(!pop(navigator, RES_MainMenus_Music_Screen, 0, NULL));
    assert(page_asked.close && !pops_passed);
    page_asked.close = 0;
    pop(navigator, RES_ExtrasMenu_Screen, 0, NULL);
    assert(!page_asked.close && pops_passed == 1);
    /* An extension's screen below the page is open too, a page on top is not. */
    struct apple above = {.screen = RES_MainMenus_Music_Screen};
    framed = &below;
    memcpy(above.bytes + ScreenController_below, &top, sizeof top);
    top = &above;
    pop(navigator, RES_ExtrasMenu_Screen, 0, NULL);
    assert(!page_asked.close && pops_passed == 2);
    framed = &above;
    pop(navigator, RES_MainMenus_Music_Screen, 0, NULL);
    assert(page_asked.close && pops_passed == 2);
    page_asked.close = 0;
    framed = NULL;
    top = &below;
    apple_runs = 0;
    pop(navigator, RES_MainMenus_Music_Screen, 0, NULL);
    assert(!page_asked.close && pops_passed == 3);
}

/* The extension's Main menu ends a pop, except on a locked iPod: Apple's opens the
 * lock screen, and the extension's opens after the combination. */
static void test_locked_pop(void)
{
    uintptr_t (*pop)(void *, uintptr_t, uintptr_t, const void *) =
        (uintptr_t (*)(void *, uintptr_t, uintptr_t, const void *))pop_hook->value;
    struct apple stock = {.screen = RES_MainMenus_Main_Screen};
    struct apple own = {.screen = RES_MainMenus_Music_Screen};
    struct apple above = {.screen = RES_ExtrasMenu_Screen};
    void *below = &stock;
    memcpy(own.bytes + ScreenController_below, &below, sizeof below);
    below = &own;
    memcpy(above.bytes + ScreenController_below, &below, sizeof below);
    struct frame f = {
        .root = 1, .ctx.controller = &own, .stock_screen = RES_MainMenus_Main_Screen};
    framed = &own;
    frame_of_framed = &f;
    home = 1;
    replaced[RV_PLACE_HOME].owner = &extension;
    replaced[RV_PLACE_HOME].id = "own";
    request = NULL;

    top = &above;
    pops_passed = controllers_popped = 0;
    pop(navigator, RES_MainMenus_Main_Screen, 0, NULL);
    assert(top == &own && controllers_popped == 1 && !pops_passed);

    needs_combination = 1;
    for (apple_runs = 0; apple_runs < 2; apple_runs++) {
        top = &above;
        page_asked.close = 0;
        pops_passed = controllers_popped = 0;
        pop(navigator, RES_MainMenus_Main_Screen, 0, NULL);
        assert(pops_passed == 1 && !controllers_popped && !page_asked.close);
    }
    apple_runs = 0;
    /* The slideshow goes back to the canvas that opened it. */
    f.stock_screen = 0;
    slideshow = &f;
    needs_combination = 0;
    top = &above;
    pops_passed = controllers_popped = 0;
    pop(navigator, RES_PhotosMenu_Screen, 0, NULL);
    assert(top == &own && controllers_popped == 1 && !pops_passed);
    slideshow = NULL;
    needs_combination = 1;
    /* Another screen's place still ends its pop. */
    f.stock_screen = RES_MainMenus_Music_Screen;
    top = &above;
    pops_passed = controllers_popped = 0;
    pop(navigator, RES_MainMenus_Music_Screen, 0, NULL);
    assert(top == &own && !pops_passed);

    /* The extension's waits on Apple's until the combination is typed. */
    framed = NULL;
    frame_of_framed = NULL;
    top = &stock;
    waits = 0;
    uint32_t opens = own_opens;
    pop(navigator, RES_MainMenus_Main_Screen, 0, NULL);
    assert(waits == 1 && own_opens == opens);
    needs_combination = 0;
    wait_main(&main_timer);
    assert(waits == 1 && own_opens == opens + 1);
}

/* A request goes on from the extension's last canvas, and Menu returns to it. */
static void test_request(void)
{
    uintptr_t (*pop)(void *, uintptr_t, uintptr_t, const void *) =
        (uintptr_t (*)(void *, uintptr_t, uintptr_t, const void *))pop_hook->value;
    static const struct screen canvas = {.kind = RV_SCREEN_KIND_CANVAS};
    static struct apple deep[17];
    struct apple stock = {.screen = RES_MainMenus_Main_Screen};
    struct apple own = {.screen = 1}, menu = {.screen = RES_ExtrasMenu_Screen};
    struct frame f = {.ctx = {.self = &extension, .controller = &own},
                      .screen = &canvas,
                      .stock_screen = RES_MediaLists_Songs_Screen};
    void *below = &stock;
    memcpy(own.bytes + ScreenController_below, &below, sizeof below);
    below = &own;
    memcpy(menu.bytes + ScreenController_below, &below, sizeof below);
    framed = &own;
    frame_of_framed = &f;
    home = 0;
    replaced[RV_PLACE_HOME].owner = NULL;

    request = "SelectAlbum";
    top = &menu;
    chosen_item = 0;
    pops_passed = controllers_popped = 0;
    pop(navigator, RES_MainMenus_Main_Screen, 0, NULL);
    assert(top == &own && controllers_popped == 1 && !pops_passed);
    assert(chosen_item == RES_MainMenu_Music_Item);
    /* Refresh: the new Genius playlist replaces the one on screen. */
    f.stock_screen = RES_MediaLists_Genius_Screen;
    pop(navigator, RES_MainMenus_Main_Screen, 0, NULL);
    assert(!pops_passed);
    request = "StartGenius";
    pop(navigator, RES_MainMenus_Main_Screen, 0, NULL);
    assert(pops_passed == 1);
    /* Without a request, over a drawn page or a canvas that
     * closes, while nothing may open and on a deep stack
     * Apple's Main menu shows. */
    f.stock_screen = RES_MediaLists_Songs_Screen;
    request = NULL;
    pop(navigator, RES_MainMenus_Main_Screen, 0, NULL);
    request = "SelectArtist";
    f.page = &canvas;
    pop(navigator, RES_MainMenus_Main_Screen, 0, NULL);
    f.page = NULL;
    f.pop_pending = 1;
    pop(navigator, RES_MainMenus_Main_Screen, 0, NULL);
    f.pop_pending = 0;
    may_open = RV_NOT_READY;
    pop(navigator, RES_MainMenus_Main_Screen, 0, NULL);
    may_open = RV_OK;
    for (unsigned i = 0; i < 17; i++) {
        below = i ? (void *)&deep[i - 1] : &own;
        memcpy(deep[i].bytes + ScreenController_below, &below, sizeof below);
    }
    top = &deep[16];
    pop(navigator, RES_MainMenus_Main_Screen, 0, NULL);
    assert(pops_passed == 6);
    request = NULL;
    framed = frame_of_framed = NULL;
}

/* The descriptor's bindings: one extension at a time, a switch, and the way back. */
static void test_bindings(void)
{
    static const struct rv_binding looks[] = {
        RV_BIND(RV_PLACE_HOME, "own", .setting = 3),
        RV_BIND(RV_PLACE_ALBUMS, "own"),
        RV_BIND(RV_PLACE_RADIO, "gone"),
        RV_BIND(RV_PLACE_SONGS, "own", .setting = 4),
    };
    struct apple stock = {.screen = RES_MainMenus_Main_Screen};
    struct apple below = {.screen = RES_MainMenus_Music_Screen};
    struct apple songs = controller_of(RES_MediaLists_Songs_Screen);
    struct apple extras = controller_of(RES_ExtrasMenu_Screen);
    memset(replaced, 0, sizeof replaced);
    *rvx_saved_transition() = Transition_Standard; /* a request left it hidden */
    descriptor.bindings = looks;
    descriptor.binding_count = 4;
    warnings = waits = trials = 0;
    page_bind_places(&extension);
    assert(warnings == 1 && !replaced[RV_PLACE_RADIO].owner); /* no such canvas */
    assert(replaced[RV_PLACE_ALBUMS].owner == &extension);
    page_bind_places(&another);
    assert(warnings == 2 && replaced[RV_PLACE_ALBUMS].owner == &extension);

    /* A switch counts from the next opening, for the Main menu at once. */
    assert(!own_shows(&songs, &below) && !home && !trials);
    switches = 1 << 4;
    assert(own_shows(&songs, &below));
    switches |= 1 << 3;
    top = &stock;
    page_home_pass();
    page_home_pass();
    assert(home && waits == 1 && trials == 1);
    struct frame f = {
        .root = 1, .ctx.controller = &below, .stock_screen = RES_MainMenus_Main_Screen};
    rvx_top = &f;
    popped = NULL;
    switches = 0;
    page_home_pass();
    assert(!home && popped == &f && !f.root);

    /* An unbound menu can still be a page of the interface. */
    draws_lists = 1;
    pages_opened = 0;
    assert(own_shows(&extras, &below) && pages_opened == 1);
    draws_lists = 0;

    /* The way back closes what is open. A trial that cannot be saved keeps Apple's. */
    struct frame albums = {.ctx.self = &extension,
                           .ctx.controller = &below,
                           .stock_screen = RES_MediaLists_Albums_Screen};
    const struct rv_context ctx = {.self = (rv_extension_handle)&extension};
    rvx_top = &albums;
    popped = NULL;
    trial_result = RV_DISK_ERROR;
    switches = 1 << 3;
    page_home_pass();
    assert(!home);
    trial_result = RV_OK;
    rvx_drawing = &albums;
    assert(rv_interface_disable(&ctx) == RV_BAD_CONTEXT);
    rvx_drawing = NULL;
    assert(rv_interface_disable(&ctx) == RV_OK && popped == &albums);
    assert(!replaced[RV_PLACE_ALBUMS].owner);
    assert(rv_interface_disable(&ctx) == RV_NOT_FOUND);
    rvx_top = NULL;
}

int main(void)
{
    app[App_disk_mode_state] = DiskModeState_Idle;
    test_screens();
    test_radio();
    test_replace();
    test_refused();
    test_video();
    test_closed();
    test_pop();
    test_locked_pop();
    test_pages();
    test_request();
    test_bindings();
    return 0;
}
