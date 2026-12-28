/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's rows from outside Apple's menus: their texts, and what choosing one
 * does (rv_stock_screen_open).
 *
 * A row's `chosen` event is bound in the tables of its screen. The Main menu is
 * open below every screen and holds the rows of Music, Extras and Videos too. A
 * Settings controller that never shows stands in for the Settings menu. */

#include "page.h"

enum { PREFIX = 3, METHODS = 0x200 / 4, NAME_BYTES = 72 };

static int run(void *controller, const char *name, u32 context)
{
    struct osos_string string;
    osos_string_init_text(&string, name);
    int handled =
        NATIVE_CALL(Controller_DispatchResourceEvent)(controller, &string, context, 0);
    osos_string_destroy(&string);
    return handled;
}

static uint8_t emitted; /* the row's handler asked for its screen */

/* A handler answers with a second event, `controller.<name>`. Apple queues it
 * and drops it when another screen is on top, so it runs here at once. */
static PATCH_ARM int emit(void *controller, const char *const *name)
{
    static const char prefix[] = "controller.";
    char event[NAME_BYTES];
    u32 n = 0;
    for (; prefix[n]; n++)
        event[n] = prefix[n];
    for (const char *c = *name; *c && n < sizeof event - 1; c++)
        event[n++] = *c;
    event[n] = 0;
    emitted = 1;
    run(controller, event, 1);
    return 1;
}

/* The pushed screen keeps a pointer to a field of the controller that pushes
 * it. The stand-in for Settings ends right after, so the top screen pushes. */
static PATCH_ARM void push_from_top(void *controller, void *screen)
{
    (void)controller;
    osos_controller_push(rvx_top_controller(), screen);
}

static int choose(void *controller, u32 item, int stand_in)
{
    char name[NAME_BYTES];
    core_row_event_name(name, sizeof name, item, ".chosen");
    const uintptr_t *stock = *(const uintptr_t **)controller;
    uintptr_t *methods = osos_import_alloc((PREFIX + METHODS) * sizeof *methods);
    if (!methods)
        return RV_NO_MEMORY;
    for (u32 i = 0; i < PREFIX + METHODS; i++)
        methods[i] = (stock - PREFIX)[i];
    methods[PREFIX + ScreenController_emit_event_method / 4] = (uintptr_t)emit;
    if (stand_in)
        methods[PREFIX + ScreenController_push_method / 4] = (uintptr_t)push_from_top;
    *(const uintptr_t **)controller = methods + PREFIX;
    int handled = run(controller, name, 0);
    *(const uintptr_t **)controller = stock;
    osos_import_free(methods);
    return handled ? RV_OK : RV_NOT_FOUND;
}

/* Stopwatch's row opens a controller without a screen, which pushes the
 * Stopwatch menu hidden and then the stopwatch. The last push slides. */
static PATCH_ARM void push_sliding(void *controller, void *screen)
{
    uint16_t *saved = rvx_saved_transition();
    if (*saved == Transition_Standard)
        *saved = Transition_ScreenPush;
    ((void (*)(void *, void *))(
        (const uintptr_t *)
            ADDR_ResourceScreenController_vtable)[ScreenController_push_method / 4])(
        controller, screen);
}

void *page_main_menu(void)
{
    void *menu = rvx_top_controller();
    while (menu && rvx_screen_id(menu) != RES_MainMenus_Main_Screen)
        menu = RV_FIELD(menu, ScreenController_below, void *);
    return menu;
}

/* Apple's handlers of these rows do nothing in a library without such items. */
static int needs_items(u32 item)
{
    static const u32 items[] = {
        RES_MainMenu_CoverFlow_Item,    RES_MainMenu_Artists_Item,
        RES_MainMenu_Songs_Item,        RES_MainMenu_Albums_Item,
        RES_MainMenu_Genres_Item,       RES_MainMenu_Composers_Item,
        RES_MainMenu_Compilations_Item, RES_MainMenu_Audiobooks_Item,
        RES_MainMenu_Podcasts_Item,     RES_MainMenu_Movies_Item,
        RES_MainMenu_TVShows_Item,      RES_MainMenu_Rentals_Item,
        RES_MainMenu_MusicVideos_Item,
    };
    for (u32 i = 0; i < sizeof items / sizeof *items; i++)
        if (items[i] == item)
            return 1;
    return 0;
}

