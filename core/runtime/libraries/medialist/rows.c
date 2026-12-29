/* SPDX-License-Identifier: GPL-3.0-only */

/* What Apple's media lists show, for a canvas (rv_media_list_get, rv_media_row).
 *
 * MediaListSelection, which Apple's list views ask for their rows, answers here
 * too: it knows the order of the playlists, the All and Genius rows and the texts
 * for unknown names. It holds one list at a time, and all lists share one browser
 * with one selected artist, album, genre, composer and playlist. rows_prepare
 * does for the screen on top what a list's layout does as Apple shows it. */

#include "medialist.h"
#include "runtime/ui/screens.h"

/* The longest text a row gives, with its end. */
enum { TEXT_BYTES = 160 };

/* The properties of the two lines. `selected` and `select` are the group a row
 * chooses on the browser; a list shows its rows without one. A group without
 * `select` is built again (browse_restore), with its unplayed marks. */
static const struct {
    uint16_t title, subtitle, selected, select;
} rows[] = {
    [RV_MEDIA_LIST_SONGS] = {Property_SongTitle, Property_SongArtist, 0, 0},
    [RV_MEDIA_LIST_ALBUMS] = {Property_AlbumName, Property_AlbumArtist,
                              MediaBrowser_selected_album,
                              LibraryBrowser_select_value_method},
    [RV_MEDIA_LIST_PODCAST_EPISODES] = {Property_EpisodeTitle, Property_EpisodeDate, 0,
                                        0},
    [RV_MEDIA_LIST_ARTISTS] = {Property_ArtistName, 0, MediaBrowser_selected_artist,
                               LibraryBrowser_select_artist_method},
    [RV_MEDIA_LIST_GENRES] = {Property_GenreName, Property_GenreDetail,
                              MediaBrowser_selected_genre,
                              LibraryBrowser_select_genre_method},
    [RV_MEDIA_LIST_COMPOSERS] = {Property_ComposerName, 0,
                                 MediaBrowser_selected_composer,
                                 LibraryBrowser_select_composer_method},
    [RV_MEDIA_LIST_PLAYLISTS] = {Property_PlaylistName, Property_PlaylistDetail, 0, 0},
    [RV_MEDIA_LIST_PLAYLIST_CONTENTS] = {Property_NestedPlaylistRow,
                                         Property_NestedPlaylistDetail, 0, 0},
    [RV_MEDIA_LIST_PODCASTS] = {Property_PodcastName, Property_PodcastEpisodeCount,
                                MediaBrowser_selected_podcast, 0},
    [RV_MEDIA_LIST_ITUNES_U] = {Property_ITunesUName, Property_ITunesUEpisodeCount,
                                MediaBrowser_selected_itunes_u, 0},
    [RV_MEDIA_LIST_ITUNES_U_EPISODES] = {Property_EpisodeTitle, Property_EpisodeDate, 0,
                                         0},
    [RV_MEDIA_LIST_AUDIOBOOKS] = {Property_AudiobookTitle, Property_AudiobookAuthor, 0,
                                  0},
    [RV_MEDIA_LIST_AUDIOBOOK_CHAPTERS] = {Property_ChapterTitle, 0, 0, 0},
    [RV_MEDIA_LIST_MOVIES] = {Property_MovieTitle, Property_MovieLength, 0, 0},
    [RV_MEDIA_LIST_TV_SHOWS] = {Property_TVShowName, Property_TVShowDetail,
                                MediaBrowser_selected_series, 0},
    [RV_MEDIA_LIST_TV_SEASONS] = {Property_TVSeasonName, Property_TVSeasonEpisodeCount,
                                  MediaBrowser_selected_season, 0},
    [RV_MEDIA_LIST_TV_EPISODES] = {Property_EpisodeTitle, Property_EpisodeDate, 0, 0},
    [RV_MEDIA_LIST_MUSIC_VIDEO_ARTISTS] = {Property_ArtistName, 0,
                                           MediaBrowser_selected_artist,
                                           LibraryBrowser_select_artist_method},
    [RV_MEDIA_LIST_MUSIC_VIDEOS] = {Property_SongTitle, Property_SongArtist, 0, 0},
    [RV_MEDIA_LIST_VIDEO_PLAYLISTS] = {Property_VideoPlaylistName,
                                       Property_VideoPlaylistCount, 0, 0},
    [RV_MEDIA_LIST_VIDEO_PLAYLIST_CONTENTS] = {Property_NestedVideoPlaylistRow,
                                               Property_NestedVideoPlaylistDetail, 0,
                                               0},
    [RV_MEDIA_LIST_GENIUS] = {Property_GeniusSongTitle, Property_GeniusSongArtist, 0,
                              0},
    [RV_MEDIA_LIST_RENTALS] = {Property_RentalTitle, Property_RentalTimeLeft, 0, 0},
    [RV_MEDIA_LIST_GENIUS_MIXES] = {0}, /* no list of the shared selection */
};

