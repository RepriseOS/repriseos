/* SPDX-License-Identifier: GPL-3.0-only */
/* The rows of extensions in Apple's context menus: Now Playing, songs, albums,
 * artists, podcasts, iTunes U, audiobooks and videos. */

#include "menus.h"
#include "screen.h"

/* A song menu from the nested playlists, past the menus with layout fields. */
enum { NESTED_PLAYLISTS = RV_MENU_VIDEO_PLAYLIST_CONTEXT + 1 };

static struct context media;
static struct osos_media_item media_item;
static struct rv_media_selection selection;
/* The kind and append site of the context menu built last, and 1 between
 * hiding its pop and the action that should open a screen. */
static uint8_t menu_kind, menu_source, pop_hidden;

void rvx_context_row(struct context *ctx, void *controller)
{
    if (media.controller != controller)
        return;
    ctx->selection = media.selection;
    ctx->row = media.row;
    ctx->list = media.list;
}

static unsigned append_context(void *menu, unsigned kind, void *controller, int row,
                               const struct osos_media_item *item)
{
    media.controller = controller;
    media.list = kind == RV_MENU_NOW_PLAYING_CONTEXT ? NULL : controller;
    media.row = row;
    media.selection = NULL;
    rvx_selection_reset();
    if (item && item->record) {
        media_item = *item;
        media.selection = rvx_selection_item(&selection, &media_item);
    } else if (kind == RV_MENU_ALBUM_CONTEXT || kind == RV_MENU_ARTIST_CONTEXT)
        media.selection = rvx_selection_group(&selection, controller, row);
    unsigned added = 0;
    for (struct installed *i = rvx_installed; i; i = i->next) {
        const struct menu_entry *e = i->entry;
        if (!(e->menus & (1u << kind)) || (e->shown && !rvx_get_int(i->pkg, e->shown)))
            continue;
        media.self = i->pkg;
        media.data = e->row.data;
        if (!e->available || e->available(&media)) {
            osos_context_menu_append(menu, i->item + 2, i->action, 1);
            added++;
        }
    }
    return added;
}

unsigned rvx_video_menu(void *menu, void *controller, int row, const void *item, int tv)
{
    menu_kind = tv ? RV_MENU_TV_EPISODE_CONTEXT : RV_MENU_MOVIE_CONTEXT;
    menu_source = 0;
    return append_context(menu, tv ? RV_MENU_TV_EPISODE_CONTEXT : RV_MENU_MOVIE_CONTEXT,
                          controller, row, item);
}

/* The list controller whose context menu opened last and the model row it
 * opened on (-1 for a leading row such as All Albums). */
static void *menu_list;
static int32_t menu_row = -1;
struct rvx_media_list rvx_media_list;

/* MediaListController_HandleShowContextualMenu: (controller). */
static u32 menu_opening(u32 controller, const void *next)
{
    void *selection = NATIVE_CALL(UI_GetSelectionModel)();
    int32_t visible = (int32_t)osos_selection_index(selection);
    menu_list = NULL;
    if (visible >= 0) {
        typedef int32_t (*Map)(void *, int32_t);
        Map map = RV_FIELD(RV_FIELD(controller, 0, void **),
                           MediaListController_map_visible_row_method, Map);
        menu_row = map((void *)controller, visible);
        menu_list = (void *)controller;
    }
    return rvx_next(next, controller, 0, 0, 0, 0, 0);
}

/* The layout fields of the controller a context menu opened on, by menu kind;
 * the nested playlists' when a song menu comes from their Cancel site. */