static int choose_main(u32 item, int slides)
{
    void *menu = page_main_menu();
    if (!menu)
        return RV_NOT_FOUND;
    NATIVE_CALL(MainMediaMenu_InvalidateLibraryBrowserCache)(menu);
    uintptr_t *push = (uintptr_t *)ADDR_SportTimerChosenDispatcher_vtable +
                      ScreenController_push_method / 4;
    uintptr_t stock = *push;
    if (slides)
        *push = (uintptr_t)push_sliding;
    emitted = 0;
    int result = choose(menu, item, 0);
    *push = stock;
    return result == RV_OK && needs_items(item) && !emitted ? RV_NOT_FOUND : result;
}

static int choose_setting(u32 item)
{
    u32 layout = core_lists_stock_layout(item);
    void *menu = layout ? osos_create_screen_controller(osos_controller_registry(),
                                                        RES_SettingsMenu_Main_Screen,
                                                        layout, Transition_Standard)
                        : NULL;
    if (!menu)
        return layout ? RV_NO_MEMORY : RV_NOT_FOUND;
    rvx_load_events(menu, SettingsMenuListScreenController_screen_definition, layout);
    int result = choose(menu, item, 1);
    ((void (*)(void *, u32))osos_method(menu, ScreenController_destroy_method))(menu,
                                                                                1);
    return result;
}

/* The rows of Music, Extras and Videos do what their copies in the Main menu do. */
static const u32 copies[][2] = {
    {RES_MusicMenu_CoverFlow_Item, RES_MainMenu_CoverFlow_Item},
    {RES_MusicMenu_GeniusMixes_Item, RES_MainMenu_GeniusMixes_Item},
    {RES_MusicMenu_Playlists_Item, RES_MainMenu_Playlists_Item},
    {RES_MusicMenu_Artists_Item, RES_MainMenu_Artists_Item},
    {RES_MusicMenu_Albums_Item, RES_MainMenu_Albums_Item},
    {RES_MusicMenu_Compilations_Item, RES_MainMenu_Compilations_Item},
    {RES_MusicMenu_Songs_Item, RES_MainMenu_Songs_Item},
    {RES_MusicMenu_Radio_Item, RES_MainMenu_Radio_Item},
    {RES_MusicMenu_Genres_Item, RES_MainMenu_Genres_Item},
    {RES_MusicMenu_Composers_Item, RES_MainMenu_Composers_Item},
    {RES_MusicMenu_Audiobooks_Item, RES_MainMenu_Audiobooks_Item},
    {RES_MusicMenu_Search_Item, RES_MainMenu_Search_Item},
    {RES_ExtrasMenu_Clocks_Item, RES_MainMenu_Clocks_Item},
    {RES_ExtrasMenu_Calendars_Item, RES_MainMenu_Calendars_Item},
    {RES_ExtrasMenu_Contacts_Item, RES_MainMenu_Contacts_Item},
    {RES_ExtrasMenu_Alarms_Item, RES_MainMenu_Alarms_Item},
    {RES_ExtrasMenu_Games_Item, RES_MainMenu_Games_Item},
    {RES_ExtrasMenu_Notes_Item, RES_MainMenu_Notes_Item},
    {RES_ExtrasMenu_ScreenLock_Item, RES_MainMenu_ScreenLock_Item},
    {RES_ExtrasMenu_Stopwatch_Item, RES_MainMenu_Stopwatch_Item},
    {RES_VideosMenu_Movies_Item, RES_MainMenu_Movies_Item},
    {RES_VideosMenu_Rentals_Item, RES_MainMenu_Rentals_Item},
    {RES_VideosMenu_TVShows_Item, RES_MainMenu_TVShows_Item},
    {RES_VideosMenu_MusicVideos_Item, RES_MainMenu_MusicVideos_Item},
    {RES_VideosMenu_VideoPlaylists_Item, RES_MainMenu_VideoPlaylists_Item},
};

