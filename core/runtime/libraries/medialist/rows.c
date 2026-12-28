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
 * chooses on the browser; a list shows its rows without one. */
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

static void set_title(void *title)
{
    NATIVE_CALL(NativeString_Assign)(
        title, NATIVE_CALL(MediaListSelection_GetTitle)(shared()));
}

/* The list NestedPlaylistsController_LayoutShown selects. */
static struct MediaList *opened_list(void)
{
    const char *name = (const char *)ADDR_NavigatorKey_PlaylistPtr;
    void *properties = (void *)ADDR_NavigatorProperties;
    struct osos_string key;
    u32 allocator = 0, length = 0;
    while (name[length])
        length++;
    osos_string_init_bytes(&key, name, length, &allocator);
    struct MediaList *list = NULL;
    if (NATIVE_CALL(NavigatorProperties_Has)(properties, &key))
        list = NATIVE_CALL(NavigatorProperties_GetPointer)(properties, &key);
    osos_string_destroy(&key);
    return list;
}

/* What Apple's Playlists does as the navigator enters it, without its screen: its
 * title, its Genius row and its kinds. It also saves On-The-Go or a Genius playlist
 * there, which Save Playlist only asks for. */
static void enter_playlists(uint8_t *controller)
{
    typedef void (*Activate)(void *, u32);
    ((const Activate *)
         ADDR_PlaylistsController_vtable)[ScreenController_activate_method / 4](
        controller, 1);
}

/* The owner of the selection rows_prepare had last. */
static const void *prepared;

/* Whether the shared selection still holds that list. All lists share one model, and
 * Apple's own ones set the category of theirs. */
static int held(const struct rv_media_selection *selection, void *model)
{
    const uint8_t *s = shared(), *controller = list_controller(selection);
    u32 category =
        controller ? RV_FIELD(controller, MediaListController_category, uint8_t) : 0;
    return prepared == selection->owner &&
           NATIVE_CALL(LibraryModelRef_Get)((void *)(s + MediaListSelection_model)) ==
               model &&
           RV_FIELD(s, MediaListSelection_category, uint8_t) == category;
}

void rows_opened(u32 list, uint8_t *controller)
{
    void *model =
        NATIVE_CALL(LibraryModelRef_Get)(controller + MediaListController_model);
    prepared = NULL; /* a closed list may have had the same address */
    if (list == RV_MEDIA_LIST_PLAYLISTS) {
        enter_playlists(controller);
    } else if (list == RV_MEDIA_LIST_PLAYLIST_CONTENTS) {
        NATIVE_CALL(MediaListView_Init)
        (controller + NestedPlaylistsController_list_view, opened_list(), 0);
    }
    set_title(controller + MediaListController_title);
    RV_FIELD(controller, MediaListController_order_flag, uint8_t) = (uint8_t)RV_METHOD(
        model, LibraryBrowser_get_order_flag_method, int (*)(void *))(model);
}

