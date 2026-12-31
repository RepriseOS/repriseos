/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's Search for a canvas in its place (view.c).
 *
 * The service of Search runs the query on a helper thread. A timer here does what the
 * Search screen does meanwhile: it takes the hits into the rows and sorts them. The
 * numbers in the rows count the whole library, so the browser of the service has no
 * artist or album selected while they are read. */

#include "apple.h"
#include "runtime/memory/memory.h"
#include "runtime/services/text.h"
#include "runtime/services/ui_timer.h"

/* SearchService_ResetBrowser ends in a function that returns to ARM code only. */
#ifdef __arm__ /* the host tests build it too */
#pragma GCC target("arm")
#pragma GCC optimize("no-optimize-sibling-calls")
#endif

enum { ARTIST_ROW, ALBUM_ROW, SONG_ROW }; /* SearchRow_kind */

enum { STEP_MS = 50, SORT_MS = 20, OPEN_STEPS = 40, TEXT_BYTES = 128 };

/* What a chosen row did to the browser of the service. The canvas draws once more before
 * the list it opens covers it. */
enum { CHOICE_NONE, CHOICE_OPENS, CHOICE_OPENED };

static void step(struct rvx_ui_timer *timer);
static struct rvx_ui_timer timer = {.fired = step};
static void *shown;   /* Apple's controller behind the canvas that searches */
static uint8_t quiet; /* how many steps found nothing to do */
static uint8_t choice, waited;
static uint8_t cut_short; /* a choice ended the query */
static uint8_t fresh;     /* no query yet: the rows are those of another screen */

static char texts[2][TEXT_BYTES]; /* of the row read last */

static uint8_t *service(void)
{
    return *(uint8_t **)ADDR_SearchService_Instance;
}

static struct frame *search_canvas(void)
{
    struct frame *f = rvx_drawing ? rvx_drawing : rvx_shown();
    return f && f->stock_controller && f->stock_screen == RES_Search_Main_Screen ? f
                                                                                 : NULL;
}

static int in_front(const struct frame *f)
{
    return !f->covered && !f->leaving && f->ctx.controller == rvx_top_controller();
}

static void stop(uint8_t *s)
{
    NATIVE_CALL(SearchService_RequestStop)(s);
    while (NATIVE_CALL(SearchService_IsBusy)(s))
        NATIVE_CALL(Scheduler_YieldOrDelay)(1);
}

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c + 'a' - 'A') : c;
}

/* Whether `text` goes on after the text of the query before. */
static int continues(uint8_t *s, const char *text)
{
    const char *had = NATIVE_CALL(NativeString_GetUtf8)(
        (struct NativeString *)(s + SearchService_query));
    const char *word = had;
    while (word && *word == ' ')
        word++;
    if (!word || !*word) /* a query without a word has no hits to narrow */
        return 0;
    while (*had && lower(*had) == lower(*text))
        had++, text++;
    return !*had;
}

static void look(void)
{
    quiet = 0;
    rvx_ui_timer_start(&timer, 1);
}

/* The service, from the canvas in place of Search. */
static int begin(uint8_t **out)
{
    struct frame *f = search_canvas();
    if (!f)
        return RV_BAD_CONTEXT;
    uint8_t *s = service();
    if (!s || !rvx_ready())
        return RV_NOT_READY;
    if (!in_front(f))
        return RV_CONFLICT;
    if (shown != f->stock_controller) {
        shown = f->stock_controller;
        choice = CHOICE_NONE;
        cut_short = 0;
        fresh = 1;
        quiet = 2;
        rvx_search_shows(1);
    } else if (choice == CHOICE_OPENS) {
        return RV_CONFLICT;
    } else if (choice == CHOICE_OPENED) {
        NATIVE_CALL(SearchService_ResetBrowser)(s);
        choice = CHOICE_NONE;
        if (cut_short) {
            cut_short = 0;
            NATIVE_CALL(SearchService_RequestQuery)(s);
            look();
        }
    } else if (quiet < 2 && !timer.armed) {
        look(); /* another screen covered the canvas during the query */
    }
    *out = s;
    return RV_OK;
}

static u32 rows(uint8_t *s)
{
    return !fresh && RV_FIELD(s, SearchService_rows, void *)
               ? (u32)NATIVE_CALL(SearchRows_GetCount)(s + SearchService_rows)
               : 0;
}

/* The results of a query arrive as an event after the service says it is done, so two
 * steps in a row have to find it done. */
static void step(struct rvx_ui_timer *t)
{
    struct frame *f = search_canvas();
    uint8_t *s = service();
    int front = f && f->stock_controller == shown && in_front(f);
    if (!s)
        return;
    if (choice == CHOICE_OPENS) {
        if (front && ++waited < OPEN_STEPS) {
            rvx_ui_timer_start(t, STEP_MS);
            return;
        }
        choice = CHOICE_OPENED;
        if (front) /* nothing opened */
            rvx_canvas_redraw(f);
        return;
    }
    if (!front)
        return;
    /* The helper thread empties the reference for a moment as it sets new results. */
    if (RV_FIELD(s, SearchService_results, u32))
        NATIVE_CALL(SearchService_PublishResults)(s);
    int sorted = NATIVE_CALL(SearchService_SortRows)(s, SORT_MS);
    int done = !NATIVE_CALL(SearchService_IsBusy)(s) &&
               (sorted || !NATIVE_CALL(SearchService_CountResults)(s));
    quiet = done ? quiet + 1 : 0;
    if (quiet < 2)
        rvx_ui_timer_start(t, STEP_MS);
    rvx_canvas_redraw(f);
}

