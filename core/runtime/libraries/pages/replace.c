/* SPDX-License-Identifier: GPL-3.0-only */

/* An extension's screen in place of one of Apple's (rv_stock_screen_replace).
 *
 * Every screen Apple opens passes Navigator_Push. The hook there opens the
 * extension's screen instead. Its frame keeps Apple's controller, which never
 * shows: a list's holds the library view of ctx->selection.
 *
 * Apple's Main menu stays the lowest screen, because Apple's code looks for it.
 * The extension's opens above it and stays there: Menu does not close it, and a
 * way back to the Main menu ends at it. */

#include "page.h"
#include "video.h"
#include "runtime/hooks/core_sites.h"
#include "runtime/services/ui_timer.h"

/* A replaced Main menu waits for Apple's to be on top, and tries again after an
 * open that failed. */
enum { WAIT_MS = 250, RETRY_MS = 2000 };

static const struct {
    u32 screen, list; /* enum rv_media_list */
} screens[RV_STOCK_SCREEN_COUNT] = {
    [RV_STOCK_SCREEN_MAIN_MENU] = {RES_MainMenus_Main_Screen, 0},
    [RV_STOCK_SCREEN_MUSIC] = {RES_MainMenus_Music_Screen, 0},
    [RV_STOCK_SCREEN_NOW_PLAYING] = {RES_NowPlaying_Screen, 0},
    [RV_STOCK_SCREEN_PLAYLISTS] = {RES_MediaLists_Playlists_Screen,
                                   RV_MEDIA_LIST_PLAYLISTS},
    [RV_STOCK_SCREEN_ARTISTS] = {RES_MediaLists_Artists_Screen, RV_MEDIA_LIST_ARTISTS},
    [RV_STOCK_SCREEN_ALBUMS] = {RES_MediaLists_Albums_Screen, RV_MEDIA_LIST_ALBUMS},
    [RV_STOCK_SCREEN_SONGS] = {RES_MediaLists_Songs_Screen, RV_MEDIA_LIST_SONGS},
    [RV_STOCK_SCREEN_GENRES] = {RES_MediaLists_Genres_Screen, RV_MEDIA_LIST_GENRES},
    [RV_STOCK_SCREEN_COMPOSERS] = {RES_MediaLists_Composers_Screen,
                                   RV_MEDIA_LIST_COMPOSERS},
    [RV_STOCK_SCREEN_PLAYLIST_CONTENTS] = {RES_MediaLists_NestedPlaylists_Screen,
                                           RV_MEDIA_LIST_PLAYLIST_CONTENTS},
    [RV_STOCK_SCREEN_PODCASTS] = {RES_MediaLists_Podcasts_Screen,
                                  RV_MEDIA_LIST_PODCASTS},
    [RV_STOCK_SCREEN_PODCAST_EPISODES] = {RES_MediaLists_PodcastEpisodes_Screen,
                                          RV_MEDIA_LIST_PODCAST_EPISODES},
    [RV_STOCK_SCREEN_ITUNES_U] = {RES_MediaLists_iTunesU_Screen,
                                  RV_MEDIA_LIST_ITUNES_U},
    [RV_STOCK_SCREEN_ITUNES_U_EPISODES] = {RES_MediaLists_iTunesUEpisodes_Screen,
                                           RV_MEDIA_LIST_ITUNES_U_EPISODES},
    [RV_STOCK_SCREEN_AUDIOBOOKS] = {RES_MediaLists_Audiobooks_Screen,
                                    RV_MEDIA_LIST_AUDIOBOOKS},
    [RV_STOCK_SCREEN_AUDIOBOOK_CHAPTERS] = {RES_MediaLists_AudiobookChapters_Screen,
                                            RV_MEDIA_LIST_AUDIOBOOK_CHAPTERS},
    [RV_STOCK_SCREEN_MOVIES] = {RES_MediaLists_Movies_Screen, RV_MEDIA_LIST_MOVIES},
    [RV_STOCK_SCREEN_TV_SHOWS] = {RES_MediaLists_TVShows_Screen,
                                  RV_MEDIA_LIST_TV_SHOWS},
    [RV_STOCK_SCREEN_TV_SEASONS] = {RES_MediaLists_TVSeasons_Screen,
                                    RV_MEDIA_LIST_TV_SEASONS},
    [RV_STOCK_SCREEN_TV_EPISODES] = {RES_MediaLists_TVEpisodes_Screen,
                                     RV_MEDIA_LIST_TV_EPISODES},
    /* On the screens of Artists and Songs (shown_by). */
    [RV_STOCK_SCREEN_MUSIC_VIDEOS] = {0, RV_MEDIA_LIST_MUSIC_VIDEOS},
    [RV_STOCK_SCREEN_VIDEO_PLAYLISTS] = {RES_MediaLists_VideoPlaylists_Screen,
                                         RV_MEDIA_LIST_VIDEO_PLAYLISTS},
    [RV_STOCK_SCREEN_VIDEO_PLAYLIST_CONTENTS] = {RES_MediaLists_MixedVideoTracks_Screen,
                                                 RV_MEDIA_LIST_VIDEO_PLAYLIST_CONTENTS},
    [RV_STOCK_SCREEN_GENIUS] = {RES_MediaLists_Genius_Screen, RV_MEDIA_LIST_GENIUS},
    [RV_STOCK_SCREEN_GENIUS_MIXES] = {RES_MediaLists_GeniusMixes_Screen,
                                      RV_MEDIA_LIST_GENIUS_MIXES},
    [RV_STOCK_SCREEN_RENTALS] = {RES_MediaLists_Rentals_Screen, RV_MEDIA_LIST_RENTALS},
    [RV_STOCK_SCREEN_CHARGING] = {RES_ChargingMode_Screen, 0},
    [RV_STOCK_SCREEN_IDLE_CLOCK] = {RES_NowPlaying_Idle_Screen, 0},
    [RV_STOCK_SCREEN_PHOTOS] = {RES_PhotosMenu_Screen, 0},
    [RV_STOCK_SCREEN_RADIO] = {RES_Radio_Screen, 0},
    [RV_STOCK_SCREEN_COVER_FLOW] = {RES_CoverFlow_Screen, 0},
    [RV_STOCK_SCREEN_SEARCH] = {RES_Search_Main_Screen, 0},
    [RV_STOCK_SCREEN_CALENDAR] = {RES_Calendar_Monthly_Screen, 0},
    [RV_STOCK_SCREEN_CLOCKS] = {RES_Clock_Screen, 0},
    [RV_STOCK_SCREEN_STOPWATCH] = {RES_Stopwatch_Screen, 0},
    [RV_STOCK_SCREEN_STOPWATCH_SESSION] = {RES_Stopwatch_SessionSummary_Screen, 0},
    [RV_STOCK_SCREEN_DATE] = {RES_Settings_DateTime_SetDate_Screen, 0},
    [RV_STOCK_SCREEN_TIME] = {RES_Settings_DateTime_SetTime_Screen, 0},
    [RV_STOCK_SCREEN_TIME_ZONE] = {RES_Settings_DateTime_SetTimeZone_Screen, 0},
    [RV_STOCK_SCREEN_ALARM_DATE] = {RES_Alarms_Set_Alarm_Date_Screen, 0},
    [RV_STOCK_SCREEN_ALARM_TIME] = {RES_Alarms_Set_Alarm_Time_Screen, 0},
};