/* A MediaListView, which Apple's code fills. */
struct view {
    u32 words[MediaListView_bytes / 4];
};

static char texts[2][TEXT_BYTES]; /* of the last row */

static void *shared(void)
{
    return NATIVE_CALL(MediaListSelection_GetInstance)();
}

static void *model_of(const struct rv_media_selection *selection)
{
    return NATIVE_CALL(LibraryModelRef_Get)((void *)selection->owner);
}

static void *browser_of(void *model)
{
    return RV_FIELD(model, LibraryBrowser_browser, void *);
}

static struct view current_list(void *model)
{
    struct view v;
    NATIVE_CALL(MediaListView_Init)(&v, NULL, 0);
    RV_METHOD(model, LibraryBrowser_current_list_method, void (*)(void *, void *))
    (model, &v);
    return v;
}

/* Apple's screen shows one mix at a time and has room for the covers of these. */
enum { MIXES = 12 };

static u32 mix_count(void *model)
{
    u32 count = RV_METHOD(model, LibraryBrowser_genius_mix_count_method,
                          u32 (*)(void *))(model);
    return count < MIXES ? count : MIXES;
}

static struct view mix_at(void *model, u32 index)
{
    struct view v;
    RV_METHOD(model, LibraryBrowser_genius_mix_method, void (*)(void *, void *, u32))
    (&v, model, index);
    return v;
}

static struct view child(struct view *list, u32 index)
{
    struct view v;
    NATIVE_CALL(MediaListView_GetChild)(&v, list, index);
    return v;
}

static struct view playlist(u32 index)
{
    struct view v;
    NATIVE_CALL(MediaListSelection_GetPlaylist)(&v, shared(), (int)index);
    return v;
}

/* The titles Apple's layouts and controllers set only as they show. */
static u32 own_title(u32 list)
{
    return list == RV_MEDIA_LIST_PODCASTS   ? RES_MediaLists_Podcasts_String
           : list == RV_MEDIA_LIST_ITUNES_U ? RES_MediaLists_iTunesU_String
           : list == RV_MEDIA_LIST_VIDEO_PLAYLISTS
               ? RES_MediaLists_VideoPlaylists_String
           : list == RV_MEDIA_LIST_GENIUS  ? RES_MediaLists_Genius_String
           : list == RV_MEDIA_LIST_RENTALS ? RES_MediaLists_Rentals_String
           : list == RV_MEDIA_LIST_GENIUS_MIXES
               ? RES_MediaLists_GeniusMixes_String
               : 0;
}

static void set_title(u32 list, void *title)
{
    if (own_title(list)) {
        u32 text[NativeString_bytes / 4];
        struct NativeString *string = (struct NativeString *)text;
        NATIVE_CALL(NativeString_InitUtf8)(
            string, NATIVE_CALL(ResourceService_GetString)(
                        NATIVE_CALL(UI_GetResourceService)(), own_title(list)));
        NATIVE_CALL(NativeString_Assign)(title, string);
        NATIVE_CALL(NativeString_Destroy)(string);
        return;
    }
    NATIVE_CALL(NativeString_Assign)(
        title, NATIVE_CALL(MediaListSelection_GetTitle)(shared()));
}

