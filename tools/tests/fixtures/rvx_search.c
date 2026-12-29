/* SPDX-License-Identifier: GPL-3.0-only */
/* Search for a canvas in its place: when the calls answer, which results a new text may
 * narrow, when the rows are complete, and what a choice does to the service. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* The firmware's addresses fit 32 bits, the host's do not. */
#pragma GCC diagnostic ignored "-Wpragmas"
#pragma GCC diagnostic ignored "-Wunknown-warning-option"
#pragma GCC diagnostic ignored "-Wunknown-pragmas"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#pragma GCC diagnostic ignored "-Wint-to-void-pointer-cast"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wvoid-pointer-to-int-cast"
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/resident/patch.h"
#undef PATCH_ARM
#define PATCH_ARM
#include "../../../core/runtime/internal.h"
#include "../../../core/runtime/ui/screens.h"
#undef _Static_assert
#undef NATIVE_CALL
#define NATIVE_CALL(name) host_##name
#define FAKE(type, name, ...) static type host_##name(__VA_ARGS__)

/* The host aligns its pointers. */
#undef SearchService_rows
#define SearchService_rows 0x50

static uint8_t *instance;
#undef ADDR_SearchService_Instance
#define ADDR_SearchService_Instance &instance

FAKE(void, SearchService_RequestStop, void *);
FAKE(int, SearchService_IsBusy, void *);
FAKE(void, Scheduler_YieldOrDelay, u32);
FAKE(const char *, NativeString_GetUtf8, struct NativeString *);
FAKE(void, NativeString_Destroy, struct NativeString *);
FAKE(void, SearchService_ResetBrowser, void *);
FAKE(int, SearchService_RequestQuery, void *);
FAKE(int, SearchRows_GetCount, void *);
FAKE(int, SearchService_PublishResults, void *);
FAKE(int, SearchService_SortRows, void *, u32);
FAKE(int, SearchService_CountResults, void *);
FAKE(void, SearchResultsList_Clear, void *);
FAKE(void, SearchResultsList_PushFront, void *, const void *);
FAKE(int, ResourceService_SetResource, void *, u32, u32, const char *, u32);
FAKE(void, SearchService_CancelQuery, void *);
FAKE(struct SearchRow *, SearchService_GetRow, void *, int);
FAKE(void, SearchService_CopyRowTitle, struct NativeString *, void *,
     const struct SearchRow *);
FAKE(void, SearchService_CopyRowDetail, struct NativeString *, void *,
     const struct SearchRow *);
FAKE(int, SearchController_SelectRow, void *, int, int);
FAKE(void, NavigatorProperties_Commit, void *);
FAKE(void *, UI_GetLayoutManager, void);
FAKE(void, UI_SetScreenState, void *, u32, u32, u32, u32, u32);

#include "../../../core/runtime/libraries/pages/search.c"

static _Alignas(8) uint8_t bytes[4096];
static struct frame canvas, other;
static struct frame *front;
static int package, stranger, controller, ready = 1;
static char query[64];
static int total, busy, sorted = 1, shows = -1;
static int entries; /* of the cache */
static int stops, resets, queries, clears, published, redraws, states, commits,
    selected, cancels;
static int fails;

struct frame *rvx_drawing;

struct frame *rvx_shown(void)
{
    return front;
}

void *rvx_top_controller(void)
{
    return front ? front->ctx.controller : NULL;
}

int rvx_ready(void)
{
    return ready;
}

void rvx_canvas_redraw(struct frame *f)
{
    assert(f == &canvas);
    redraws++;
}

u32 rvx_slide_begin(int forward)
{
    assert(forward == 1);
    return 7;
}

void rvx_slide_end(u32 before)
{
    assert(before == 7);
}

void rvx_ui_timer_start(struct rvx_ui_timer *t, u32 ms)
{
    t->armed = 1;
}

void rvx_ui_timer_stop(struct rvx_ui_timer *t)
{
    t->armed = 0;
}

void apple_load_layout(void *c, u32 layout)
{
    assert(c == &controller && layout == RES_Search_Main_Screen_NoKeyboard);
}