/* The extension of each screen and the id of its own, which belongs to the
 * package. */
static struct {
    Pkg *owner;
    const char *id;
} replaced[RV_STOCK_SCREEN_COUNT];

static uint8_t bound;
static int bind(void);

/* The enum rv_stock_screen of one of Apple's screens, RV_STOCK_SCREEN_NONE for any
 * other and for a controller without a screen. */
static u32 replaceable(u32 screen)
{
    if (screen == RES_MediaLists_GeniusPlaylist_Screen) /* a saved one */
        screen = RES_MediaLists_NestedPlaylists_Screen;
    for (u32 i = RV_STOCK_SCREEN_NONE + 1; i < RV_STOCK_SCREEN_COUNT; i++)
        if (screen && screens[i].screen == screen)
            return i;
    return RV_STOCK_SCREEN_NONE;
}

/* Music Videos opens the screens of Artists and Songs on a browser of its own. */
static int lists_music_videos(void *controller)
{
    void *model = NATIVE_CALL(LibraryModelRef_Get)((uint8_t *)controller +
                                                   MediaListController_model);
    void *browser = model ? RV_FIELD(model, LibraryBrowser_browser, void *) : NULL;
    return browser &&
           RV_FIELD(browser, MediaBrowser_include_kinds, u32) == MediaKind_MusicVideo;
}