static const struct {
    uint16_t layout, definition;
} menu_layouts[NESTED_PLAYLISTS] = {
    [RV_MENU_NOW_PLAYING_CONTEXT] = {MusicNowPlayingScreenController_layout,
                                     MusicNowPlayingScreenController_screen_definition},
    [RV_MENU_SONG_CONTEXT] = {SongListScreenController_layout,
                              SongListScreenController_screen_definition},
    [RV_MENU_ALBUM_CONTEXT] = {AlbumsScreenController_layout,
                               AlbumsScreenController_screen_definition},
    [RV_MENU_ARTIST_CONTEXT] = {ArtistsScreenController_layout,
                                ArtistsScreenController_screen_definition},
    [RV_MENU_PODCAST_EPISODE_CONTEXT] =
        {PodcastEpisodesScreenController_layout,
         PodcastEpisodesScreenController_screen_definition},
    [RV_MENU_ITUNES_U_EPISODE_CONTEXT] =
        {ITunesUEpisodesScreenController_layout,
         ITunesUEpisodesScreenController_screen_definition},
    [RV_MENU_AUDIOBOOK_CONTEXT] = {AudiobooksScreenController_layout,
                                   AudiobooksScreenController_screen_definition},
    [RV_MENU_MOVIE_CONTEXT] = {MoviesScreenController_layout,
                               MoviesScreenController_screen_definition},
    [RV_MENU_TV_EPISODE_CONTEXT] = {TVEpisodesScreenController_layout,
                                    TVEpisodesScreenController_screen_definition},
    [RV_MENU_VIDEO_PLAYLIST_CONTEXT] =
        {NestedVideoPlaylistsScreenController_layout,
         NestedVideoPlaylistsScreenController_screen_definition},
};

static u32 context_cancel(unsigned kind, unsigned source, void *menu, u32 label,
                          const char *name, u32 flags, const void *next)
{
    /* Video playlists share the nested playlists' builder and Cancel row. */
    if (source == 1 && menu_list &&
        RV_FIELD(menu_list, 0, const void *) ==
            (const void *)ADDR_NestedVideoPlaylistsScreenController_vtable)
        kind = RV_MENU_VIDEO_PLAYLIST_CONTEXT;
    if (!rvx_menus_used(1u << kind))
        return rvx_next(next, (u32)menu, label, (u32)name, flags, 0, 0);
    void *nav = ((void *(*)(void))ADDR_Navigator_Get)();
    void *c = nav ? *(void **)((uint8_t *)nav + 4) : NULL;
    int listed = c == menu_list;
    int32_t at = menu_row;
    if (rvx_media_list.opening) {
        c = rvx_media_list.controller;
        at = rvx_media_list.row;
        listed = 1;
    }
    if (c) {
        struct osos_media_item item;
        osos_media_item_init(&item);
        const struct osos_media_item *found = NULL;
        int row = -1;
        if (kind == RV_MENU_NOW_PLAYING_CONTEXT) {
            osos_player_current_item(osos_player_get(), &item);
            found = &item;
        } else if (listed) {
            row = at;
            if (kind != RV_MENU_ALBUM_CONTEXT && kind != RV_MENU_ARTIST_CONTEXT &&
                row >= 0) {
                if (source == 2) {
                    void *g = osos_genius_get();
                    osos_genius_get_item(g, osos_genius_map_row(g, row), &item);
                } else {
                    void *model = osos_song_controller_model(c);
                    if (model)
                        osos_song_model_get_item(model, row, &item);
                }
                found = &item;
            }
        }
        if (found && !NATIVE_CALL(MediaItem_IsValid)((struct MediaItem *)found))
            found = NULL;
        menu_kind = (uint8_t)kind;
        menu_source = (uint8_t)source;
        append_context(menu, kind, c, row, found);
    }
    return rvx_next(next, (u32)menu, label, (u32)name, flags, 0, 0);
}

#define CANCEL_HANDLER(name, kind, source)                                             \
    static u32 name(void *m, u32 label, const char *a, u32 flags, const void *next)    \
    {                                                                                  \
        return context_cancel(kind, source, m, label, a, flags, next);                 \
    }
CANCEL_HANDLER(song_cancel, RV_MENU_SONG_CONTEXT, 0)
CANCEL_HANDLER(playlist_cancel, RV_MENU_SONG_CONTEXT, 1)
CANCEL_HANDLER(genius_cancel, RV_MENU_SONG_CONTEXT, 2)
CANCEL_HANDLER(playing_cancel, RV_MENU_NOW_PLAYING_CONTEXT, 0)
CANCEL_HANDLER(album_cancel, RV_MENU_ALBUM_CONTEXT, 0)
CANCEL_HANDLER(artist_cancel, RV_MENU_ARTIST_CONTEXT, 0)
CANCEL_HANDLER(episode_cancel, RV_MENU_PODCAST_EPISODE_CONTEXT, 0)
CANCEL_HANDLER(itunes_cancel, RV_MENU_ITUNES_U_EPISODE_CONTEXT, 0)
CANCEL_HANDLER(book_cancel, RV_MENU_AUDIOBOOK_CONTEXT, 0)

