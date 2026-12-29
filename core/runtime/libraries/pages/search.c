/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's Search for a canvas in its place (rv_search_*).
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

enum { STEP_MS = 50, SORT_MS = 20, OPEN_STEPS = 40, TEXT_BYTES = 128, KEPT = 10 };

/* What a chosen row did to the browser of the service. The canvas draws once more before
 * the list it opens covers it. */
enum { CHOICE_NONE, CHOICE_OPENS, CHOICE_OPENED };

static void step(struct rvx_ui_timer *timer);
static struct rvx_ui_timer timer = {.fired = step};
static void *shown;          /* Apple's controller behind the canvas that searches */
static uint8_t quiet;        /* how many steps found nothing to do */
static uint8_t choice, waited;
static uint8_t cut_short;    /* a choice ended the query */
static uint8_t fresh;        /* no query yet: the rows are those of another screen */

/* The rows read last, by index. The canvas draws while it slides out, and the service
 * has let go of the names by then. */
static struct {
    u32 index;
    uint8_t read, kind;
    char title[TEXT_BYTES], subtitle[TEXT_BYTES];
} kept[KEPT];
static u32 kept_count;
static const struct frame *kept_frame;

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

/* The service for a call of `self`, from its canvas in place of Search. */
static int begin(rv_extension_handle self, uint8_t **out)
{
    struct frame *f = search_canvas();
    if (!f || (self && rvx_drawer(f) != (Pkg *)self))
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
        kept_frame = f;
        kept_count = 0;
        for (unsigned i = 0; i < KEPT; i++)
            kept[i].read = 0;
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

int rv_search_set(rv_extension_handle self, const char *text)
{
    uint8_t *s;
    if (!self || !text)
        return RV_BAD_ARGUMENT;
    if (rvx_drawing)
        return RV_BAD_CONTEXT;
    int result = begin(self, &s);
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

/* Whether a draw of the canvas gets the rows it read last. */
static int draws_kept(int result)
{
    return result != RV_OK && rvx_drawing && rvx_drawing == kept_frame;
}

int rv_search_get(struct rv_search *out)
{
    uint8_t *s;
    if (!out || out->size != sizeof *out)
        return RV_BAD_ARGUMENT;
    int result = begin(NULL, &s);
    if (result == RV_OK) {
        out->count = kept_count = rows(s);
        out->searching = quiet < 2;
    } else if (draws_kept(result)) {
        out->count = kept_count;
        out->searching = 0;
        result = RV_OK;
    }
    return result;
}

static void read(void (*copy)(struct NativeString *, void *,
                              const struct SearchRow *),
                 uint8_t *s, const struct SearchRow *row, char *out)
{
    u32 text[NativeString_bytes / 4];
    struct NativeString *string = (struct NativeString *)text;
    copy(string, s, row);
    rvx_copy_text(out, TEXT_BYTES, NATIVE_CALL(NativeString_GetUtf8)(string));
    NATIVE_CALL(NativeString_Destroy)(string);
}

int rv_search_row(uint32_t index, struct rv_search_row *out)
{
    uint8_t *s;
    if (!out || out->size != sizeof *out)
        return RV_BAD_ARGUMENT;
    int result = begin(NULL, &s), slot = (int)(index % KEPT);
    if (result == RV_OK) {
        if (index >= rows(s))
            return RV_NOT_FOUND;
        const struct SearchRow *row = NATIVE_CALL(SearchService_GetRow)(s, (int)index);
        read(NATIVE_CALL(SearchService_CopyRowTitle), s, row, kept[slot].title);
        read(NATIVE_CALL(SearchService_CopyRowDetail), s, row, kept[slot].subtitle);
        kept[slot].kind = RV_FIELD(row, SearchRow_kind, uint8_t);
        kept[slot].index = index;
        kept[slot].read = 1;
    } else if (!draws_kept(result)) {
        return result;
    } else if (!kept[slot].read || kept[slot].index != index) {
        return RV_NOT_FOUND;
    }
    out->title = kept[slot].title;
    out->subtitle = kept[slot].subtitle;
    out->kind = kept[slot].kind;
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

int rv_search_select(rv_extension_handle self, uint32_t index)
{
    uint8_t *s;
    if (!self)
        return RV_BAD_ARGUMENT;
    if (rvx_drawing)
        return RV_BAD_CONTEXT;
    int result = begin(self, &s);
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

/* The canvas closed. Apple's controller goes next. */
void page_search_closed(const struct frame *f)
{
    if (f->stock_screen != RES_Search_Main_Screen || !f->stock_controller ||
        !service())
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