/* The enum rv_stock_screen of a screen Apple opens, and its enum rv_media_list. */
static u32 shown_by(void *controller, u32 *list)
{
    u32 which = replaceable(rvx_screen_id(controller));
    *list = screens[which].list;
    if ((which != RV_STOCK_SCREEN_ARTISTS && which != RV_STOCK_SCREEN_SONGS) ||
        !lists_music_videos(controller))
        return which;
    *list = which == RV_STOCK_SCREEN_ARTISTS ? RV_MEDIA_LIST_MUSIC_VIDEO_ARTISTS
                                             : RV_MEDIA_LIST_MUSIC_VIDEOS;
    return RV_STOCK_SCREEN_MUSIC_VIDEOS;
}

static struct frame *main_frame(void)
{
    for (struct frame *f = rvx_top; f; f = f->parent)
        if (f->root && !f->leaving && f->ctx.controller)
            return f;
    return NULL;
}

/* The frame that opened in place of Apple's `screen`, also after the screen was
 * given back, NULL when Apple's own is above it or alone. */
static struct frame *stand_in(u32 screen)
{
    for (void *c = rvx_top_controller(); c;
         c = RV_FIELD(c, ScreenController_below, void *)) {
        struct frame *f = rvx_frame_of(c);
        if (f && f->stock_screen == screen)
            return f;
        /* A pop goes on past a screen that is left out. */
        if (!f && rvx_screen_id(c) == screen &&
            !RV_FIELD(c, ScreenController_pass_through, uint8_t))
            return NULL;
    }
    return NULL;
}

/* Opens the screen for `which` above `below`, with `controller` as Apple's. */
static int open_own(u32 which, void *below, void *controller,
                    const struct rv_media_selection *selection)
{
    Pkg *p = replaced[which].owner;
    const struct context origin = {
        .self = p, .controller = below, .selection = selection, .row = -1};
    const struct context *outer = rvx_origin;
    uint8_t opening = rvx_stand_in.opening;
    rvx_origin = &origin;
    rvx_stand_in = (struct rvx_stand_in){
        controller, controller ? rvx_screen_id(controller) : screens[which].screen, 1};
    /* Else Apple's jump to the playing song opens a second one over it. */
    if (which == RV_STOCK_SCREEN_NOW_PLAYING)
        NATIVE_CALL(NowPlayingModel_BlockIdleJump)(NATIVE_CALL(NowPlayingModel_Get)());
    u32 running = rvx_enter(p);
    int result = rvx_open(p, replaced[which].id, NULL, below);
    rvx_leave(running);
    rvx_stand_in = (struct rvx_stand_in){NULL, 0, opening};
    rvx_origin = outer;
    /* After a failure Apple's screen opens and blocks the jump itself. */
    return result;
}

/* PowerController_CloseScreen pops whatever is on top while the power controller holds
 * the screen it opened: after a canvas that closed itself that is the one below. */
static void forget_power_screen(const struct frame *f)
{
    void *power = f->stock_controller && rvx_power_screen(f->stock_screen)
                      ? *(void **)ADDR_PowerController_Instance
                      : NULL;
    if (power && RV_FIELD(power, PowerController_screen, void *) == f->stock_controller)
        RV_FIELD(power, PowerController_screen, void *) = NULL;
}

void page_stand_in_closed(const struct frame *f)
{
    forget_power_screen(f);
    page_search_closed(f);
    /* Only the controller of a list has a library view to give up. */
    const struct rvx_media_list_calls *media = rvx_media_list_library();
    if (media && f->stock_controller && screens[replaceable(f->stock_screen)].list)
        media->closed(f->stock_controller);
    if (f->stock_screen == RES_NowPlaying_Screen && !stand_in(RES_NowPlaying_Screen))
        NATIVE_CALL(NowPlayingModel_AllowIdleJump)(NATIVE_CALL(NowPlayingModel_Get)());
}