/* The screens above left their choice on the browser. 1 when it changed. */
static int select_again(u32 list, uint8_t *controller, void *model)
{
    if (list == RV_MEDIA_LIST_PLAYLIST_CONTENTS) {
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
    if (!selected || RV_FIELD(browser_of(model), selected, int32_t) < 0)
        return 0;
    u32 none[BrowserValue_bytes / 4];
    NATIVE_CALL(BrowserValue_InitEmpty)(none);
    RV_METHOD(model, rows[list].select, void (*)(void *, void *))(model, none);
    NATIVE_CALL(BrowserValue_Destroy)(none);
    return 1;
}

int rows_prepare(const struct rv_media_selection *selection)
{
    u32 list = list_kind(selection);
    void *model = model_of(selection);
    if (!model || !browser_of(model))
        return RV_NOT_FOUND;
    uint8_t *controller = list_controller(selection);
    int changed = 0;
    u32 option = 0, category = 0;
    uint8_t genius = 0;
    if (controller) {
        changed = select_again(list, controller, model);
        if (list == RV_MEDIA_LIST_PLAYLISTS && !held(selection, model))
            enter_playlists(controller);
        if (changed)
            RV_METHOD(model, LibraryBrowser_order_flag_method, void (*)(void *, u32))
        (model, RV_FIELD(controller, MediaListController_order_flag, uint8_t));
        option = RV_FIELD(controller, MediaListController_list_option, uint8_t);
        category = RV_FIELD(controller, MediaListController_category, uint8_t);
        genius = RV_FIELD(controller, MediaListController_genius_row, uint8_t);
        if (list == RV_MEDIA_LIST_PLAYLIST_CONTENTS &&
            !NATIVE_CALL(MediaListView_IsValid)(controller +
                                                NestedPlaylistsController_list_view))
            return RV_NOT_FOUND;
    }
    uint8_t *s = shared();
    if (!changed && held(selection, model) &&
        RV_FIELD(s, MediaListSelection_all_row, uint8_t) == option &&
        RV_FIELD(s, MediaListSelection_extra, uint8_t) == genius &&
        (list != RV_MEDIA_LIST_PLAYLISTS ||
         RV_FIELD(s, MediaListSelection_playlist_order_built, uint8_t)))
        return RV_OK;
    NATIVE_CALL(MediaListSelection_SetList)
    (s, (void *)selection->owner, category, option, genius);
    prepared = selection->owner;
    if (list == RV_MEDIA_LIST_PLAYLISTS)
        NATIVE_CALL(MediaListSelection_BuildPlaylistOrder)(s);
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

/* The action rows, which are items of the screen and no rows of the model. */
static u32 actions(const struct rv_media_selection *selection)
{
    if (list_kind(selection) != RV_MEDIA_LIST_PLAYLIST_CONTENTS)
        return 0;
    return rows_on_the_go(model_of(selection)) ? 2 : 0;
}

enum rows_action rows_action(const struct rv_media_selection *selection, u32 index)
{
    if (index >= actions(selection))
        return ROWS_ACTION_NONE;
    return index ? ROWS_CLEAR : ROWS_SAVE;
}

const char *rows_action_title(enum rows_action action)
{
    static const u32 titles[] = {
        [ROWS_SAVE] = RES_MediaLists_SavePlaylist_String,
        [ROWS_CLEAR] = RES_MediaLists_ClearPlaylist_String,
    };
    return NATIVE_CALL(ResourceService_GetString)(NATIVE_CALL(UI_GetResourceService)(),
                                                  titles[action]);
}

int32_t rows_leading(const struct rv_media_selection *selection)
{
    const uint8_t *s = shared();
    return (int32_t)actions(selection) +
           (RV_FIELD(s, MediaListSelection_all_row, uint8_t) ||
            RV_FIELD(s, MediaListSelection_extra, uint8_t));
}

u32 rows_count(const struct rv_media_selection *selection)
{
    typedef int (*Get)(void *, u32, u32, uintptr_t *);
    uintptr_t count = 0;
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

static void describe_list(struct rv_media_row *row, struct view *v, void *browser)
{
    if (!NATIVE_CALL(MediaListView_IsValid)(v))
        return;
    row->songs = NATIVE_CALL(MediaListView_GetMusicCount)(v);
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

static void describe(struct rv_media_row *row, u32 list, void *model, u32 index)
{
    void *browser = browser_of(model);
    if (list == RV_MEDIA_LIST_PLAYLISTS) {
        struct view v = playlist(index);
        describe_list(row, &v, browser);
        return;
    }
    if (list == RV_MEDIA_LIST_PLAYLIST_CONTENTS) {
        struct view open = current_list(model);
        if (NATIVE_CALL(MediaListView_GetChildCount)(&open)) {
            struct view v = child(&open, index);
            describe_list(row, &v, browser);
            return;
        }
    }
    row->kind = RV_MEDIA_ROW_KIND_GROUP;
    if (list == RV_MEDIA_LIST_ALBUMS) {
        RV_METHOD(model, LibraryBrowser_album_tracks_method,
                  void (*)(void *, u32, uint32_t *))
        (model, index, &row->songs);
        row->artwork = RV_METHOD(model, LibraryBrowser_album_artwork_id_method,
                                 u32 (*)(void *, u32))(model, index);
    } else if (list == RV_MEDIA_LIST_ARTISTS) {
        const uint8_t *first = RV_FIELD(browser, MediaBrowser_artists, uint8_t *);
        const uint8_t *end = RV_FIELD(browser, MediaBrowser_artists_end, uint8_t *);
        const uint8_t *group = first + index * ArtistGroup_bytes;
        if (group < end && RV_FIELD(group, ArtistGroup_artwork_count, u32))
            row->artwork = *RV_FIELD(group, ArtistGroup_artwork, const u32 *);
    } else if (list != RV_MEDIA_LIST_GENRES && list != RV_MEDIA_LIST_COMPOSERS) {
        struct osos_media_item item;
        row->kind = RV_MEDIA_ROW_KIND_ITEM;
        osos_media_item_init(&item);
        osos_song_model_get_item(model, (int)index, &item);
        if (osos_media_item_valid(&item))
            row->artwork = record_artwork(browser, item.record);
        NATIVE_CALL(MediaItem_Destroy)((struct MediaItem *)&item);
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
    return model && held(selection, model) ? RV_OK : RV_CONFLICT;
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
    row->songs = row->artwork = 0;
    if (index < leading) {
        row->kind = RV_MEDIA_ROW_KIND_ACTION;
        row->title = kept(0, rows_action_title(rows_action(selection, index)));
        row->subtitle = kept(1, NULL);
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