/* What the opener left for the list, NULL or 0 for nothing. */
static void *opened_with(u32 name, int pointer)
{
    void *properties = (void *)ADDR_NavigatorProperties, *value = NULL;
    struct osos_string key;
    osos_string_init_text(&key, (const char *)name);
    if (NATIVE_CALL(NavigatorProperties_Has)(properties, &key))
        value = pointer ? NATIVE_CALL(NavigatorProperties_GetPointer)(properties, &key)
                        : (void *)(uintptr_t)NATIVE_CALL(
                              NavigatorProperties_GetInteger)(properties, &key);
    osos_string_destroy(&key);
    return value;
}

/* What Apple's Playlists does as the navigator enters it, without its screen: its
 * title, its Genius row and its kinds. It also saves On-The-Go or a Genius playlist
 * there, which Save Playlist only asks for. */
void rows_enter_playlists(uint8_t *controller)
{
    typedef void (*Activate)(void *, u32);
    ((const Activate *)
         ADDR_PlaylistsController_vtable)[ScreenController_activate_method / 4](
        controller, 1);
}

/* The owner of the selection rows_prepare had last. */
static const void *prepared;
static uint8_t prepared_category; /* Apple gives music videos another than asked */

void rows_changed(void)
{
    prepared = NULL;
}

/* The Genius playlist is no list of the browser. */
void rows_item(u32 list, void *model, int32_t row, struct osos_media_item *item)
{
    if (list == RV_MEDIA_LIST_GENIUS)
        osos_genius_get_item(osos_genius_get(), row, item);
    else
        osos_song_model_get_item(model, row, item);
}

/* Whether the shared selection still holds that list. All lists share one model, and
 * Apple's own ones set the category of theirs. */
static int held(const struct rv_media_selection *selection, void *model)
{
    const uint8_t *s = shared();
    return prepared == selection->owner &&
           NATIVE_CALL(LibraryModelRef_Get)((void *)(s + MediaListSelection_model)) ==
               model &&
           RV_FIELD(s, MediaListSelection_category, uint8_t) == prepared_category;
}

/* The screens above left their choice on the browser. 1 when it changed. */
static int select_again(u32 list, uint8_t *controller, void *model)
{
    if (list_contents(list)) {
        uint8_t *own = controller + NestedPlaylistsController_list_view;
        struct view open = current_list(model);
        if (RV_FIELD(&open, MediaListView_list, void *) ==
            RV_FIELD(own, MediaListView_list, void *))
            return 0;
        RV_METHOD(model, LibraryBrowser_select_list_method, void (*)(void *, void *))
        (model, own);
        return 1;
    }
    u32 selected = rows[list].selected;
    if (!selected || !rows[list].select ||
        RV_FIELD(browser_of(model), selected, int32_t) < 0)
        return 0;
    u32 none[BrowserValue_bytes / 4];
    NATIVE_CALL(BrowserValue_InitEmpty)(none);
    RV_METHOD(model, rows[list].select, void (*)(void *, void *))(model, none);
    NATIVE_CALL(BrowserValue_Destroy)(none);
    return 1;
}

/* The playlist that plays is one of podcasts or of iTunes U while that list is open. */
static void mark_playback(u32 list, void *browser, uint8_t on)
{
    if (list == RV_MEDIA_LIST_PODCASTS)
        NATIVE_CALL(MediaBrowser_SetPodcastsActive)(browser, on);
    else if (list == RV_MEDIA_LIST_ITUNES_U)
        NATIVE_CALL(MediaBrowser_SetITunesUActive)(browser, on);
}

void rows_closed(const void *controller)
{
    void *model = NATIVE_CALL(LibraryModelRef_Get)((uint8_t *)controller +
                                                   MediaListController_model);
    u32 screen = rvx_screen_id((void *)controller);
    browse_forget(controller);
    for (u32 list = RV_MEDIA_LIST_PODCASTS; model && list <= RV_MEDIA_LIST_ITUNES_U;
         list++)
        if (screen == list_kinds[list].screen && browser_of(model))
            mark_playback(list, browser_of(model), 0);
}