static int asks_for(const char *name)
{
    struct osos_string key;
    osos_string_init_text(&key, name);
    int found =
        NATIVE_CALL(NavigatorProperties_Has)((void *)ADDR_NavigatorProperties, &key);
    osos_string_destroy(&key);
    return found;
}

/* Browse Album, Browse Artist, Browse Compilation and Start Genius store what they
 * are for and return to the Main menu. MainMenu_Activate finds it and opens
 * Music hidden, which goes on from there. */
static int requested(void)
{
    return asks_for("SelectAlbum") || asks_for("SelectArtist") ||
           asks_for("SelectCompilation") || asks_for("StartGenius");
}

/* The canvas a request goes on from, so that Menu returns to it: the extension's last
 * one. A new Genius playlist takes the place of the one on screen. NULL for the Main menu,
 * also after many requests from the screens of others: each leaves its screens open. */
static struct frame *request_from(void)
{
    enum { MOST_CONTROLLERS = 16 };
    struct frame *from = NULL;
    int controllers = 0, genius = asks_for("StartGenius");
    for (void *c = rvx_top_controller(); c;
         c = RV_FIELD(c, ScreenController_below, void *), controllers++) {
        struct frame *f = rvx_frame_of(c);
        if (!from && f && f->ctx.self && !f->page && !f->leaving && !f->ctx.leaving &&
            !f->pop_pending && f->screen->kind == RV_SCREEN_KIND_CANVAS &&
            !(genius && f->stock_screen == RES_MediaLists_Genius_Screen))
            from = f;
    }
    return controllers > MOST_CONTROLLERS || page_may_open() != RV_OK ? NULL : from;
}

static void wait_main(struct rvx_ui_timer *timer);
static struct rvx_ui_timer main_timer = {.fired = wait_main};

/* The extension's Main menu above Apple's, which is on top. Apple's opens the
 * first Language screen, Notes or the lock screen as it shows, and that one is
 * lost under another screen. */
static void open_main(void)
{
    if (!replaced[RV_STOCK_SCREEN_MAIN_MENU].owner || main_frame())
        return;
    void *top = rvx_top_controller();
    if (!top || rvx_screen_id(top) != RES_MainMenus_Main_Screen || pages_busy() ||
        rvx_combination_needed() || requested() ||
        RV_FIELD(top, MainMenuController_opens_other_screen, uint8_t)) {
        rvx_ui_timer_arm(&main_timer, WAIT_MS);
        return;
    }
    uint16_t *saved = rvx_saved_transition();
    int instant = *saved == Transition_Standard;
    if (instant)
        *saved = Transition_Instant;
    int result = open_own(RV_STOCK_SCREEN_MAIN_MENU, top, NULL, NULL);
    if (instant && *saved == Transition_Instant)
        *saved = Transition_Standard;
    if (result != RV_OK)
        rvx_ui_timer_arm(&main_timer, RETRY_MS);
}

/* The same from the canvas on top. */
static void follow_request(void)
{
    uint16_t *saved = rvx_saved_transition(), before = *saved;
    *saved = Transition_Hidden;
    if (page_choose_stock(RES_MainMenu_Music_Item) == RV_OK)
        return;
    *saved = before;
    rvx_ui_timer_arm(&main_timer, WAIT_MS);
}

static void wait_main(struct rvx_ui_timer *timer)
{
    (void)timer;
    if (rvx_frame_of(rvx_top_controller()) && requested())
        follow_request();
    else if (!main_frame())
        open_main();
}

/* The screens at the end of a request. They take what it is for from the opener. */
static int ends_request(u32 which)
{
    return which == RV_STOCK_SCREEN_NOW_PLAYING || which == RV_STOCK_SCREEN_SONGS ||
           which == RV_STOCK_SCREEN_GENIUS;
}

static int replaces(u32 which, void *navigator, void *controller)
{
    if (!replaced[which].owner || pages_busy() || rvx_locked())
        return 0;
    /* During a pop the navigator keeps the push and makes it afterwards. */
    if (RV_FIELD(navigator, Navigator_popping, uint8_t))
        return 0;
    /* Browse Album opens Albums hidden and the album's songs above it. */
    if (*rvx_saved_transition() == Transition_Hidden ||
        RV_FIELD(controller, ScreenController_pass_through, uint8_t))
        return 0;
    /* Music passes the request on. The list it is for takes it and opens the rest. */
    if (!ends_request(which) && requested())
        return 0;
    return which != RV_STOCK_SCREEN_NOW_PLAYING || !plays_video();
}