void rvx_search_shows(int on)
{
    assert(shows != on);
    shows = on;
}

int page_run_as(void *c, int stand_in, int (*job)(void *, const void *),
                const void *arg)
{
    assert(c == &controller && !stand_in);
    if (fails)
        return RV_NO_MEMORY;
    job(c, arg);
    return RV_OK;
}

FAKE(void, SearchService_RequestStop, void *s)
{
    stops++;
    busy = 0;
}

FAKE(int, SearchService_IsBusy, void *s)
{
    return busy;
}

FAKE(void, Scheduler_YieldOrDelay, u32 ms)
{
    assert(0);
}

FAKE(const char *, NativeString_GetUtf8, struct NativeString *s)
{
    return (uint8_t *)s == bytes + SearchService_query ? query : (const char *)s;
}

FAKE(void, NativeString_Destroy, struct NativeString *s)
{
}

FAKE(void, SearchService_ResetBrowser, void *s)
{
    resets++;
}

FAKE(int, SearchService_RequestQuery, void *s)
{
    queries++;
    busy = 1;
    return 1;
}

FAKE(int, SearchRows_GetCount, void *rows)
{
    return total;
}

FAKE(int, SearchService_PublishResults, void *s)
{
    published++;
    RV_FIELD(s, SearchService_rows, void *) = bytes;
    return 1;
}

FAKE(int, SearchService_SortRows, void *s, u32 ms)
{
    return sorted;
}

FAKE(int, SearchService_CountResults, void *s)
{
    return total;
}

FAKE(void, SearchResultsList_Clear, void *list)
{
    assert(list == bytes + SearchService_cache && !busy);
    clears++;
    entries = 0;
}

FAKE(void, SearchResultsList_PushFront, void *list, const void *reference)
{
    assert(list == bytes + SearchService_cache &&
           reference == bytes + SearchService_empty_results);
    entries++;
}

FAKE(int, ResourceService_SetResource, void *s, u32 type, u32 property,
     const char *text, u32 flags)
{
    assert(property == Property_SearchQuery);
    snprintf(query, sizeof query, "%s", text);
    RV_FIELD(s, SearchService_query_active, uint8_t) = *text != 0;
    busy = *text != 0;
    assert(entries); /* the helper goes back to it */
    return 1;
}

FAKE(void, SearchService_CancelQuery, void *s)
{
    cancels++;
    total = 0;
}

FAKE(struct SearchRow *, SearchService_GetRow, void *s, int index)
{
    static _Alignas(8) uint8_t row[64];
    assert(index >= 0 && index < total);
    row[SearchRow_kind] = (uint8_t)(index % 3);
    return (struct SearchRow *)row;
}

FAKE(void, SearchService_CopyRowTitle, struct NativeString *out, void *s,
     const struct SearchRow *row)
{
    strcpy((char *)out, "title");
}

FAKE(void, SearchService_CopyRowDetail, struct NativeString *out, void *s,
     const struct SearchRow *row)
{
    strcpy((char *)out, "sub");
}

FAKE(int, SearchController_SelectRow, void *c, int row, int changed)
{
    /* The choice frees what the helper thread reads, and the lists open at their start. */
    assert(!busy && states == 2 && changed == 1);
    selected = row;
    return 1;
}

FAKE(void, NavigatorProperties_Commit, void *p)
{
    commits++;
    assert(selected >= 0);
}

FAKE(void *, UI_GetLayoutManager, void)
{
    return NULL;
}

FAKE(void, UI_SetScreenState, void *m, u32 screen, u32 a, u32 b, u32 c, u32 d)
{
    assert(!a);
    states++;
}

static const rv_extension_handle me = (rv_extension_handle)&package;

static void open_canvas(void)
{
    memset(&canvas, 0, sizeof canvas);
    canvas.ctx.controller = &canvas;
    canvas.ctx.self = (void *)&package;
    canvas.stock_controller = &controller;
    canvas.stock_screen = RES_Search_Main_Screen;
    other.ctx.controller = &other;
    front = &canvas;
    instance = bytes;
    RV_FIELD(bytes, SearchService_results, uint8_t) = 1;
}