/* Rows without a copy there. Apple's menus push these screens by name. */
static const struct pushed {
    u32 item, screen, layout;
} pushes[] = {
    {RES_VideosMenu_Settings_Item, RES_Video_Settings_Screen,
     RES_Video_Settings_Screen_Default},
    {RES_PhotosMenu_Settings_Item, RES_PhotosSettings_Screen, RES_Photos_SettingsMenu},
};

static const struct pushed *pushed_by(u32 item)
{
    for (unsigned i = 0; i < sizeof pushes / sizeof pushes[0]; i++)
        if (pushes[i].item == item)
            return &pushes[i];
    return NULL;
}

static u32 main_copy(u32 item)
{
    for (unsigned i = 0; i < sizeof copies / sizeof copies[0]; i++)
        if (copies[i][0] == item)
            return copies[i][1];
    return item;
}

static int choose_pushed(const struct pushed *p)
{
    void *screen = osos_create_screen_controller(osos_controller_registry(), p->screen,
                                                 p->layout, Transition_Standard);
    if (!screen)
        return RV_NO_MEMORY;
    osos_controller_push(rvx_top_controller(), screen);
    return RV_OK;
}

/* Apple's test for its Now Playing row. */
static int player_stopped(void)
{
    void *player = NATIVE_CALL(MediaPlayer_GetItemInterface)();
    typedef int (*Method)(void *);
    return RV_METHOD(player, MediaPlayerItemInterface_is_stopped_method,
                     Method)(player);
}

int page_choose_stock(u32 item)
{
    static uint8_t opening; /* `covered` runs inside the push */
    if (rvx_drawing || opening || pages_busy() || !rvx_top_controller() || rvx_locked())
        return RV_CONFLICT;
    const struct pushed *pushed = pushed_by(item);
    item = main_copy(item);
    /* Now Playing opens without a song too, which Apple's menu never does. */
    if (item == RES_MainMenu_NowPlaying_Item && player_stopped())
        return RV_NOT_FOUND;
    rvx_leave_game();
    int setting = core_lists_settings_row(item) != NULL;
    struct frame *f = rvx_shown();
    void *top = rvx_top_controller();
    if (f && f->ctx.controller != top)
        f = NULL;
    rvx_guard_pops();
    if (setting)
        rvx_guard_previews();
    if (f)
        f->stock_above = setting ? STOCK_SETTING : STOCK_MAIN;
    /* The first screen of Screen Lock opens the second as it shows, and only one
     * of the two can slide. */
    uint16_t *saved = rvx_saved_transition();
    int instant = !*saved && item == RES_MainMenu_ScreenLock_Item;
    if (instant)
        *saved = Transition_Instant;
    u32 slides = f && f->screen->kind == RV_SCREEN_KIND_CANVAS ? rvx_slide_begin(1) : 0;
    opening = 1;
    int result = setting  ? choose_setting(item)
                 : pushed ? choose_pushed(pushed)
                          : choose_main(item, slides != 0);
    opening = 0;
    rvx_slide_end(slides);
    if (f && rvx_top_controller() == top)
        f->stock_above = 0;
    if (instant && *saved == Transition_Instant)
        *saved = Transition_Standard;
    if (setting)
        rows_changed(); /* a row with a value stepped its setting */
    return result;
}

int rv_stock_screen_open(rv_extension_handle self, uint32_t item)
{
    return self ? page_choose_stock(item) : RV_BAD_ARGUMENT;
}

const char *page_stock_text(u32 item, u32 destination)
{
    return page_row_text(core_lists_settings_row(item), destination);
}

const char *page_row_text(const uint8_t *row, u32 destination)
{
    u32 bytes;
    const void *sources =
        row ? osos_resource_get(rvx_bank, Resource_SORC,
                                RV_FIELD(row, MenuRow_title, u32), &bytes)
            : NULL;
    const uint8_t *source =
        sources ? core_block_with_word(sources, SourceBinding_destination, destination,
                                       &bytes)
                : NULL;
    void *service = source ? NATIVE_CALL(UI_FindServiceById)(
                                 RV_FIELD(source, SourceBinding_service, u32))
                           : NULL;
    return service ? NATIVE_CALL(ResourceService_GetString)(
                         service, RV_FIELD(source, SourceBinding_property, u32))
                   : NULL;
}