/* A request goes on from a canvas other than the Main menu. */
static uint8_t over_canvas;

/* Whether Apple opens its own `which` only to reach the screen of a request. Over a
 * canvas that is every screen Apple opens hidden. */
static int passes(u32 which)
{
    if (over_canvas && *rvx_saved_transition() == Transition_Hidden && requested())
        return 1;
    return replaced[which].owner && which != RV_STOCK_SCREEN_NOW_PLAYING &&
           (*rvx_saved_transition() == Transition_Hidden ||
            (!ends_request(which) && requested()));
}

/* Apple's hidden screen on top, until the next push. */
static const void *hidden_top;

/* The way back from the requested screen leaves Apple's hidden one out. Set before
 * the push above it, the flag would keep it from passing the request on. The same goes for a dialog
 * of an extension that opens before the request is done. */
static void skip(const void *controller)
{
    void *c = rvx_top_controller();
    if (c && rvx_frame_of(c) && requested())
        return;
    while (c && (c = RV_FIELD(c, ScreenController_below, void *)))
        if (c == controller) {
            RV_FIELD(c, ScreenController_pass_through, uint8_t) = 1;
            return;
        }
}

/* Apple closes its own radio screen when the radio is unplugged. One in its place that was
 * under another screen closes as it comes back. */
void page_radio_pass(void)
{
    struct frame *f = rvx_shown();
    if (f && f->stock_screen == RES_Radio_Screen && !f->covered && !f->leaving &&
        !f->ctx.leaving && !f->pop_pending && !page_radio_connected())
        rvx_pop_later(f);
}

int page_bind_hooks(void)
{
    return bind();
}

/* What the opener left for the screen it opens is gone after one more push, and the
 * page is pushed before the screen reads it. */
static void keep_properties(void)
{
    struct osos_string all;
    osos_string_init_text(&all, "");
    NATIVE_CALL(NavigatorProperties_Keep)((void *)ADDR_NavigatorProperties, &all);
    osos_string_destroy(&all);
}

/* Volume Limit opens over its combination once that is right. */
static int locked_for(void *controller)
{
    return rvx_combination_needed() ||
           (rvx_locked() &&
            rvx_screen_id(controller) != RES_Settings_VolumeLimit_Screen);
}

/* Apple opens the stopwatch over its list, which is there for the way back. Other hidden
 * screens open to do something and are left out of it. */
static int returns_to(void *controller)
{
    return rvx_screen_id(controller) == RES_Stopwatch_Menu_Screen;
}

/* A list, a question, a slider or a text of Apple's as a page. */
static int open_list(void *navigator, void *controller)
{
    if (!page_draws_lists() || pages_busy() || locked_for(controller) ||
        RV_FIELD(navigator, Navigator_popping, uint8_t) ||
        (*rvx_saved_transition() == Transition_Hidden && !returns_to(controller)) ||
        RV_FIELD(controller, ScreenController_pass_through, uint8_t))
        return 0;
    const struct screen *page = page_apple_screen(controller);
    if (!page)
        return 0;
    void *below = RV_FIELD(navigator, Navigator_top_controller, void *);
    const struct context origin = {.controller = below, .row = -1};
    const struct context *outer = rvx_origin;
    uint8_t opening = rvx_stand_in.opening;
    rvx_origin = &origin;
    rvx_stand_in = (struct rvx_stand_in){controller, rvx_screen_id(controller), 1};
    keep_properties();
    int result = rvx_open_core(page, NULL, below, 0);
    page_note_drop();
    rvx_stand_in = (struct rvx_stand_in){NULL, 0, opening};
    rvx_origin = outer;
    return result == RV_OK;
}