void rows_opened(u32 list, uint8_t *controller)
{
    void *model =
        NATIVE_CALL(LibraryModelRef_Get)(controller + MediaListController_model);
    prepared = NULL; /* a closed list may have had the same address */
    /* As a list reads them when it shows. What it opens gets them from it. */
    RV_FIELD(controller, MediaListController_show_artwork, uint8_t) =
        opened_with(ADDR_NavigatorKey_ShowTrackArtwork, 0) != NULL;
    RV_FIELD(controller, MediaListController_in_videos, uint8_t) =
        opened_with(ADDR_NavigatorKey_InVideoHierarchy, 0) != NULL;
    if (list == RV_MEDIA_LIST_PLAYLISTS) {
        rows_enter_playlists(controller);
    } else if (list_contents(list)) {
        NATIVE_CALL(MediaListView_Init)
        (controller + NestedPlaylistsController_list_view,
         opened_with(ADDR_NavigatorKey_PlaylistPtr, 1), 0);
        select_again(list, controller, model);
    } else if (browser_of(model)) {
        mark_playback(list, browser_of(model), 1);
    }
    /* Playlists sets its own kinds each time. */
    if (list != RV_MEDIA_LIST_PLAYLISTS && browser_of(model))
        browse_keep(controller, browser_of(model));
    set_title(list, controller + MediaListController_title);
    RV_FIELD(controller, MediaListController_order_flag, uint8_t) = (uint8_t)RV_METHOD(
        model, LibraryBrowser_get_order_flag_method, int (*)(void *))(model);
}

/* The list of chapters shows those of the audiobook on the current row. */
static void choose_audiobook(u32 list, const uint8_t *controller)
{
    int32_t row = controller && list == RV_MEDIA_LIST_AUDIOBOOK_CHAPTERS
                      ? browse_audiobook(controller)
                      : -1;
    if (row >= 0)
        RV_FIELD(shared(), MediaListSelection_current_row, int32_t) = row;
}

int rows_prepare(const struct rv_media_selection *selection)
{
    u32 list = list_kind(selection);
    void *model = model_of(selection);
    if (!model || !browser_of(model))
        return RV_NOT_FOUND;
    if (list == RV_MEDIA_LIST_GENIUS_MIXES)
        return RV_OK;
    uint8_t *controller = list_controller(selection);
    int changed = 0;
    u32 option = 0, category = 0;
    uint8_t genius = 0;
    if (controller) {
        changed = select_again(list, controller, model);
        changed |= browse_restore(controller, model, rows[list].selected,
                                  list_contents(list)
                                      ? controller + NestedPlaylistsController_list_view
                                      : NULL);
        if (list == RV_MEDIA_LIST_PLAYLISTS && !held(selection, model))
            rows_enter_playlists(controller);
        if (changed && !browse_order(controller, browser_of(model)))
            RV_METHOD(model, LibraryBrowser_order_flag_method, void (*)(void *, u32))
        (model, RV_FIELD(controller, MediaListController_order_flag, uint8_t));
        option = RV_FIELD(controller, MediaListController_list_option, uint8_t);
        category = RV_FIELD(controller, MediaListController_category, uint8_t);
        genius = RV_FIELD(controller, MediaListController_genius_row, uint8_t);
        if (list_contents(list) &&
            !NATIVE_CALL(MediaListView_IsValid)(controller +
                                                NestedPlaylistsController_list_view))
            return RV_NOT_FOUND;
    }
    choose_audiobook(list, controller);
    uint8_t *s = shared();
    if (!changed && held(selection, model) &&
        RV_FIELD(s, MediaListSelection_all_row, uint8_t) == option &&
        RV_FIELD(s, MediaListSelection_extra, uint8_t) == genius &&
        (list != RV_MEDIA_LIST_PLAYLISTS ||
         RV_FIELD(s, MediaListSelection_playlist_order_built, uint8_t)))
        return RV_OK;
    /* Apple's code reads an item and the chapters without building the items. */
    if (controller && browser_of(model) && list_items(list) &&
        list != RV_MEDIA_LIST_GENIUS)
        NATIVE_CALL(MediaBrowser_CountSongs)(browser_of(model));
    NATIVE_CALL(MediaListSelection_SetList)
    (s, (void *)selection->owner, category, option, genius);
    choose_audiobook(list, controller);
    prepared = selection->owner;
    prepared_category = RV_FIELD(s, MediaListSelection_category, uint8_t);
    if (list == RV_MEDIA_LIST_PLAYLISTS)
        NATIVE_CALL(MediaListSelection_BuildPlaylistOrder)(s);
    if (controller) {
        rows_count(selection); /* builds the rows of a group */
        browse_built(controller, browser_of(model));
    }
    return RV_OK;
}