/* A context row that opens a screen hides the menu's pop, as Apple's View
 * Album does, so no frame of the screen underneath shows between the two. */
static u32 compare(const char *a, const char *b, const void *next)
{
    for (struct installed *i = rvx_installed; i; i = i->next)
        if (i->entry->row.kind == RV_ROW_KIND_PUSH && reprise_string_equal(a, i->action)) {
            pop_hidden = 1;
            return 0;
        }
    return rvx_next(next, (u32)a, (u32)b, 0, 0, 0, 0);
}

static void show_layout(void *controller, u32 definition, u32 layout)
{
    void *prepared = NATIVE_CALL(ScreenDefinition_GetOrInsertLayout)(
        (uint8_t *)controller + definition, RV_FIELD(controller, layout, u32));
    if (prepared) {
        void *manager = NATIVE_CALL(UI_GetLayoutManager)();
        NATIVE_CALL(UI_DisplayPreparedLayout)(manager, prepared);
    }
}

/* After a context row's action: when the row hid the pop and opened nothing,
 * the layout under the menu shows again, prepared as it was. A controller
 * without layouts keeps the stock slot and has nothing to show. */
void rvx_context_done(void *controller, int opened)
{
    if (!pop_hidden)
        return;
    pop_hidden = 0;
    if (controller == rvx_media_list.controller) {
        /* The canvas is under the menu, not the list. */
        if (!opened)
            show_layout(rvx_media_list.frame->ctx.controller,
                        ResourceScreenController_screen_definition,
                        ResourceScreenController_layout);
        return;
    }
    void *switch_layout = RV_FIELD(RV_FIELD(controller, 0, void **),
                                   ScreenController_switch_layout_method, void *);
    unsigned kind = menu_kind == RV_MENU_SONG_CONTEXT && menu_source == 1
                        ? NESTED_PLAYLISTS
                        : menu_kind;
    if (opened || switch_layout == (void *)ADDR_ScreenController_SwitchLayoutDefault ||
        (kind < NESTED_PLAYLISTS && !menu_layouts[kind].definition))
        return;
    uint16_t layout = NestedPlaylistsScreenController_layout,
             definition = NestedPlaylistsScreenController_screen_definition;
    if (kind < NESTED_PLAYLISTS) {
        layout = menu_layouts[kind].layout;
        definition = menu_layouts[kind].definition;
    }
    show_layout(controller, definition, layout);
}

RVX_BOOT_DATA static const struct menu_hook hooks[] = {
    MENU_HOOK(SONG, RV_SITE_SongList_CancelAppend_call, song_cancel),
    {MENU_SONG | MENU_VIDEO_PLAYLIST,
     {RV_SITE_NestedPlaylists_CancelAppend_call, (u32)playlist_cancel, INT16_MIN,
      RV_HOOK_MODE_FILTER, 0}},
    MENU_HOOK(SONG, RV_SITE_Genius_CancelAppend_call, genius_cancel),
    MENU_HOOK(PLAYING, RV_SITE_NowPlaying_CancelAppend_call, playing_cancel),
    MENU_HOOK(ALBUM, RV_SITE_Albums_CancelAppend_call, album_cancel),
    MENU_HOOK(ARTIST, RV_SITE_Artists_CancelAppend_call, artist_cancel),
    MENU_HOOK(PODCAST, RV_SITE_PodcastEpisodes_CancelAppend_call, episode_cancel),
    MENU_HOOK(UNIVERSITY, RV_SITE_ITunesUEpisodes_CancelAppend_call, itunes_cancel),
    MENU_HOOK(BOOK, RV_SITE_Audiobooks_CancelAppend_call, book_cancel),
    {MENU_ALBUM | MENU_ARTIST,
     {RV_SITE_MediaList_OnTheGoAdd_call, (u32)rvx_selection_on_the_go, INT16_MIN,
      RV_HOOK_MODE_FILTER, 0}},
    MENU_HOOK(CONTEXT, RV_SITE_ContextMenu_ScreenActionCompare_call, compare),
    MENU_HOOK(CONTEXT, RV_SITE_MediaListController_HandleShowContextualMenu_entry,
              menu_opening),
};

RVX_BOOT void rvx_context_menus_bind(void)
{
    rvx_bind_menu_hooks(hooks, sizeof hooks / sizeof hooks[0]);
}