static u32 push(void *navigator, void *controller, u32 flags, const void *next)
{
    u32 list, which = shown_by(controller, &list);
    if (which == RV_STOCK_SCREEN_NONE && open_list(navigator, controller))
        return 0;
    if (which == RV_STOCK_SCREEN_NONE) {
        if (passes(which))
            hidden_top = controller;
        return rvx_next(next, (u32)navigator, (u32)controller, flags, 0, 0, 0);
    }
    if (which == RV_STOCK_SCREEN_MAIN_MENU) {
        u32 result = rvx_next(next, (u32)navigator, (u32)controller, flags, 0, 0, 0);
        open_main();
        return result;
    }
    if (replaces(which, navigator, controller)) {
        struct rv_media_selection rows;
        const struct rvx_media_list_calls *media = rvx_media_list_library();
        int filled = list && media && media->replaced(list, controller, &rows);
        /* Apple's screen opens for a list without its rows. */
        if ((filled || !list) &&
            open_own(which, RV_FIELD(navigator, Navigator_top_controller, void *),
                     controller, filled ? &rows : NULL) == RV_OK)
            return 0;
        if (filled)
            media->closed(controller);
    }
    if (passes(which))
        hidden_top = controller;
    return rvx_next(next, (u32)navigator, (u32)controller, flags, 0, 0, 0);
}

/* (navigator, controller, flags) */
static u32 on_push(void *navigator, void *controller, u32 flags, const void *next)
{
    const void *top = rvx_top_controller(), *hidden = top == hidden_top ? top : NULL;
    hidden_top = NULL;
    page_drawn_opens(controller);
    page_slideshow_makes_way(controller);
    void *stand_in = page_stand_in_aside();
    u32 result = push(navigator, controller, flags, next);
    page_stand_in_back(stand_in);
    page_recording_opened(controller);
    if (hidden)
        skip(hidden);
    return result;
}

/* Whether a pop until `screen` ends at one of Apple's. */
static int on_stack(u32 screen)
{
    void *top = rvx_top_controller();
    for (void *c = top; c; c = RV_FIELD(c, ScreenController_below, void *))
        if ((c != top || !rvx_frame_of(c)) && rvx_screen_id(c) == screen &&
            !RV_FIELD(c, ScreenController_pass_through, uint8_t))
            return 1;
    return 0;
}

int page_on_stack(u32 screen)
{
    return stand_in(screen) || on_stack(screen);
}

/* (navigator, screen, count): pops until `screen` is on top. Without the screen on
 * its stack Apple's code removes everything and the iPod panics, so a frame in
 * its place ends the pop. Copies of an extension's screen share one id: the
 * frame's controller counts. A page of Apple's that asks for a screen that is not open
 * closes: No Contacts goes back to Extras, also when the Main menu opened it.
 * After a computer lets go, a locked iPod goes to the Main menu, and only Apple's
 * opens the lock screen again. */
static u32 on_pop_until(void *navigator, u32 screen, u32 count, const void *next)
{
    int locks = screen == RES_MainMenus_Main_Screen && rvx_combination_needed();
    /* The slideshow asks for the album list, which can be closed. */
    struct frame *f = count || locks ? NULL : page_slideshow_below(screen);
    if (screen == RES_MainMenus_Main_Screen)
        over_canvas = 0;
    if (!f && !count && !locks && screen == RES_MainMenus_Main_Screen && requested()) {
        f = request_from();
        over_canvas = f && !f->root;
    }
    if (!f && !count && !locks)
        f = stand_in(screen);
    if (!f && !count && page_apple_runs() && !on_stack(screen)) {
        page_asked.close = 1;
        return 0;
    }
    if (!f) {
        u32 result = rvx_next(next, (u32)navigator, screen, count, 0, 0, 0);
        if (screen == RES_MainMenus_Main_Screen)
            open_main();
        return result;
    }
    void *target = f->ctx.controller;
    if (target == rvx_top_controller()) {
        /* The caller set it for the pop, and the next push would take it. */
        uint16_t *saved = rvx_saved_transition();
        if (*saved == Transition_Instant)
            *saved = Transition_Standard;
    }
    u32 id = rvx_screen_id(target);
    for (int after_first = 0; rvx_top_controller() != target; after_first = 1)
        NATIVE_CALL(Navigator_PopControllers)(navigator, after_first, 0, id);
    if (screen == RES_MainMenus_Main_Screen && requested())
        follow_request();
    return 0;
}

static const struct rvx_hook hooks[] = {
    {RV_CORE_SITE_Navigator_Push_slot, (u32)on_push, 0, RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_Navigator_PopUntilScreen_slot, (u32)on_pop_until, 0,
     RV_HOOK_MODE_FILTER, 0},
};

