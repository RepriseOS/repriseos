/* SPDX-License-Identifier: GPL-3.0-only */

/* What a row of Apple's media lists does, for a canvas (rv_media_menu_open,
 * rv_media_menu_prepare and rv_media_row_select). A call creates the controller
 * of Apple's list for the canvas's model and never pushes it.
 * Its own methods then open the row's context menu or do what Select does.
 *
 * Apple drops a controller's named events unless the controller is on top.
 * Here the canvas is, so the list's event method runs them itself, and the
 * canvas hands on the rows chosen in the context menu. */

#include "runtime/ui/menus.h"
#include "runtime/ui/pages.h"
#include "runtime/ui/screens.h"
#include "resident/patch.h"
#include "medialist.h"

enum {
    PREFIX = CxxVtable_prefix_bytes / 4,
    /* A list class adds up to eight methods to the common ones, which its
     * context menu's actions and its layout switch call. */
    OWN_METHODS = 8,
    METHODS = MediaListController_show_context_menu_method / 4 + 1 + OWN_METHODS,
    GRACE_TICKS = 2,
};

/* A list lives until its canvas's next call or its canvas closes, and two
 * grace ticks longer: an event it posted may still be in the queue. */
struct list {
    struct list *next;
    struct frame *frame; /* the canvas; NULL once retiring */
    void *controller;
    const uintptr_t *stock;
    uint8_t retiring;
    uint8_t playlist; /* RV_MEDIA_LIST_PLAYLIST_CONTENTS */
    uintptr_t methods[PREFIX + METHODS];
};
static struct list *lists; /* the last call's is the first */

/* The menu a canvas draws itself (rv_media_menu_prepare): what Apple's builder put
 * in it, without Cancel. An action is a string of the firmware or of an installed
 * entry, and both stay. */
enum { MENU_ROWS = 24 };

static struct {
    struct frame *frame; /* the canvas; NULL for no menu */
    void *controller;    /* the canvas's: a later frame can have the same address */
    uint8_t playing;     /* the menu of the item that plays, without a hidden list */
    u32 count;

    struct {
        u32 item;
        const char *action;
    } rows[MENU_ROWS];
} prepared;

/* The screen and the layout Apple's own menus open each list on, and where its
 * controller keeps the definition. The layout is 0 for a list that only opens in
 * place of Apple's, which gives its own. `items`: the rows are media items.
 * `selection`: the builder of the context menu reads the row from the
 * selection too, as the list on screen counts it. */
static const struct {
    u32 screen, layout;
    uint16_t definition;
    uint8_t items, selection;
} kinds[] = {
    [RV_MEDIA_LIST_SONGS] = {RES_MediaLists_Songs_Screen,
                             RES_MediaLists_Songs_Plain_Layout,
                             SongListScreenController_screen_definition, 1, 1},
    [RV_MEDIA_LIST_ALBUMS] = {RES_MediaLists_Albums_Screen,
                              RES_MediaLists_Albums_WithArtistName_Layout,
                              AlbumsScreenController_screen_definition, 0, 0},
    [RV_MEDIA_LIST_PODCAST_EPISODES] =
        {RES_MediaLists_PodcastEpisodes_Screen,
         RES_MediaLists_PodcastEpisodes_Plain_Layout,
         PodcastEpisodesScreenController_screen_definition, 1, 0},
    [RV_MEDIA_LIST_ARTISTS] = {RES_MediaLists_Artists_Screen, 0,
                               ArtistsScreenController_screen_definition, 0, 0},
    [RV_MEDIA_LIST_GENRES] = {RES_MediaLists_Genres_Screen, 0,
                              GenresScreenController_screen_definition, 0, 0},
    [RV_MEDIA_LIST_COMPOSERS] = {RES_MediaLists_Composers_Screen, 0,
                                 ComposersScreenController_screen_definition, 0, 0},
    [RV_MEDIA_LIST_PLAYLISTS] = {RES_MediaLists_Playlists_Screen, 0,
                                 PlaylistsScreenController_screen_definition, 0, 0},
    [RV_MEDIA_LIST_PLAYLIST_CONTENTS] =
        {RES_MediaLists_NestedPlaylists_Screen, 0,
         NestedPlaylistsScreenController_screen_definition, 0, 1},
};

