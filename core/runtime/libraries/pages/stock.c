/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's rows from outside Apple's menus: their texts, and what choosing one
 * does (rv_stock_screen_open).
 *
 * A row's `chosen` event is bound in the tables of its screen. The Main menu is
 * open below every screen and holds the rows of Music, Extras and Videos too. A
 * Settings controller that never shows stands in for the Settings menu. */

#include "page.h"
#include "rv_calendar.h"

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

static void run_waiting(void *controller);

static uint8_t emitted; /* the row's handler asked for a screen with items */
static char *waiting;   /* the event it asked with, while a controller runs */

/* Such as EmptyiTunesUSelected, which opens nothing. */
static int says_empty(const char *name)
{
    static const char empty[] = "Empty";
    for (u32 i = 0; empty[i]; i++)
        if (name[i] != empty[i])
            return 0;
    return 1;
}

/* A handler answers with a second event, `controller.<name>`. Apple queues it and
 * drops it when another screen is on top, so it runs here once the handler is done. */
static PATCH_ARM int emit(void *controller, const char *const *name)
{
    static const char prefix[] = "controller.";
    u32 n = 0;
    if (*waiting)
        run_waiting(controller);
    for (; prefix[n]; n++)
        waiting[n] = prefix[n];
    rvx_copy_text(waiting + n, NAME_BYTES - n, *name);
    emitted = !says_empty(*name);
    return 1;
}

/* The pushed screen keeps a pointer to a field of the controller that pushes
 * it. The stand-in for Settings ends right after, so the top screen pushes. */
static PATCH_ARM void push_from_top(void *controller, void *screen)
{
    (void)controller;
    osos_controller_push(rvx_top_controller(), screen);
}

/* A controller behind a page has nothing on screen to change, and the page closes
 * for it. */
struct page_wishes page_asked;

static PATCH_ARM void switch_layout(void *controller, u32 layout)
{
    (void)controller;
    page_asked.layout = layout;
}

static PATCH_ARM int pop_self(void *controller, u32 flags)
{
    (void)controller;
    (void)flags;
    page_asked.close = 1;
    return 1;
}

static void run_waiting(void *controller)
{
    char event[NAME_BYTES];
    rvx_copy_text(event, sizeof event, waiting);
    *waiting = 0;
    run(controller, event, 1);
}

static int release_select(void *controller)
{
    static const uintptr_t methods[Event_build_name_method / 4 + 1] = {
        [Event_build_name_method / 4] = ADDR_InputEvent_BuildName};
    u32 event[8] = {(u32)(uintptr_t)methods};
    event[InputEvent_kind / 4] = InputEvent_ButtonUp;
    event[InputEvent_key / 4] = UIKey_Center << 16;
    return RV_METHOD(controller, ScreenController_event_method,
                     int (*)(void *, void *))(controller, event);
}

static int choose(void *controller, u32 item, int stand_in)
{
    char name[NAME_BYTES];
    core_row_event_name(name, sizeof name, item, ".chosen");
    return page_run_event(controller, name, stand_in);
}

int page_run_as(void *controller, int stand_in, int (*job)(void *, const void *),
                const void *argument)
{
    const uintptr_t *stock = *(const uintptr_t **)controller;
    uintptr_t methods[PREFIX + METHODS];
    for (u32 i = 0; i < PREFIX + METHODS; i++)
        methods[i] = (stock - PREFIX)[i];
    methods[PREFIX + ScreenController_emit_event_method / 4] = (uintptr_t)emit;
    if (stand_in) {
        methods[PREFIX + ScreenController_push_method / 4] = (uintptr_t)push_from_top;
        methods[PREFIX + ScreenController_switch_layout_method / 4] =
            (uintptr_t)switch_layout;
        methods[PREFIX + ScreenController_pop_self_method / 4] = (uintptr_t)pop_self;
    }
    char own[NAME_BYTES] = "", *outer = waiting;
    waiting = own;
    *(const uintptr_t **)controller = methods + PREFIX;
    int handled = job(controller, argument);
    while (*own)
        run_waiting(controller);
    *(const uintptr_t **)controller = stock;
    waiting = outer;
    return handled ? RV_OK : RV_NOT_FOUND;
}

static int run_event(void *controller, const void *name)
{
    return name ? run(controller, name, 0) : release_select(controller);
}

int page_run_event(void *controller, const char *name, int stand_in)
{
    return page_run_as(controller, stand_in, run_event, name);
}