/* Through the slots, so that a filter on Apple's lists works here too. */
static uintptr_t row_value(u32 property, u32 row)
{
    typedef int (*Get)(void *, u32, u32, int, uintptr_t *);
    uintptr_t value = 0;
    (*(Get *)SITE_MediaListSelection_IndexedProperty_slot)(shared(), Property_String,
                                                           property, (int)row, &value);
    return value;
}

int rows_on_the_go(void *model)
{
    struct view v = current_list(model);
    return NATIVE_CALL(MediaListView_IsOnTheGo)(&v);
}

u32 rows_songs(void *model)
{
    struct view v = current_list(model);
    return NATIVE_CALL(MediaListView_GetCount)(&v);
}

/* Apple's rule for Resume. The player can also be at an audiobook that keeps no
 * position. */
static int resumes(const struct rv_media_selection *selection)
{
    enum { SHORTEST_MS = 10000 };
    struct osos_media_item *book = (struct osos_media_item *)selection->item;
    if (!book || !osos_media_item_valid(book))
        return 0;
    if (NATIVE_CALL(MediaItem_RemembersPosition)((struct MediaItem *)book) &&
        NATIVE_CALL(MediaItem_GetBookmarkMs)((struct MediaItem *)book) >= SHORTEST_MS)
        return 1;
    void *player = NATIVE_CALL(MediaPlayer_GetItemInterface)();
    if (RV_METHOD(player, MediaPlayerItemInterface_is_stopped_method,
                  int (*)(void *))(player))
        return 0;
    struct osos_media_item item;
    osos_media_item_init(&item);
    osos_player_current_item(osos_player_get(), &item);
    int plays = osos_media_item_valid(&item) && item.record == book->record;
    NATIVE_CALL(MediaItem_Destroy)((struct MediaItem *)&item);
    return plays;
}

/* The action rows, which are items of the screen and no rows of the model. */
static u32 actions(const struct rv_media_selection *selection)
{
    if (list_kind(selection) == RV_MEDIA_LIST_AUDIOBOOK_CHAPTERS)
        return (u32)resumes(selection);
    if (list_kind(selection) == RV_MEDIA_LIST_GENIUS)
        /* Refresh, and Save Playlist until it is saved. */
        return (u32)-osos_genius_map_row(osos_genius_get(), 0);
    if (list_kind(selection) != RV_MEDIA_LIST_PLAYLIST_CONTENTS)
        return 0;
    struct view v = current_list(model_of(selection));
    return NATIVE_CALL(MediaListView_IsOnTheGo)(&v)  ? 2
           : NATIVE_CALL(MediaListView_IsGenius)(&v) ? 1
                                                     : 0;
}

enum rows_action rows_action(const struct rv_media_selection *selection, u32 index)
{
    if (index >= actions(selection))
        return ROWS_ACTION_NONE;
    if (list_kind(selection) == RV_MEDIA_LIST_AUDIOBOOK_CHAPTERS)
        return ROWS_RESUME;
    if (list_kind(selection) == RV_MEDIA_LIST_GENIUS)
        return index ? ROWS_SAVE_GENIUS : ROWS_REFRESH;
    if (!rows_on_the_go(model_of(selection)))
        return ROWS_REFRESH;
    return index ? ROWS_CLEAR : ROWS_SAVE;
}

