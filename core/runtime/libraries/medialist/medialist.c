/* SPDX-License-Identifier: GPL-3.0-only */

/* Rows of Apple's media lists for a canvas (rv_media_menu_open and
 * rv_media_row_select). A call creates the controller of Apple's list for the
 * canvas's model and never pushes it.
 * Its own methods then open the row's context menu or do what Select does.
 *
 * Apple drops a controller's named events unless the controller is on top.
 * Here the canvas is, so the list's event method runs them itself, and the
 * canvas hands on the rows chosen in the context menu. */

#include "runtime/ui/pages.h"
#include "runtime/ui/screens.h"
#include "osos.h"
#include "resident/patch.h"
#include "resident/cfw.h"
#include "osos-2.0.5.h"
#include "rv_api.h"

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
    uintptr_t methods[PREFIX + METHODS];
};
static struct list *lists; /* the last call's is the first */

/* The screen and the layout Apple's own menus open each list on, and where its
 * controller keeps the definition. `items`: the rows are media items.
 * `selection`: the builder of the context menu reads the row from the
 * selection instead of its argument. */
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
    u32 allocator = 0, length = 0;
    while (name[length])
        length++;
    osos_string_init_bytes(&copy, name, length, &allocator);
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
    /* Apple's handler reads the row from the list on screen. */
    if (cfw_string_equal(row, "HandleAddToOTG"))
        ((void (*)(void *,
                   int32_t))l->stock[MediaListController_add_to_on_the_go_method / 4])(
            l->controller, rvx_media_list.row);
    else
        run(l, &copy);
    osos_string_destroy(&copy);
    return 1;
}

static int model_get(const struct rv_media_selection *selection, uint32_t index,
                     struct MediaItem *out)
{
    void *model = NATIVE_CALL(LibraryModelRef_Get)((void *)selection->owner);
    if (selection->value == RV_MEDIA_LIST_ALBUMS)
        return RV_UNSUPPORTED;
    if (!model || index > INT32_MAX)
        return RV_NOT_FOUND;
    osos_song_model_get_item(model, (int)index, (struct osos_media_item *)out);
    return NATIVE_CALL(MediaItem_IsValid)(out) ? RV_OK : RV_NOT_FOUND;
}

static int model_count(const struct rv_media_selection *selection, uint32_t *count)
{
    void *model = NATIVE_CALL(LibraryModelRef_Get)((void *)selection->owner);
    if (selection->value == RV_MEDIA_LIST_ALBUMS)
        return RV_UNSUPPORTED;
    void *browser = model ? RV_FIELD(model, LibraryBrowser_browser, void *) : NULL;
    *count = browser ? NATIVE_CALL(MediaBrowser_CountSongs)(browser) : 0;
    return RV_OK;
}

static void select(u32 list, const void *model, struct rv_media_selection *out)
{
    *out = (struct rv_media_selection){.size = sizeof *out,
                                       .owner = model,
                                       .value = list,
                                       .count = model_count,
                                       .get = model_get};
}

int rv_media_selection_model(rv_extension_handle self, enum rv_media_list list,
                             const void *model, struct rv_media_selection *out)
{
    if (!self || !model || !out || list == RV_MEDIA_LIST_NONE ||
        (u32)list >= sizeof kinds / sizeof kinds[0])
        return RV_BAD_ARGUMENT;
    select(list, model, out);
    return RV_OK;
}