/* A controller keeps the id of its layout behind the definition. */
enum {
    LAYOUT = NestedPlaylistsScreenController_layout -
    NestedPlaylistsScreenController_screen_definition
};

/* The name of a "controller.*" or "contextualMenu.*" event, NULL for others.
 * The event's CppString is freed as Apple's handler takes the event. */
static const char *event_name(void *event)
{
    if (RV_FIELD(event, Event_kind, u32) != Event_Notification)
        return NULL;
    uint8_t *notification = RV_FIELD(event, Event_notification, uint8_t *);
    if (!notification ||
        RV_FIELD(notification, Notification_code, u32) != Notification_ControllerEvent)
        return NULL;
    return RV_FIELD(notification, Notification_data, const char *);
}

static struct osos_string copied(const char *name)
{
    struct osos_string copy;
    osos_string_init_text(&copy, name);
    return copy;
}

/* What the list's layout binds to the event: a handler, a navigator action. */
static void run(struct list *l, const struct osos_string *name)
{
    NATIVE_CALL(Controller_DispatchResourceEvent)(l->controller, name, 1, 0);
}

static PATCH_ARM int list_event(void *controller, void *event)
{
    struct list *l = lists;
    while (l && l->controller != controller)
        l = l->next;
    if (!l)
        return 0;
    typedef int (*Event)(void *, void *);
    Event stock = (Event)l->stock[ScreenController_event_method / 4];
    const char *name = event_name(event);
    if (!name)
        return stock(controller, event);
    struct osos_string copy = copied(name);
    stock(controller, event);
    /* As Apple drops the event of a controller that is no longer on top. */
    if (l->frame && l->frame->ctx.controller == rvx_top_controller()) {
        u32 slides = rvx_slide_begin(1);
        run(l, &copy);
        rvx_slide_end(slides);
    }
    osos_string_destroy(&copy);
    return 1;
}

static void retire(struct list *l)
{
    l->frame = NULL;
    l->retiring = GRACE_TICKS;
    if (rvx_media_list.controller == l->controller)
        rvx_media_list.controller = NULL;
}

static int tick(void)
{
    int waiting = 0;
    /* A closed frame is freed after this call. */
    if (prepared.frame && prepared.frame->ctx.controller != prepared.controller)
        prepared.frame = NULL;
    for (struct list **link = &lists; *link;) {
        struct list *l = *link;
        if (!l->retiring) {
            if (!l->frame->ctx.controller)
                retire(l);
        } else if (--l->retiring == 0) {
            *link = l->next;
            typedef void (*Destroy)(void *, u32);
            ((Destroy)l->stock[ScreenController_destroy_method / 4])(l->controller, 1);
            osos_import_free(l);
            continue;
        }
        waiting |= l->retiring;
        link = &l->next;
    }
    return waiting;
}

/* Returns to Apple's Playlists or the screen in its place, as after Save and Clear
 * there. 0 when none is below. */
static int back_to_playlists(void)
{
    typedef void (*PopUntil)(void *, u32, u32);
    for (void *c = rvx_top_controller(); c;
         c = RV_FIELD(c, ScreenController_below, void *)) {
        const struct frame *f = rvx_frame_of(c);
        if ((f ? f->stock_screen : rvx_screen_id(c)) !=
                RES_MediaLists_Playlists_Screen ||
            RV_FIELD(c, ScreenController_pass_through, uint8_t))
            continue;
        (*(PopUntil *)SITE_Navigator_PopUntilScreen_slot)(
            NATIVE_CALL(Navigator_Get)(), RES_MediaLists_Playlists_Screen, 0);
        return 1;
    }
    return 0;
}

/* 0 for no item, and for a song whose library gives it no id. */
static uint64_t dbid_of(struct osos_media_item *item)
{
    uint64_t dbid = osos_media_item_valid(item)
                        ? NATIVE_CALL(MediaItem_GetDbid)((struct MediaItem *)item)
                        : 0;
    NATIVE_CALL(MediaItem_Destroy)((struct MediaItem *)item);
    return dbid;
}

/* MediaListController_RemoveFlashedRow for a list without a view, which cannot flash
 * the row. As there, the song stops when it is the one that plays. */