const char *rows_action_title(enum rows_action action)
{
    static const u32 titles[] = {
        [ROWS_SAVE] = RES_MediaLists_SavePlaylist_String,
        [ROWS_CLEAR] = RES_MediaLists_ClearPlaylist_String,
        [ROWS_RESUME] = RES_MediaLists_Resume_String,
        [ROWS_REFRESH] = RES_MediaLists_Refresh_String,
        [ROWS_SAVE_GENIUS] = RES_MediaLists_SavePlaylist_String,
    };
    return NATIVE_CALL(ResourceService_GetString)(NATIVE_CALL(UI_GetResourceService)(),
                                                  titles[action]);
}

int32_t rows_leading(const struct rv_media_selection *selection)
{
    if (list_kind(selection) == RV_MEDIA_LIST_GENIUS_MIXES)
        return 0;
    const uint8_t *s = shared();
    return (int32_t)actions(selection) +
           (RV_FIELD(s, MediaListSelection_all_row, uint8_t) ||
            RV_FIELD(s, MediaListSelection_extra, uint8_t));
}

u32 rows_count(const struct rv_media_selection *selection)
{
    typedef int (*Get)(void *, u32, u32, uintptr_t *);
    uintptr_t count = 0;
    if (list_kind(selection) == RV_MEDIA_LIST_GENIUS_MIXES)
        return mix_count(model_of(selection));
    (*(Get *)SITE_MediaListSelection_Property_slot)(
        shared(), Property_Count, rows[list_kind(selection)].title, &count);
    return count + actions(selection);
}

static u32 record_artwork(void *browser, void *record)
{
    return record ? NATIVE_CALL(MediaBrowser_GetRecordArtworkId)(
                        NATIVE_CALL(MediaBrowser_GetOwner)(browser), record)
                  : 0;
}

static void describe_list(struct rv_media_row *row, struct view *v, void *browser,
                          int videos)
{
    if (!NATIVE_CALL(MediaListView_IsValid)(v))
        return;
    row->items = videos ? NATIVE_CALL(MediaListView_GetVideoCount)(v)
                        : NATIVE_CALL(MediaListView_GetMusicCount)(v);
    if (NATIVE_CALL(MediaListView_GetChildCount)(v)) {
        row->kind = RV_MEDIA_ROW_KIND_FOLDER;
        return;
    }
    row->kind = RV_MEDIA_ROW_KIND_PLAYLIST;
    struct MediaEntry *first = NATIVE_CALL(PlaybackList_GetEntryByIndex)(v, 0);
    if (first)
        row->artwork =
            record_artwork(browser, NATIVE_CALL(MediaEntry_GetRecord)(first));
}

/* Row `index` of an array of the browser, NULL past its end. */
static const uint8_t *group_row(void *browser, u32 rows_field, u32 end_field, u32 bytes,
                                u32 index)
{
    const uint8_t *row = RV_FIELD(browser, rows_field, uint8_t *) + index * bytes;
    return row < RV_FIELD(browser, end_field, uint8_t *) ? row : NULL;
}

/* The groups that a browser keeps in arrays with their counts. 0 for another list. */
static int describe_group(struct rv_media_row *row, u32 list, void *browser, u32 index)
{
    const uint8_t *group;
    if (list == RV_MEDIA_LIST_PODCASTS || list == RV_MEDIA_LIST_ITUNES_U) {
        group =
            list == RV_MEDIA_LIST_PODCASTS
                ? group_row(browser, MediaBrowser_podcast_rows,
                            MediaBrowser_podcast_rows_end, PodcastRow_bytes, index)
                : group_row(browser, MediaBrowser_itunes_u_rows,
                            MediaBrowser_itunes_u_rows_end, PodcastRow_bytes, index);
        if (group) {
            row->items = RV_FIELD(group, PodcastRow_episode_count, u32);
            row->artwork = RV_FIELD(group, PodcastRow_artwork_id, u32);
            row->unplayed = RV_FIELD(group, PodcastRow_new_episodes, uint8_t) != 0;
            row->video = RV_FIELD(group, PodcastRow_video, uint8_t) != 0;
        }
    } else if (list == RV_MEDIA_LIST_TV_SHOWS) {
        group = group_row(browser, MediaBrowser_series_rows,
                          MediaBrowser_series_rows_end, SeriesRow_bytes, index);
        if (group) {
            row->items = RV_FIELD(group, SeriesRow_episode_count, u32);
            row->artwork = RV_FIELD(group, SeriesRow_artwork_id, u32);
        }
    } else if (list == RV_MEDIA_LIST_TV_SEASONS) {
        group = group_row(browser, MediaBrowser_season_rows,
                          MediaBrowser_season_rows_end, SeasonRow_bytes, index);
        if (group)
            row->items = RV_FIELD(group, SeasonRow_episode_count, u32);
    } else {
        return 0;
    }
    return 1;
}