/* Apple's list of the selection, over the caller's canvas. */
static int create(rv_extension_handle self, const struct rv_media_selection *selection,
                  uint32_t index, struct list **out)
{
    if (!selection || selection->size < sizeof *selection)
        return RV_BAD_ARGUMENT;
    if (selection->get != model_get)
        return RV_UNSUPPORTED;
    u32 kind = selection->value;
    const void *ref = selection->owner;
    int32_t row = (int32_t)index;
    struct frame *f = rvx_shown();
    if (!f || rvx_drawer(f) != (Pkg *)self ||
        f->screen->kind != RV_SCREEN_KIND_CANVAS || !f->ctx.controller || f->covered ||
        f->ctx.controller != rvx_top_controller() || row < 0)
        return RV_BAD_ARGUMENT;
    void *model = NATIVE_CALL(LibraryModelRef_Get)((void *)ref);
    if (!model)
        return RV_BAD_ARGUMENT;
    if (kinds[kind].items) {
        struct osos_media_item item;
        osos_media_item_init(&item);
        osos_song_model_get_item(model, row, &item);
        if (!NATIVE_CALL(MediaItem_IsValid)((struct MediaItem *)&item))
            return RV_BAD_ARGUMENT;
    }
    struct list *l = osos_import_alloc(sizeof *l);
    void *c = l ? osos_create_screen_controller(osos_controller_registry(),
                                                kinds[kind].screen, kinds[kind].layout,
                                                Transition_ForegroundPush)
                : NULL;
    if (!c) {
        if (l)
            osos_import_free(l);
        return RV_NO_MEMORY;
    }
    NATIVE_CALL(LibraryModelRef_Assign)((uint8_t *)c + MediaListController_model,
                                        (void *)ref);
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
    l->stock = *(const uintptr_t **)c;
    for (unsigned i = 0; i < PREFIX + METHODS; i++)
        l->methods[i] = (l->stock - PREFIX)[i];
    l->methods[PREFIX + ScreenController_event_method / 4] = (uintptr_t)list_event;
    *(uintptr_t **)c = l->methods + PREFIX;
    l->next = lists;
    lists = l;
    /* The events of a layout otherwise load as its screen opens. */
    void *prepared = NATIVE_CALL(ScreenDefinition_GetOrInsertLayout)(
        (uint8_t *)c + kinds[kind].definition, kinds[kind].layout);
    if (prepared) {
        void *events = ((void *(*)(void *))ADDR_UI_GetLayoutEventTable)(prepared);
        NATIVE_CALL(Controller_AssignEventMap)(c, events);
        NATIVE_CALL(UI_ClearLayoutEventTables)(prepared);
    }
    rvx_media_list.controller = c;
    rvx_media_list.frame = f;
    rvx_media_list.row = row;
    *out = l;
    return RV_OK;
}

/* SelectionModel_GetCurrentIndex answers with the row once: the menu's builder
 * asks first, and what it opens then gets the selection's own row. */
static uintptr_t *index_slot, index_method;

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
    return rvx_media_list.row;
}

typedef int (*RowMethod)(void *, int32_t, int);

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
    if (kinds[selection->value].selection) {
        index_slot = RV_FIELD(NATIVE_CALL(UI_GetSelectionModel)(), 0, uintptr_t *) +
                     SelectionModel_current_index_method / 4;
        index_method = *index_slot;
        *index_slot = (uintptr_t)given_index;
    }
    rvx_media_list.opening = 1;
    u32 slides = rvx_slide_begin(1);
    ((RowMethod)l->stock[MediaListController_show_context_menu_method / 4])(
        l->controller, rvx_media_list.row, 0);
    rvx_slide_end(slides);
    rvx_media_list.opening = 0;
    restore_index();
    /* Apple's method answers 1 also when it opened nothing. */
    return l->frame->covered ? RV_OK : RV_NOT_FOUND;
}

int rv_media_row_select(rv_extension_handle self,
                        const struct rv_media_selection *selection, uint32_t index)
{
    struct list *l;
    int result = create(self, selection, index, &l);
    if (result != RV_OK)
        return result;
    /* An album's songs open at their first row, not at the row Songs saved. */
    if (selection->value == RV_MEDIA_LIST_ALBUMS)
        NATIVE_CALL(UI_SetScreenState)(NATIVE_CALL(UI_GetLayoutManager)(),
                                       RES_MediaLists_Songs_Screen, 0, 0, 0, 0);
    ((RowMethod)l->stock[MediaListController_select_row_method / 4])(
        l->controller, rvx_media_list.row, 1);
    return RV_OK;
}

static int idle(void)
{
    return !lists;
}

static const struct rvx_media_list_calls calls = {chosen, tick, select};

const struct rvx_library rvx_library __attribute__((used, section(".rvx.overlay"))) = {
    RVX_LIBRARY_MAGIC, rvx_library_exports, NULL, idle, &calls};