static void remove_song(struct list *l, void *model, int32_t row)
{
    struct osos_media_item item;
    osos_media_item_init(&item);
    osos_song_model_get_item(model, row, &item);
    int valid = osos_media_item_valid(&item);
    uint64_t removed = dbid_of(&item);
    if (!valid)
        return;
    void *player = NATIVE_CALL(MediaPlayer_GetItemInterface)();
    typedef int (*Method)(void *);
    if (removed && !RV_METHOD(player, MediaPlayerItemInterface_is_stopped_method,
                              Method)(player)) {
        osos_media_item_init(&item);
        osos_player_current_item(osos_player_get(), &item);
        if (dbid_of(&item) == removed)
            RV_METHOD(player, MediaPlayerItemInterface_stop_method, Method)(player);
    }
    NATIVE_CALL(App_RemoveOnTheGoEntry)(*(void **)ADDR_App, (u32)row);
    NATIVE_CALL(MediaListController_InvalidateOnTheGoCounts)(l->controller);
    NATIVE_CALL(MediaListSelection_NotifyPlaylists)();
    /* Apple shows its page about an empty On-The-Go here, a layout of its list. */
    if (rows_songs(model) || !back_to_playlists())
        rvx_canvas_redraw(l->frame);
}

/* Add to On-The-Go, which is Remove from On-The-Go in that playlist. */
static void add_or_remove(struct list *l)
{
    int32_t row = rvx_media_list.row;
    void *model = NATIVE_CALL(LibraryModelRef_Get)((uint8_t *)l->controller +
                                                   MediaListController_model);
    if (l->playlist && rows_on_the_go(model)) {
        remove_song(l, model, row);
        return;
    }
    typedef void (*Add)(void *, int32_t);
    ((Add)l->stock[MediaListController_add_to_on_the_go_method / 4])(l->controller,
                                                                     row);
}

/* What the row `action` of the list's context menu does. */
static void choose(struct list *l, const struct osos_string *event, const char *action)
{
    /* Apple's handler reads the row from the list on screen. */
    if (cfw_string_equal(action, "HandleAddToOTG"))
        add_or_remove(l);
    else
        run(l, event);
}

/* A context menu row chosen over the canvas `f`. */
static int chosen(struct frame *f, void *event)
{
    static const char prefix[] = "contextualMenu.";
    struct list *l = lists;
    const char *name = l && l->frame == f ? event_name(event) : NULL;
    if (!name)
        return 0;
    const char *row = name;
    for (unsigned i = 0; prefix[i]; i++)
        if (*row++ != prefix[i])
            return 0;
    struct osos_string copy = copied(name);
    row = copy.data + sizeof prefix - 1;
    /* The canvas counts the notification; its layout binds nothing to it. */
    osos_controller_handle_event(f->ctx.controller, event);
    choose(l, &copy, row);
    osos_string_destroy(&copy);
    return 1;
}

/* Songs and episodes are media items, and so are the rows of a playlist. */
static int items(u32 list)
{
    return kinds[list].items || list == RV_MEDIA_LIST_PLAYLIST_CONTENTS;
}

static int model_get(const struct rv_media_selection *selection, uint32_t index,
                     struct MediaItem *out)
{
    if (!items(list_kind(selection)))
        return RV_UNSUPPORTED;
    int result = list_controller(selection) ? rows_ready(selection) : RV_OK;
    if (result != RV_OK)
        return result;
    void *model = NATIVE_CALL(LibraryModelRef_Get)((void *)selection->owner);
    if (!model || index > INT32_MAX)
        return RV_NOT_FOUND;
    osos_song_model_get_item(model, (int)index, (struct osos_media_item *)out);
    return NATIVE_CALL(MediaItem_IsValid)(out) ? RV_OK : RV_NOT_FOUND;
}

static int model_count(const struct rv_media_selection *selection, uint32_t *count)
{
    if (!items(list_kind(selection)))
        return RV_UNSUPPORTED;
    int result = list_controller(selection) ? rows_ready(selection) : RV_OK;
    if (result != RV_OK)
        return result;
    void *model = NATIVE_CALL(LibraryModelRef_Get)((void *)selection->owner);
    void *browser = model ? RV_FIELD(model, LibraryBrowser_browser, void *) : NULL;
    *count = browser ? NATIVE_CALL(MediaBrowser_CountSongs)(browser) : 0;
    return RV_OK;
}