int search_set(const char *text)
{
    uint8_t *s;
    int result = begin(&s);
    if (result != RV_OK)
        return result;
    /* SearchService_HelperThread narrows the results on show when it knows an earlier
     * query that starts the same. They lack hits unless the text went on from theirs. */
    if (fresh || !continues(s, text)) {
        stop(s);
        NATIVE_CALL(SearchResultsList_Clear)(s + SearchService_cache);
        /* The helper goes back to the entry before its own when a query is cut short. */
        NATIVE_CALL(SearchResultsList_PushFront)
        (s + SearchService_cache, s + SearchService_empty_results);
    }
    fresh = 0;
    NATIVE_CALL(ResourceService_SetResource)(s, Property_String, Property_SearchQuery,
                                             text, 0);
    if (!RV_FIELD(s, SearchService_query_active, uint8_t))
        NATIVE_CALL(SearchService_CancelQuery)(s);
    look();
    return RV_OK;
}

int search_get(u32 *count, int *searching)
{
    uint8_t *s;
    int result = begin(&s);
    if (result != RV_OK)
        return result;
    *count = rows(s);
    *searching = quiet < 2;
    return RV_OK;
}

static void read(void (*copy)(struct NativeString *, void *, const struct SearchRow *),
                 uint8_t *s, const struct SearchRow *row, char *out)
{
    u32 text[NativeString_bytes / 4];
    struct NativeString *string = (struct NativeString *)text;
    copy(string, s, row);
    rvx_copy_text(out, TEXT_BYTES, NATIVE_CALL(NativeString_GetUtf8)(string));
    NATIVE_CALL(NativeString_Destroy)(string);
}

int search_row(u32 index, struct search_row *out)
{
    uint8_t *s;
    int result = begin(&s);
    if (result != RV_OK)
        return result;
    if (index >= rows(s))
        return RV_NOT_FOUND;
    const struct SearchRow *row = NATIVE_CALL(SearchService_GetRow)(s, (int)index);
    read(NATIVE_CALL(SearchService_CopyRowTitle), s, row, texts[0]);
    read(NATIVE_CALL(SearchService_CopyRowDetail), s, row, texts[1]);
    *out = (struct search_row){texts[0], texts[1],
                               RV_FIELD(row, SearchRow_kind, uint8_t) == SONG_ROW};
    return RV_OK;
}

static int select_row(void *controller, const void *index)
{
    int handled =
        NATIVE_CALL(SearchController_SelectRow)(controller, *(const int *)index, 1);
    /* The library for the list is a property that counts from the end of an event. */
    NATIVE_CALL(NavigatorProperties_Commit)((void *)ADDR_NavigatorProperties);
    return handled;
}

int search_select(u32 index)
{
    uint8_t *s;
    int result = begin(&s);
    if (result != RV_OK)
        return result;
    if (index >= rows(s))
        return RV_NOT_FOUND;
    /* A choice frees lists the helper thread reads. */
    if (NATIVE_CALL(SearchService_IsBusy)(s)) {
        cut_short = 1;
        stop(s);
    }
    if (quiet < 2)
        cut_short = 1; /* the rows are not all sorted */
    choice = CHOICE_OPENS;
    waited = 0;
    rvx_ui_timer_start(&timer, STEP_MS);
    /* The list starts at its first row, not at the one it saved. */
    static const u32 next[] = {RES_MediaLists_Songs_Screen,
                               RES_MediaLists_Albums_Screen};
    for (unsigned i = 0; i < sizeof next / sizeof *next; i++)
        NATIVE_CALL(UI_SetScreenState)
    (NATIVE_CALL(UI_GetLayoutManager)(), next[i], 0, 0, 0, 0);
    void *controller = search_canvas()->stock_controller;
    int row = (int)index;
    apple_load_layout(controller, RES_Search_Main_Screen_NoKeyboard);
    u32 slides = rvx_slide_begin(1);
    result = page_run_as(controller, 0, select_row, &row);
    rvx_slide_end(slides);
    return result;
}

static int hold_row(void *controller, const void *index)
{
    return NATIVE_CALL(SearchController_AddRowToOnTheGo)(controller,
                                                         *(const int *)index);
}

int search_hold(u32 index)
{
    uint8_t *s;
    int result = begin(&s);
    if (result != RV_OK)
        return result;
    if (index >= rows(s))
        return RV_NOT_FOUND;
    /* It frees lists the helper thread reads. */
    int cut = NATIVE_CALL(SearchService_IsBusy)(s);
    if (cut)
        stop(s);
    int row = (int)index;
    result = page_run_as(search_canvas()->stock_controller, 0, hold_row, &row);
    if (cut) {
        NATIVE_CALL(SearchService_RequestQuery)(s);
        look();
    }
    return result;
}

/* The canvas closed. Apple's controller goes next. */
void page_search_closed(const struct frame *f)
{
    if (f->stock_screen != RES_Search_Main_Screen || !f->stock_controller || !service())
        return;
    /* The destructor of the controller counts the rows on show. They come with the
     * first SearchController_Activate, which this controller never ran. */
    if (!RV_FIELD(service(), SearchService_rows, void *))
        NATIVE_CALL(SearchService_PublishResults)(service());
    if (shown != f->stock_controller)
        return;
    shown = NULL;
    rvx_ui_timer_stop(&timer);
    rvx_search_shows(0);
}