static int tick(void)
{
    if (!timer.armed)
        return 0;
    timer.armed = 0;
    step(&timer);
    return 1;
}

static struct rv_search get(void)
{
    struct rv_search s = {.size = sizeof s};
    assert(rv_search_get(&s) == RV_OK);
    return s;
}

static void contexts(void)
{
    struct rv_search s = {.size = sizeof s};
    struct rv_search_row row = {.size = sizeof row};
    assert(rv_search_get(&s) == RV_BAD_CONTEXT); /* no canvas */
    open_canvas();
    canvas.stock_screen = RES_Search_Main_Screen + 1;
    assert(rv_search_set(me, "a") == RV_BAD_CONTEXT);
    open_canvas();
    assert(rv_search_set((rv_extension_handle)&stranger, "a") == RV_BAD_CONTEXT);
    assert(rv_search_set(NULL, "a") == RV_BAD_ARGUMENT);
    assert(rv_search_set(me, NULL) == RV_BAD_ARGUMENT);
    assert(rv_search_select(NULL, 0) == RV_BAD_ARGUMENT);
    assert(rv_search_get(NULL) == RV_BAD_ARGUMENT);
    assert(rv_search_row(0, NULL) == RV_BAD_ARGUMENT);
    s.size--;
    assert(rv_search_get(&s) == RV_BAD_ARGUMENT);
    s.size++;
    ready = 0;
    assert(rv_search_get(&s) == RV_NOT_READY);
    ready = 1;
    instance = NULL;
    assert(rv_search_get(&s) == RV_NOT_READY);
    instance = bytes;
    canvas.covered = 1;
    assert(rv_search_get(&s) == RV_CONFLICT);
    canvas.covered = 0;
    canvas.leaving = 1;
    assert(rv_search_get(&s) == RV_CONFLICT);
    canvas.leaving = 0;
    assert(shows == -1);
    s = get();
    assert(shows == 1 && !s.count && !s.searching);
    assert(rv_search_row(0, &row) == RV_NOT_FOUND);
    rvx_drawing = &canvas; /* reading is for the draw, changing is not */
    assert(rv_search_get(&s) == RV_OK);
    assert(rv_search_set(me, "a") == RV_BAD_CONTEXT);
    assert(rv_search_select(me, 0) == RV_BAD_CONTEXT);
    rvx_drawing = NULL;
}

static void finish(void)
{
    busy = 0;
    while (tick()) {
    }
}

static void texts(void)
{
    strcpy(query, "al"); /* left by Apple's Search: its results are not used */
    clears = stops = 0;
    assert(rv_search_set(me, "alb") == RV_OK && clears == 1 && stops == 1);
    assert(get().searching);
    total = 5;
    tick();
    assert(get().searching && get().count == 5); /* rows arrive during the query */
    busy = 0;
    sorted = 0;
    tick(), tick(), tick();
    assert(get().searching);
    sorted = 1;
    tick();
    assert(get().searching && timer.armed); /* the last results may be on their way */
    tick();
    assert(!get().searching && !timer.armed);
    assert(rv_search_set(me, "ALBUM") == RV_OK && clears == 1); /* goes on */
    finish();
    assert(rv_search_set(me, "albu") == RV_OK && clears == 2); /* shorter */
    finish();
    assert(rv_search_set(me, "zzz") == RV_OK && clears == 3); /* another */
    finish();
    cancels = 0;
    assert(rv_search_set(me, "") == RV_OK && cancels == 1);
    finish();
    assert(!get().count && !get().searching);
    assert(rv_search_set(me, "a") == RV_OK && clears == 5);
    total = 4;
    finish();
    struct rv_search_row row = {.size = sizeof row};
    assert(rv_search_row(2, &row) == RV_OK && row.kind == 2);
    assert(!strcmp(row.title, "title") && !strcmp(row.subtitle, "sub"));
    assert(rv_search_row(4, &row) == RV_NOT_FOUND);
}