int list_valid(const struct rv_media_selection *selection)
{
    return selection && selection->size >= sizeof *selection &&
           selection->get == model_get;
}

static void fill(u32 value, const void *model, struct rv_media_selection *out)
{
    *out = (struct rv_media_selection){.size = sizeof *out,
                                       .owner = model,
                                       .value = value,
                                       .count = model_count,
                                       .get = model_get};
}

static int replaced(u32 list, void *controller, struct rv_media_selection *out)
{
    uint8_t *model = (uint8_t *)controller + MediaListController_model;
    if (!*(void **)model)
        return 0;
    rows_opened(list, controller);
    fill(list | LIST_STOCK, model, out);
    return 1;
}

int rv_media_selection_model(rv_extension_handle self, enum rv_media_list list,
                             const void *model, struct rv_media_selection *out)
{
    if (!self || !model || !out || list == RV_MEDIA_LIST_NONE ||
        (u32)list >= sizeof kinds / sizeof kinds[0] || !kinds[list].layout)
        return RV_BAD_ARGUMENT;
    fill(list, model, out);
    return RV_OK;
}

/* The caller's canvas on top, in a callback other than its draw. */
static struct frame *canvas_of(rv_extension_handle self)
{
    struct frame *f = self && !rvx_drawing ? rvx_shown() : NULL;
    return f && rvx_drawer(f) == (Pkg *)self &&
                   f->screen->kind == RV_SCREEN_KIND_CANVAS && f->ctx.controller &&
                   !f->covered && f->ctx.controller == rvx_top_controller()
               ? f
               : NULL;
}

/* Apple's list of the selection, over the caller's canvas, for the row `index` of
 * rv_media_row. */
static int create(rv_extension_handle self, const struct rv_media_selection *selection,
                  uint32_t index, struct list **out)
{
    prepared.frame = NULL; /* its rows are those of the list before */
    if (!selection || selection->size < sizeof *selection)
        return RV_BAD_ARGUMENT;
    if (!list_valid(selection))
        return RV_UNSUPPORTED;
    u32 kind = list_kind(selection), layout = kinds[kind].layout;
    const void *ref = selection->owner;
    const uint8_t *own = list_controller(selection);
    int32_t row = (int32_t)index;
    struct frame *f = canvas_of(self);
    if (!f || row < 0)
        return RV_BAD_ARGUMENT;
    void *model = NATIVE_CALL(LibraryModelRef_Get)((void *)ref);
    if (!model)
        return RV_BAD_ARGUMENT;
    if (own) {
        if (rows_prepare(selection) != RV_OK || index >= rows_count(selection))
            return RV_BAD_ARGUMENT;
        row -= rows_leading(selection);
        layout = RV_FIELD(own, kinds[kind].definition + LAYOUT, u32);
    } else if (kinds[kind].items) {
        struct osos_media_item item;
        osos_media_item_init(&item);
        osos_song_model_get_item(model, row, &item);
        if (!NATIVE_CALL(MediaItem_IsValid)((struct MediaItem *)&item))
            return RV_BAD_ARGUMENT;
    }
    struct list *l = osos_import_alloc(sizeof *l);
    void *c = l ? osos_create_screen_controller(osos_controller_registry(),
                                                kinds[kind].screen, layout,
                                                Transition_ForegroundPush)
                : NULL;
    if (!c) {
        if (l)
            osos_import_free(l);
        return RV_NO_MEMORY;
    }
    NATIVE_CALL(LibraryModelRef_Assign)((uint8_t *)c + MediaListController_model,
                                        (void *)ref);
    if (own) {
        RV_FIELD(c, MediaListController_category, uint8_t) =
            RV_FIELD(own, MediaListController_category, uint8_t);
        RV_FIELD(c, MediaListController_list_option, uint8_t) =
            RV_FIELD(own, MediaListController_list_option, uint8_t);
        RV_FIELD(c, MediaListController_genius_row, uint8_t) =
            RV_FIELD(own, MediaListController_genius_row, uint8_t);
        if (kind == RV_MEDIA_LIST_PLAYLIST_CONTENTS)
            NATIVE_CALL(MediaListView_Init)
        ((uint8_t *)c + NestedPlaylistsController_list_view,
         RV_FIELD(own + NestedPlaylistsController_list_view, MediaListView_list,
                  struct MediaList *),
         0);
    }
    /* The list of a canvas below stays: a screen its menu opened holds it as
     * ctx->list. */
    for (struct list *old = lists; old; old = old->next)
        if (old->frame == f) {
            retire(old);
            rvx_retire_later();
        }
    l->controller = c;
    l->frame = f;
    l->retiring = 0;
    l->playlist = kind == RV_MEDIA_LIST_PLAYLIST_CONTENTS;
    l->stock = *(const uintptr_t **)c;
    for (unsigned i = 0; i < PREFIX + METHODS; i++)
        l->methods[i] = (l->stock - PREFIX)[i];
    l->methods[PREFIX + ScreenController_event_method / 4] = (uintptr_t)list_event;
    *(uintptr_t **)c = l->methods + PREFIX;
    l->next = lists;
    lists = l;
    rvx_load_events(c, kinds[kind].definition, layout);
    rvx_media_list.controller = c;
    rvx_media_list.frame = f;
    rvx_media_list.row = row;
    *out = l;
    return RV_OK;
}