int page_event_bound(void *controller, const char *name)
{
    struct osos_string string;
    osos_string_init_text(&string, name);
    const void *b = NATIVE_CALL(Controller_FindEventBinding)(controller, &string);
    osos_string_destroy(&string);
    if (!b)
        return 0;
    const char *handler = RV_FIELD(b, UIEventBinding_handler, const char *);
    /* Without a handler the actions are the usual ones, such as going back. A binding
     * with neither keeps the button from doing anything. */
    return (handler && *handler) || RV_FIELD(b, UIEventBinding_actions, u32) ==
                                        RV_FIELD(b, UIEventBinding_actions_end, u32);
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
        RES_MainMenu_CoverFlow_Item,      RES_MainMenu_Artists_Item,
        RES_MainMenu_Songs_Item,          RES_MainMenu_Albums_Item,
        RES_MainMenu_Genres_Item,         RES_MainMenu_Composers_Item,
        RES_MainMenu_Compilations_Item,   RES_MainMenu_Audiobooks_Item,
        RES_MainMenu_Podcasts_Item,       RES_MainMenu_Movies_Item,
        RES_MainMenu_TVShows_Item,        RES_MainMenu_Rentals_Item,
        RES_MainMenu_MusicVideos_Item,    RES_MainMenu_iTunesU_Item,
        RES_MainMenu_VideoPlaylists_Item,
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
    struct page_wishes outer = page_asked;
    int result = choose(menu, item, 1);
    page_asked = outer;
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

int page_opens_row(u32 item)
{
    return main_copy(item) != item || pushed_by(item);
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

int page_radio_connected(void)
{
    void *radio = NATIVE_CALL(RadioModel_Get)();
    return radio && NATIVE_CALL(RadioModel_IsTunerAttached)(radio);
}

uint8_t page_opening;

int page_may_open(void)
{
    if (rvx_drawing || page_opening)
        return RV_BAD_CONTEXT;
    return pages_busy() || !rvx_top_controller() || rvx_locked() ? RV_NOT_READY : RV_OK;
}

/* Does what row `item` does over the screen on top, or pushes `pushed`. */
static int open_over(u32 item, const struct pushed *pushed)
{
    rvx_leave_game();
    int setting = core_lists_settings_row(item) != NULL;
    struct frame *f = rvx_shown();
    void *top = rvx_top_controller();
    if (f && f->ctx.controller != top)
        f = NULL;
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
    page_opening = 1;
    int result = setting  ? choose_setting(item)
                 : pushed ? choose_pushed(pushed)
                          : choose_main(item, slides != 0);
    page_opening = 0;
    rvx_slide_end(slides);
    if (f && rvx_top_controller() == top)
        f->stock_above = 0;
    if (instant && *saved == Transition_Instant)
        *saved = Transition_Standard;
    if (setting)
        rows_changed(); /* a row with a value stepped its setting */
    return result;
}

int page_choose_stock(u32 item)
{
    int may = page_may_open();
    if (may != RV_OK)
        return may;
    const struct pushed *pushed = pushed_by(item);
    item = main_copy(item);
    /* Now Playing opens without a song too, which Apple's menu never does. */
    if (item == RES_MainMenu_NowPlaying_Item && player_stopped())
        return RV_NOT_FOUND;
    /* Apple hides these rows then. Its radio screen would show a radio that plays. */
    if ((item == RES_MainMenu_Radio_Item && !page_radio_connected()) ||
        (item == RES_MainMenu_VoiceMemos_Item && !page_memos_available()))
        return RV_NOT_FOUND;
    return open_over(item, pushed);
}

/* What Select on a day of Apple's month does. */
int rv_calendar_day_open(rv_extension_handle self, uint32_t day)
{
    enum { DAY_SECONDS = 86400, UNIX_DAY = 719163 }; /* DateTime_ToDayNumber of 1970 */

    if (!self)
        return RV_BAD_ARGUMENT;
    int may = page_may_open();
    if (may != RV_OK)
        return may;
    void *calendars = NATIVE_CALL(CalendarService_Get)();
    if (!calendars || RV_FIELD(calendars, CalendarService_loading, uint8_t))
        return RV_NOT_READY;
    NATIVE_CALL(CalendarService_SelectDay)(calendars, day / DAY_SECONDS + UNIX_DAY);
    const struct pushed list = {
        .screen = RES_Calendar_Day_Screen,
        .layout = RV_FIELD(calendars, CalendarService_event_count, u32)
                      ? RES_Calendar_Day_Screen_Default
                      : RES_Calendar_Empty_Layout,
    };
    return open_over(0, &list);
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