static void covered(void)
{
    /* A question over the canvas during a query: the rows go on after it. */
    assert(rv_search_set(me, "ac") == RV_OK);
    front = &other;
    canvas.covered = 1;
    tick();
    assert(!timer.armed);
    front = &canvas;
    canvas.covered = 0;
    assert(get().searching && timer.armed);
    finish();
    assert(!get().searching && !timer.armed);
    /* A text without a word has no hits to narrow. */
    assert(rv_search_set(me, " ") == RV_OK);
    clears = 0;
    assert(rv_search_set(me, " a") == RV_OK && clears == 1);
    total = 4;
    finish();
}

/* The draw of a canvas that slides out gets the rows it read. */
static void slides_out(void)
{
    struct rv_search s = {.size = sizeof s};
    struct rv_search_row row = {.size = sizeof row};
    assert(get().count == 4 && rv_search_row(1, &row) == RV_OK);
    row = (struct rv_search_row){.size = sizeof row};
    canvas.leaving = 1;
    assert(rv_search_get(&s) == RV_CONFLICT);
    rvx_drawing = &canvas;
    assert(rv_search_get(&s) == RV_OK && s.count == 4 && !s.searching);
    assert(rv_search_row(1, &row) == RV_OK && row.kind == 1 &&
           !strcmp(row.title, "title"));
    assert(rv_search_row(9, &row) == RV_NOT_FOUND);
    rvx_drawing = NULL;
    canvas.leaving = 0;
}

static void chosen(void)
{
    struct rv_search s = {.size = sizeof s};
    assert(rv_search_select(me, 4) == RV_NOT_FOUND);
    resets = queries = states = commits = 0;
    selected = -1;
    assert(rv_search_select(me, 3) == RV_OK && selected == 3 && commits == 1);
    assert(rv_search_get(&s) == RV_CONFLICT); /* the browser holds the choice */
    assert(rv_search_select(me, 1) == RV_CONFLICT);
    front = &other;
    canvas.covered = 1;
    tick();
    assert(!timer.armed && rv_search_get(&s) == RV_BAD_CONTEXT && !resets);
    front = &canvas;
    canvas.covered = 0;
    assert(get().count == 4 && resets == 1 && !queries && !s.searching);
    get();
    assert(resets == 1);

    /* During a query: it ends for the choice and runs again on the return. */
    assert(rv_search_set(me, "ab") == RV_OK && busy);
    states = 0;
    assert(rv_search_select(me, 0) == RV_OK && !busy);
    front = &other;
    canvas.covered = 1;
    tick();
    front = &canvas;
    canvas.covered = 0;
    assert(get().searching && queries == 1);
    finish();
    assert(!get().searching && queries == 1);

    /* Nothing opened: the canvas gets its rows back. */
    fails = 1;
    states = 0;
    assert(rv_search_select(me, 0) == RV_NO_MEMORY);
    assert(rv_search_get(&s) == RV_CONFLICT);
    redraws = 0;
    int steps = 0;
    while (tick())
        steps++;
    assert(steps == OPEN_STEPS && redraws == 1 && get().count == 4);
    fails = 0;
}

static void closes(void)
{
    struct frame library = canvas;
    library.stock_screen = 0;
    published = 0;
    page_search_closed(&library);
    assert(shows == 1);
    assert(rv_search_set(me, "abc") == RV_OK && timer.armed);
    page_search_closed(&canvas);
    assert(!shows && !timer.armed && !published);
    /* A canvas that made no call: the controller still needs rows to count. */
    open_canvas();
    RV_FIELD(bytes, SearchService_rows, void *) = NULL;
    page_search_closed(&canvas);
    assert(published == 1 && !shows);
    /* The next canvas starts over, even with the same controller address. */
    clears = 0;
    assert(!get().searching && !get().count && shows == 1); /* not the rows before */
    assert(rv_search_set(me, "abcd") == RV_OK && clears == 1);
    page_search_closed(&canvas);
}

int main(void)
{
    contexts();
    texts();
    covered();
    slides_out();
    chosen();
    closes();
    puts("search ok");
    return 0;
}