/* SelectionModel_GetCurrentIndex answers with the row once: the menu's builder
 * asks first, and what it opens then gets the selection's own row. */
static uintptr_t *index_slot, index_method;
static int32_t index_given;

static void restore_index(void)
{
    if (index_slot)
        *index_slot = index_method;
    index_slot = NULL;
}

static PATCH_ARM int32_t given_index(void *selection)
{
    (void)selection;
    restore_index();
    return index_given;
}

static void give_index(int32_t index)
{
    index_given = index;
    index_slot = RV_FIELD(NATIVE_CALL(UI_GetSelectionModel)(), 0, uintptr_t *) +
                 SelectionModel_current_index_method / 4;
    index_method = *index_slot;
    *index_slot = (uintptr_t)given_index;
}

typedef int (*RowMethod)(void *, int32_t, int);

/* Runs Apple's builder of the row's context menu, which adds the rows of
 * extensions and pushes the menu through the controller's push method. */
static void build(struct list *l, u32 kind, uint32_t index)
{
    if (kinds[kind].selection)
        give_index((int32_t)index);
    rvx_media_list.opening = 1;
    ((RowMethod)l->stock[MediaListController_show_context_menu_method / 4])(
        l->controller, rvx_media_list.row, 0);
    rvx_media_list.opening = 0;
    restore_index();
}

int rv_media_menu_open(rv_extension_handle self,
                       const struct rv_media_selection *selection, uint32_t index,
                       const char *title)
{
    struct list *l;
    int result = create(self, selection, index, &l);
    if (result != RV_OK)
        return result;
    /* The title bar shows the title of the list that opened last, which this
     * one never did. */
    u32 text[NativeString_bytes / 4];
    struct NativeString *string = (struct NativeString *)text;
    NATIVE_CALL(NativeString_InitUtf8)(string, title ? title : "");
    NATIVE_CALL(MediaListSelection_SetTitle)(
        NATIVE_CALL(MediaListSelection_GetInstance)(), string);
    NATIVE_CALL(NativeString_Destroy)(string);
    u32 slides = rvx_slide_begin(1);
    build(l, list_kind(selection), index);
    rvx_slide_end(slides);
    /* Apple's method answers 1 also when it opened nothing. */
    return l->frame->covered ? RV_OK : RV_NOT_FOUND;
}

/* In place of the push of a controller: keeps the rows of the menu, which stays
 * closed. */
static PATCH_ARM void keep_rows(void *controller, void *menu)
{
    (void)controller;
    const uint8_t *const *items =
        (const uint8_t *const *)((const uint8_t *)NATIVE_CALL(ContextMenuModel_Get)() +
                                 ContextMenuModel_items);
    for (const uint8_t *r = items[0]; r != items[1] && prepared.count < MENU_ROWS;
         r += ContextMenuItem_bytes) {
        const char *action = RV_FIELD(r, ContextMenuItem_action, const char *);
        /* Genius answers with pages of Apple's Now Playing. */
        if (cfw_string_equal(action, "HandleCancel") ||
            (prepared.playing && cfw_string_equal(action, "HandleStartGenius")))
            continue;
        prepared.rows[prepared.count].item = RV_FIELD(r, ContextMenuItem_item, u32);
        prepared.rows[prepared.count++].action = action;
    }
    typedef void (*Destroy)(void *, u32);
    if (menu)
        ((Destroy)osos_method(menu, ScreenController_destroy_method))(menu, 1);
}