static void describe_item(struct rv_media_row *row, u32 list, void *model, u32 index)
{
    struct osos_media_item item;
    struct MediaItem *native = (struct MediaItem *)&item;
    row->kind = RV_MEDIA_ROW_KIND_ITEM;
    osos_media_item_init(&item);
    rows_item(list, model, (int32_t)index, &item);
    if (osos_media_item_valid(&item)) {
        row->artwork = record_artwork(browser_of(model), item.record);
        row->unplayed = (list == RV_MEDIA_LIST_PODCAST_EPISODES ||
                         list == RV_MEDIA_LIST_ITUNES_U_EPISODES) &&
                        !NATIVE_CALL(MediaItem_IsPlayed)(native);
        row->video = NATIVE_CALL(MediaItem_HasKind8062)(native) ||
                     RV_FIELD(item.record, MediaRecord_flags_8f, uint8_t) &
                         MediaRecordFlags8F_Video;
    }
    NATIVE_CALL(MediaItem_Destroy)(native);
}

static void describe(struct rv_media_row *row, u32 list, void *model, u32 index)
{
    void *browser = browser_of(model);
    if (list == RV_MEDIA_LIST_PLAYLISTS) {
        struct view v = playlist(index);
        describe_list(row, &v, browser, 0);
        return;
    }
    if (list == RV_MEDIA_LIST_VIDEO_PLAYLISTS) {
        u32 value[BrowserValue_bytes / 4]; /* it holds the list and owns nothing */
        struct view v;
        RV_METHOD(model, LibraryBrowser_video_playlist_value_method,
                  void (*)(void *, void *, u32))
        (value, model, index);
        NATIVE_CALL(MediaListView_InitFromValue)(&v, value, 0);
        describe_list(row, &v, browser, 1);
        return;
    }
    if (list == RV_MEDIA_LIST_AUDIOBOOK_CHAPTERS) {
        row->kind = RV_MEDIA_ROW_KIND_CHAPTER;
        return;
    }
    if (list_contents(list)) {
        struct view open = current_list(model);
        if (NATIVE_CALL(MediaListView_GetChildCount)(&open)) {
            struct view v = child(&open, index);
            describe_list(row, &v, browser,
                          list == RV_MEDIA_LIST_VIDEO_PLAYLIST_CONTENTS);
            return;
        }
    }
    row->kind = RV_MEDIA_ROW_KIND_GROUP;
    if (list == RV_MEDIA_LIST_ALBUMS) {
        RV_METHOD(model, LibraryBrowser_album_tracks_method,
                  void (*)(void *, u32, uint32_t *))
        (model, index, &row->items);
        row->artwork = RV_METHOD(model, LibraryBrowser_album_artwork_id_method,
                                 u32 (*)(void *, u32))(model, index);
    } else if (list == RV_MEDIA_LIST_ARTISTS ||
               list == RV_MEDIA_LIST_MUSIC_VIDEO_ARTISTS) {
        const uint8_t *first = RV_FIELD(browser, MediaBrowser_artists, uint8_t *);
        const uint8_t *end = RV_FIELD(browser, MediaBrowser_artists_end, uint8_t *);
        const uint8_t *group = first + index * ArtistGroup_bytes;
        if (group < end && RV_FIELD(group, ArtistGroup_artwork_count, u32))
            row->artwork = *RV_FIELD(group, ArtistGroup_artwork, const u32 *);
    } else if (list != RV_MEDIA_LIST_GENRES && list != RV_MEDIA_LIST_COMPOSERS &&
               !describe_group(row, list, browser, index)) {
        describe_item(row, list, model, index);
    }
}