/* The hooks stay until the restart: a callback of the pushed screen can give
 * the last screen back while on_push still runs. */
static int bind(void)
{
    if (bound)
        return RV_OK;
    int result = rvx_bind_core(&hooks[0]);
    if (result != RV_OK)
        return result;
    result = rvx_bind_core(&hooks[1]);
    if (result != RV_OK) {
        rvx_unbind_core(&hooks[0]);
        return result;
    }
    bound = 1;
    return RV_OK;
}

/* The package's own copy of a screen's id: a screen of the main module, or one
 * a module lists in the manifest. */
static const char *own_id(const Pkg *p, const char *id, const struct screen **found)
{
    const struct rvx_descriptor *d = p->modules[0].desc;
    *found = NULL;
    for (u32 i = 0; d && i < d->screen_count; i++) {
        const struct screen *s = (const struct screen *)d->screens + i;
        if (s->id && reprise_string_equal(s->id, id)) {
            *found = s;
            return s->id;
        }
    }
    for (u32 i = 0; i < p->manifest->modules; i++) {
        const char *s = p->strings + p->records[i].first_screen;
        for (u32 j = 0; p->records[i].trigger == 1 && j < p->records[i].screens; j++) {
            if (reprise_string_equal(s, id))
                return s;
            while (*s++) {
            }
        }
    }
    return NULL;
}

static void give_back(u32 which)
{
    replaced[which].owner = NULL;
    replaced[which].id = NULL;
    struct frame *f = which == RV_STOCK_SCREEN_MAIN_MENU ? main_frame() : NULL;
    if (f) {
        f->root = 0;
        f->stock_screen = 0;
        rvx_pop_later(f);
    }
}

int rv_stock_screen_replace(rv_extension_handle self, enum rv_stock_screen which,
                            const char *screen)
{
    Pkg *p = (Pkg *)self;
    if (!p || (u32)which <= RV_STOCK_SCREEN_NONE ||
        (u32)which >= RV_STOCK_SCREEN_COUNT || which == RV_STOCK_SCREEN_GAMES)
        return RV_BAD_ARGUMENT;
    if (!screen) {
        if (replaced[which].owner != p)
            return RV_NOT_FOUND;
        give_back(which);
        return RV_OK;
    }
    if (replaced[which].owner && replaced[which].owner != p)
        return RV_ALREADY_BOUND;
    const struct screen *found;
    const char *id = own_id(p, screen, &found);
    if (!id)
        return RV_NOT_FOUND;
    /* A module would load from the disk as the iPod goes to sleep. */
    if ((which == RV_STOCK_SCREEN_MAIN_MENU ||
         rvx_power_screen(screens[which].screen)) &&
        (!found || found->kind != RV_SCREEN_KIND_CANVAS))
        return RV_BAD_ARGUMENT;
    if (screens[which].list && !rvx_media_list_need(p))
        return RV_NO_MEMORY;
    int result = which == RV_STOCK_SCREEN_MAIN_MENU ? page_take_interface(p) : RV_OK;
    if (result == RV_OK)
        result = bind();
    if (result != RV_OK)
        return result;
    if (which == RV_STOCK_SCREEN_MAIN_MENU && replaced[which].owner &&
        !reprise_string_equal(replaced[which].id, id))
        give_back(which);
    replaced[which].owner = p;
    replaced[which].id = id;
    /* A callback of a screen may run: the Main menu opens after it. */
    if (which == RV_STOCK_SCREEN_MAIN_MENU && !main_frame())
        rvx_ui_timer_start(&main_timer, 1);
    return RV_OK;
}

void page_replace_forget(const Pkg *p)
{
    for (u32 i = 0; i < RV_STOCK_SCREEN_COUNT; i++)
        if (replaced[i].owner == p)
            give_back(i);
}

int page_main_role(const Pkg *p)
{
    if (replaced[RV_STOCK_SCREEN_MAIN_MENU].owner != p)
        return RVX_INTERFACE_NONE;
    const struct frame *f = main_frame();
    return f && f->settled ? RVX_INTERFACE_RUNS : RVX_INTERFACE_WAITS;
}

int page_replace_idle(void)
{
    return !bound;
}