/* Apple's builder aborts without Genius, and offers its rows for a player that has
 * no item. */
static int item_plays(void)
{
    void *player = NATIVE_CALL(MediaPlayer_GetItemInterface)();
    typedef int (*Method)(void *);
    if (!osos_genius_get() ||
        RV_METHOD(player, MediaPlayerItemInterface_is_stopped_method, Method)(player))
        return 0;
    struct osos_media_item item;
    osos_media_item_init(&item);
    osos_player_current_item(osos_player_get(), &item);
    int valid = osos_media_item_valid(&item);
    NATIVE_CALL(MediaItem_Destroy)((struct MediaItem *)&item);
    return valid;
}

/* The builder uses its controller for the push alone. */
static void build_playing(void)
{
    uintptr_t methods[ScreenController_push_method / 4 + 1] = {0};
    const uintptr_t *controller = methods;
    methods[ScreenController_push_method / 4] = (uintptr_t)keep_rows;
    /* (controller, argument) */
    ((int (*)(void *, u32))ADDR_NowPlaying_BuildAndShowContextualMenu)(&controller, 0);
}

int rv_media_menu_prepare(rv_extension_handle self,
                          const struct rv_media_selection *selection, uint32_t index)
{
    struct frame *f = canvas_of(self);
    if (!f || !selection != (index == RV_MEDIA_MENU_PLAYING))
        return RV_BAD_ARGUMENT;
    prepared.frame = NULL;
    prepared.count = 0;
    prepared.playing = !selection;
    if (!selection) {
        if (!item_plays())
            return RV_NOT_FOUND;
        build_playing();
    } else {
        struct list *l;
        int result = create(self, selection, index, &l);
        if (result != RV_OK)
            return result;
        uintptr_t *push = l->methods + PREFIX + ScreenController_push_method / 4;
        *push = (uintptr_t)keep_rows;
        build(l, list_kind(selection), index);
        *push = l->stock[ScreenController_push_method / 4];
    }
    if (!prepared.count)
        return RV_NOT_FOUND;
    prepared.frame = f;
    prepared.controller = f->ctx.controller;
    return RV_OK;
}

static const struct installed *entry_of(const char *action)
{
    const struct installed *i = rvx_installed;
    while (i && !cfw_string_equal(i->action, action))
        i = i->next;
    return i;
}

int rv_media_menu_row(rv_extension_handle self, uint32_t index, struct rv_menu_row *out)
{
    if (!self || !out || out->size < sizeof *out)
        return RV_BAD_ARGUMENT;
    u32 size = out->size;
    *out =
        (struct rv_menu_row){.size = size, .label = "", .value = "", .extension = ""};
    /* A canvas that slides out draws while another one shows. */
    const struct frame *f = rvx_drawing ? rvx_drawing : rvx_shown();
    if (!f || f != prepared.frame || rvx_drawer(f) != (Pkg *)self ||
        index >= prepared.count)
        return RV_NOT_FOUND;
    const struct installed *i = entry_of(prepared.rows[index].action);
    const char *label = (const char *)osos_ui_string(prepared.rows[index].item);
    if (label)
        out->label = label;
    out->kind = RV_ROW_KIND_STOCK;
    if (i) {
        out->extension = i->pkg ? i->pkg->id : "reprise";
        out->id = i->entry->row.id;
        out->kind = i->entry->row.kind;
        out->opens = out->kind == RV_ROW_KIND_PUSH;
    }
    return RV_OK;
}