/* Apple answers both lines from one string. A cut ends before a character. */
static const char *kept(unsigned line, const char *text)
{
    char *out = texts[line];
    unsigned n = 0;
    while (text && text[n] && n < TEXT_BYTES - 1) {
        out[n] = text[n];
        n++;
    }
    if (text && text[n])
        while (n && (text[n] & 0xc0) == 0x80)
            n--;
    out[n] = 0;
    return out;
}

/* A screen that slides out draws once more. */
int rows_ready(const struct rv_media_selection *selection)
{
    if (!list_valid(selection))
        return RV_BAD_ARGUMENT;
    struct frame *f = rvx_shown();
    int top = f && f->ctx.controller == rvx_top_controller() &&
              (!list_controller(selection) ||
               (f->ctx.selection && f->ctx.selection->owner == selection->owner));
    if (top)
        return rows_prepare(selection);
    void *model = model_of(selection);
    return model && (list_kind(selection) == RV_MEDIA_LIST_GENIUS_MIXES ||
                     held(selection, model))
               ? RV_OK
               : RV_CONFLICT;
}

int rv_media_list_get(const struct rv_media_selection *selection,
                      struct rv_media_list_info *info)
{
    if (!info || info->size < sizeof *info)
        return RV_BAD_ARGUMENT;
    int result = rows_ready(selection);
    if (result != RV_OK)
        return result;
    const uint8_t *controller = list_controller(selection);
    const char *title = controller
                            ? NATIVE_CALL(NativeString_GetUtf8)(
                                  (void *)(controller + MediaListController_title))
                            : NULL;
    info->count = rows_count(selection);
    info->title = title ? title : "";
    info->list = (uint8_t)list_kind(selection);
    return RV_OK;
}

int rv_media_row(const struct rv_media_selection *selection, uint32_t index,
                 struct rv_media_row *row)
{
    if (!row || row->size < sizeof *row)
        return RV_BAD_ARGUMENT;
    int result = rows_ready(selection);
    if (result != RV_OK)
        return result;
    if (index >= rows_count(selection))
        return RV_NOT_FOUND;
    u32 list = list_kind(selection), leading = actions(selection);
    row->items = row->artwork = 0;
    row->unplayed = row->video = 0;
    if (index < leading) {
        row->kind = RV_MEDIA_ROW_KIND_ACTION;
        row->title = kept(0, rows_action_title(rows_action(selection, index)));
        row->subtitle = kept(1, NULL);
        return RV_OK;
    }
    if (list == RV_MEDIA_LIST_GENIUS_MIXES) {
        void *model = model_of(selection);
        struct view v = mix_at(model, index);
        u32 name[NativeString_bytes / 4];
        struct NativeString *string = (struct NativeString *)name;
        row->kind = RV_MEDIA_ROW_KIND_PLAYLIST;
        describe_list(row, &v, browser_of(model), 0);
        NATIVE_CALL(MediaListView_GetName)(string, &v);
        row->title = kept(0, NATIVE_CALL(NativeString_GetUtf8)(string));
        row->subtitle = kept(1, NULL);
        NATIVE_CALL(NativeString_Destroy)(string);
        return RV_OK;
    }
    u32 shown = index - leading;
    int32_t at = (int32_t)index - rows_leading(selection);
    if (at < 0)
        row->kind = list == RV_MEDIA_LIST_PLAYLISTS ? RV_MEDIA_ROW_KIND_GENIUS
                                                    : RV_MEDIA_ROW_KIND_ALL;
    else
        describe(row, list, model_of(selection), (u32)at);
    row->title = kept(0, (const char *)row_value(rows[list].title, shown));
    u32 second = row->kind == RV_MEDIA_ROW_KIND_GENIUS ? 0 : rows[list].subtitle;
    row->subtitle = kept(1, second ? (const char *)row_value(second, shown) : NULL);
    return RV_OK;
}