int rv_media_menu_row_select(rv_extension_handle self, uint32_t index)
{
    struct frame *f = canvas_of(self);
    if (!f)
        return RV_BAD_ARGUMENT;
    struct list *l = prepared.playing ? NULL : lists;
    if (prepared.frame != f || prepared.controller != f->ctx.controller ||
        index >= prepared.count || (!prepared.playing && (!l || l->frame != f)))
        return RV_NOT_FOUND;
    const char *action = prepared.rows[index].action;
    prepared.frame = NULL; /* a menu closes as its row is chosen */
    u32 slides = rvx_slide_begin(1);
    if (l) {
        char name[48];
        core_put_text(core_put_text(name, name + sizeof name, "contextualMenu."),
                      name + sizeof name, action);
        struct osos_string event = copied(name);
        choose(l, &event, action);
        osos_string_destroy(&event);
    } else if (!rvx_menu_action(f->ctx.controller, action, 0, 1)) {
        NATIVE_CALL(MusicNowPlaying_DispatchAction)(f->ctx.controller, (char *)action,
                                                    0);
    }
    rvx_slide_end(slides);
    return RV_OK;
}

static void dispatch(struct list *l, const char *action)
{
    NATIVE_CALL(NestedPlaylists_DispatchAction)(l->controller, action, 0);
}

/* Apple asks on another layout of its list, which a canvas does not have. */
static const char *clear_question(const struct context *ctx)
{
    (void)ctx;
    return rows_action_title(ROWS_CLEAR);
}

static int clear_chosen(const struct context *ctx, u32 index)
{
    (void)ctx;
    struct list *l = lists;
    while (l && l->controller != rvx_media_list.controller)
        l = l->next;
    if (index || !l)
        return 1;
    /* Apple's handler reads the button here: 1 is Cancel. */
    give_index(0);
    dispatch(l, "HandleClearOTGPlaylist");
    restore_index();
    return !back_to_playlists();
}

static const uint16_t clear_buttons[] = {CORE_TEXT(clear), CORE_TEXT(cancel)};
static const struct screen clear_dialog = {
    .id = "core.clear",
    .title_text = clear_question,
    .kind = RV_SCREEN_KIND_DIALOG,
    .dialog = {.message_text = clear_question,
               .buttons = clear_buttons,
               .count = 2,
               .initial = 1,
               .chosen = clear_chosen},
};

/* The items of these rows bind the same. */
static int act(struct list *l, enum rows_action action)
{
    if (action == ROWS_CLEAR)
        return rvx_open_core(&clear_dialog, NULL, l->frame->ctx.controller, 0);
    dispatch(l, "HandleSaveOTGPlaylist");
    back_to_playlists();
    return RV_OK;
}

int rv_media_row_select(rv_extension_handle self,
                        const struct rv_media_selection *selection, uint32_t index)
{
    struct list *l;
    int result = create(self, selection, index, &l);
    if (result != RV_OK)
        return result;
    enum rows_action action =
        list_controller(selection) ? rows_action(selection, index) : ROWS_ACTION_NONE;
    if (action)
        return act(l, action);
    /* What a group opens starts at its first row, not at the row that list saved. */
    static const u32 next[] = {
        RES_MediaLists_Songs_Screen, RES_MediaLists_Albums_Screen,
        RES_MediaLists_Artists_Screen, RES_MediaLists_NestedPlaylists_Screen};
    if (!kinds[list_kind(selection)].items)
        for (unsigned i = 0; i < sizeof next / sizeof *next; i++)
            NATIVE_CALL(UI_SetScreenState)(NATIVE_CALL(UI_GetLayoutManager)(), next[i],
                                           0, 0, 0, 0);
    if (list_kind(selection) == RV_MEDIA_LIST_GENRES) {
        /* This list's method selects the genre and opens nothing: the row's own
         * event pushes the artists. Its handler asks for the index and maps it. */
        struct osos_string chosen_row = copied("list.chosen");
        u32 slides = rvx_slide_begin(1);
        give_index((int32_t)index);
        run(l, &chosen_row);
        restore_index();
        rvx_slide_end(slides);
        osos_string_destroy(&chosen_row);
        return RV_OK;
    }
    ((RowMethod)l->stock[MediaListController_select_row_method / 4])(
        l->controller, rvx_media_list.row, 1);
    return RV_OK;
}

static int holds(const void *controller)
{
    const struct list *l = lists;
    while (l && !(l->frame && l->controller == controller))
        l = l->next;
    return l != NULL;
}

static const struct rvx_media_list_calls calls = {chosen, tick, replaced, holds};

const struct rvx_library rvx_library __attribute__((used, section(".rvx.overlay"))) = {
    RVX_LIBRARY_MAGIC, rvx_library_exports, NULL, NULL, &calls};
