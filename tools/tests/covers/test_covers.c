/* SPDX-License-Identifier: GPL-3.0-only */
/* rv_cover_get with a file task and a library that this test plays: what loads, in which
 * order, what stays and what goes. */
#include <assert.h>
#include <stdlib.h>
#define _Static_assert(...)
#include "../../../core/runtime/libraries/covers/covers.h"
#include "../../../core/runtime/loader/assets.h"
#include "../../../core/runtime/services/ui_timer.h"
#include "../../../core/runtime/ui/pages.h"
#include "../../../rvx-sdk/osos-2.0.5.h"
#include "../../../rvx-sdk/rv_api.h"
#undef _Static_assert
#define osos_import_alloc(bytes) heap_alloc(bytes)
#define osos_import_free(data) heap_free(data)
#define section(name) unused

static int blocks, no_memory;

static void *heap_alloc(u32 bytes)
{
    void *data = no_memory ? NULL : calloc(1, bytes);
    blocks += data != NULL;
    return data;
}

static void heap_free(void *data)
{
    assert(data);
    blocks--;
    free(data);
}

#include "../../../core/runtime/libraries/covers/covers.c"

const struct rvx_library_export rvx_library_exports[1];
struct frame *rvx_top, *rvx_drawing;
u32 rvx_ui_pass = 100;
volatile u32 rvx_artwork_loads;

static u32 core_live, heap_room = 8u << 20, now_us;
static struct rv_rect clip_now;
static int dirty, redraws;

void rvx_count_alloc(Pkg *p, u32 bytes)
{
    *(p ? &p->live : &core_live) += bytes;
}

void rvx_count_free(Pkg *p, u32 bytes)
{
    *(p ? &p->live : &core_live) -= bytes;
}

struct frame *rvx_shown(void)
{
    struct frame *f = rvx_top;
    while (f && f->leaving)
        f = f->parent;
    return f;
}

void rvx_canvas_redraw(struct frame *f)
{
    assert(f == rvx_shown() && !rvx_drawing);
    dirty = 1;
    redraws++;
}

const struct rv_rect *(rv_gfx_clip)(void)
{
    return &clip_now;
}

int rvx_trim_bitmaps(u32 bytes)
{
    (void)bytes;
    return 0;
}

uint32_t(rv_heap_free_bytes)(void)
{
    return heap_room;
}

/* ---- Timers ---- */

void rvx_ui_timer_init(struct rvx_ui_timer *t)
{
    t->vtable = t;
}

void rvx_ui_timer_start(struct rvx_ui_timer *t, uint32_t ms)
{
    assert(t->vtable && ms);
    t->armed = 1;
}

void rvx_ui_timer_arm(struct rvx_ui_timer *t, uint32_t ms)
{
    if (!t->armed)
        rvx_ui_timer_start(t, ms);
}

static int fire(struct rvx_ui_timer *t)
{
    if (!t->armed)
        return 0;
    t->armed = 0;
    now_us += 200000;
    t->fired(t);
    return 1;
}

/* ---- The library: from 7000 no path, from 8000 no file, from 9000 no picture ---- */

static int library = 1;
static uint16_t proxy[64 * 64];
static u32 asked_for[4096], done_loads;

void *cover_browser(void)
{
    return library ? &library : NULL;
}

int cover_find(void *browser, u32 artwork, u32 size, struct cover_job *j)
{
    assert(browser && size);
    if (artwork >= 9000 || (j && artwork >= 7000 && artwork < 8000))
        return 0;
    if (j) {
        j->offset = artwork;
        j->size = size;
    }
    return 1;
}

static uint16_t color_of(u32 artwork)
{
    return (uint16_t)(artwork * 31 + 7);
}

int cover_load(void *arg)
{
    struct cover_job *j = arg;
    u32 pitch = (j->size + 1) & ~1u;
    asked_for[done_loads++ % 4096] = j->offset;
    for (u32 i = 0; i < pitch * j->size; i++)
        j->out[i] = color_of(j->offset);
    return j->offset >= 8000 ? NOT_FOUND : OK;
}

const uint16_t *cover_proxy(u32 *side, u32 *pitch)
{
    *side = *pitch = 64;
    return proxy;
}

u32 cover_clock(void)
{
    return now_us;
}

static struct {
    int (*work)(void *);
    void (*done)(void *, int);
    void *arg;
} pending;

int rvx_core_async(int (*work)(void *), void (*done)(void *, int), void *arg)
{
    assert(!pending.work); /* one cover at a time */
    if (no_memory)
        return NO_MEMORY;
    pending.work = work, pending.done = done, pending.arg = arg;
    return OK;
}

/* Between two frames: one cover ends. */
static int load(void)
{
    if (!pending.work)
        return 0;
    int result = pending.work(pending.arg);
    void (*done)(void *, int) = pending.done;
    void *arg = pending.arg;
    pending.work = NULL;
    now_us += 20000;
    done(arg, result);
    return 1;
}

/* ---- The canvas ---- */

static struct rvx_module modules[2];
static Pkg one = {.modules = modules}, two = {.modules = modules + 1};
static const struct rv_rect full = {0, 0, 320, 220}, list = {0, 40, 320, 180};

enum { MOST = 64 };

static int results[MOST];
static const void *shown[MOST];
static volatile u32 touched;

static uint16_t pixel(const void *bitmap)
{
    return RV_FIELD(bitmap, BMap_payload, uint16_t);
}

static void draw(struct frame *f, struct rv_rect clip, u32 first, int count, int size)
{
    rvx_drawing = f;
    clip_now = clip;
    for (int i = 0; i < count; i++)
        results[i] = rv_cover_get((rv_extension_handle)f->ctx.self, first + (u32)i,
                                  size, shown + i);
    /* Every picture is there until the callback returns. */
    for (int i = 0; i < count; i++) {
        assert(shown[i]);
        assert(RV_FIELD(shown[i], BMap_stride, uint16_t) == 2 * ((size + 1) & ~1));
        assert(pixel(shown[i]) ==
               (results[i] == RV_OK ? color_of(first + (u32)i) : proxy[0]));
    }
    rvx_drawing = NULL;
    rvx_ui_pass++;
}

/* Draws until nothing loads and nothing asks for a draw. Returns the draws. */
static int rest_of(struct frame *f, u32 first, int count, int size)
{
    int draws = 0, steps = 0;
    while (load() || dirty) {
        assert(++steps < 2000);
        if (!dirty)
            continue;
        dirty = 0;
        draws++;
        draw(f, full, first, count, size);
    }
    return draws;
}

static void open_canvas(struct frame *f, Pkg *p)
{
    *f = (struct frame){.parent = rvx_top, .ctx.self = p};
    if (rvx_top) {
        rvx_top->covered = 1;
        rest();
    }
    rvx_top = f;
}

static void close_canvas(void)
{
    struct frame *f = rvx_top;
    rvx_top = f->parent;
    f->leaving = 1;
    if (rvx_top)
        rvx_top->covered = 0;
    rest();
}

static int count_state(int state)
{
    int n = 0;
    for (struct cover *c = covers; c; c = c->next)
        n += c->artwork && c->state == state;
    return n;
}

static void nothing_left(void)
{
    while (load())
        ;
    fire(&resting);
    while (load())
        ;
    assert(!covers && !job && !loading && !dropped && !held);
    assert(!blocks && !one.live && !two.live && !core_live);
    turn.armed = resting.armed = 0;
    waiting = awaited = stale = 0;
    dirty = 0;
    done_loads = 0;
}

static void all(int count, int want)
{
    for (int i = 0; i < count; i++)
        assert(results[i] == want);
}

int main(void)
{
    static struct frame a, b;
    const void *picture = &a;
    for (int i = 0; i < 64 * 64; i++)
        proxy[i] = 0x7bef;

    /* Outside a draw and with wrong sizes. */
    assert(rv_cover_get((rv_extension_handle)&one, 1, 87, &picture) == RV_BAD_ARGUMENT);
    assert(!picture && !started);
    open_canvas(&a, &one);
    rvx_drawing = &a;
    clip_now = full;
    assert(rv_cover_get((rv_extension_handle)&two, 1, 87, &picture) == RV_BAD_ARGUMENT);
    assert(rv_cover_get((rv_extension_handle)&one, 1, 0, &picture) == RV_BAD_ARGUMENT);
    assert(rv_cover_get((rv_extension_handle)&one, 1, 241, &picture) ==
           RV_BAD_ARGUMENT);
    assert(rv_cover_get((rv_extension_handle)&one, 1, 87, NULL) == RV_BAD_ARGUMENT);
    rvx_drawing = NULL;

    /* A screen of albums: in the order of the calls, few draws. */
    draw(&a, full, 1, 12, 87);
    all(12, RV_CONFLICT);
    assert(rest_of(&a, 1, 12, 87) <= 4);
    all(12, RV_OK);
    assert(done_loads == 12);
    for (u32 i = 0; i < 12; i++)
        assert(asked_for[i] == 1 + i);
    assert(!job && !turn.armed && !resting.armed);

    /* One row on, and back. */
    draw(&a, list, 5, 12, 87);
    rest_of(&a, 5, 12, 87);
    assert(done_loads == 16);
    draw(&a, list, 1, 12, 87);
    all(12, RV_OK);
    assert(!pending.work && done_loads == 16);
    close_canvas();
    nothing_left();

    /* A fast scroll that redraws only the list below a header, one load for five
     * steps: what it passed does not load later. */
    open_canvas(&a, &one);
    draw(&a, full, 1, 12, 55);
    for (u32 step = 1; step <= 100; step++) {
        draw(&a, list, 1 + step * 4, 12, 55);
        if (step % 5 == 0)
            load();
        assert(count_state(QUEUED) <= 24);
    }
    rest_of(&a, 401, 12, 55);
    all(12, RV_OK);
    assert(done_loads <= 20 + 12 + 12);
    close_canvas();
    nothing_left();

    /* A draw of one row leaves what waits for the other rows. */
    open_canvas(&a, &one);
    draw(&a, full, 1, 6, 87);
    draw(&a, (struct rv_rect){0, 100, 320, 44}, 3, 1, 87);
    assert(count_state(QUEUED) + count_state(LOADING) == 6);
    /* The same part again without its cover. */
    draw(&a, (struct rv_rect){0, 100, 320, 44}, 20, 1, 87);
    load();
    assert(!find(3, 87) && find(4, 87));
    close_canvas();
    nothing_left();

    /* The two halves of a full-screen canvas draw in one pass. */
    open_canvas(&a, &one);
    for (int i = 0; i < 2; i++) {
        draw(&a, (struct rv_rect){0, 0, 320, 20}, 1, 6, 87);
        rvx_ui_pass--;
        draw(&a, (struct rv_rect){0, 20, 320, 220}, 1, 6, 87);
        assert(count_state(QUEUED) + count_state(LOADING) == 6);
    }
    rest_of(&a, 1, 6, 87);
    all(6, RV_OK);
    close_canvas();
    nothing_left();

    /* Covers without a picture, a path or a file. */
    open_canvas(&a, &one);
    draw(&a, full, 9000, 4, 44);
    all(4, RV_NOT_FOUND);
    assert(!pending.work);
    draw(&a, full, 0, 1, 44);
    all(1, RV_NOT_FOUND);
    draw(&a, full, 7000, 4, 44);
    rest_of(&a, 7000, 4, 44);
    all(4, RV_NOT_FOUND);
    assert(done_loads == 0 && count_state(MISSING) == 4);
    /* More on one screen than the limit: each is tried once. */
    draw(&a, full, 8000, 40, 44);
    rest_of(&a, 8000, 40, 44);
    all(40, RV_NOT_FOUND);
    assert(done_loads == 40);
    /* A list of them does not grow. */
    for (u32 first = 8040; first < 8900; first += 10) {
        draw(&a, list, first, 10, 44);
        rest_of(&a, first, 10, 44);
        assert(count_state(MISSING) <= MISSING_MAX);
    }
    close_canvas();
    nothing_left();

    /* More than fits: the first stay, the others do not load in turns. */
    open_canvas(&a, &one);
    draw(&a, full, 1, 8, 240);
    rest_of(&a, 1, 8, 240);
    assert(done_loads == 3);
    for (int i = 0; i < 8; i++)
        assert(results[i] == (i < 3 ? RV_OK : RV_NO_MEMORY));
    assert(held == 3 * bmap_bytes(240));
    draw(&a, list, 8, 1, 240);
    rest_of(&a, 1, 8, 240);
    assert(results[0] == RV_OK && results[2] == RV_OK && results[3] == RV_NO_MEMORY);

    /* Covered: what is on the canvas stays, what it passed goes. */
    draw(&a, full, 100, 12, 55);
    rest_of(&a, 100, 12, 55);
    draw(&a, full, 112, 12, 55);
    rest_of(&a, 112, 12, 55);
    done_loads = 0;
    open_canvas(&b, NULL);
    draw(&a, full, 112, 12, 55); /* as it slides out */
    all(12, RV_OK);
    draw(&a, full, 300, 2, 55);
    all(2, RV_CONFLICT);
    assert(!pending.work && !find(300, 55));
    assert(fire(&resting));
    assert(count_state(READY) == 12 && !find(100, 55) && find(112, 55));
    close_canvas();
    draw(&a, full, 112, 12, 55);
    all(12, RV_OK);
    fire(&resting);
    assert(count_state(READY) == 12);
    /* With little heap all go. */
    heap_room = 900 * 1024;
    open_canvas(&b, NULL);
    fire(&resting);
    assert(!covers && !blocks);
    close_canvas();
    heap_room = 8u << 20;
    draw(&a, full, 112, 12, 55);
    rest_of(&a, 112, 12, 55);
    all(12, RV_OK);

    /* A second canvas with covers of its own takes the room when it needs it. */
    open_canvas(&b, &one);
    draw(&b, full, 500, 4, 55);
    rest_of(&b, 500, 4, 55);
    fire(&resting);
    assert(count_state(READY) == 16);
    draw(&b, full, 600, 3, 240);
    rest_of(&b, 600, 3, 240);
    all(3, RV_OK);
    assert(held <= BUDGET && count_state(READY) < 19);
    close_canvas();
    draw(&a, full, 112, 12, 55);
    fire(&resting);
    assert(!find(600, 240));
    rest_of(&a, 112, 12, 55);
    all(12, RV_OK);

    /* The library loads again while a cover is read: the picture is of an old id. */
    draw(&a, full, 200, 6, 55);
    assert(pending.work);
    rvx_artwork_loads++;
    library = 0;
    draw(&a, full, 200, 6, 55);
    all(6, RV_CONFLICT);
    assert(dropped && turn.armed);
    load();
    assert(!count_state(QUEUED) && !pending.work);
    dirty = 0;
    fire(&turn);
    assert(turn.armed && !dirty);
    library = 1;
    fire(&turn);
    assert(dirty && !turn.armed);
    rest_of(&a, 200, 6, 55);
    all(6, RV_OK);

    /* Without a library the covered canvas keeps nothing. */
    open_canvas(&b, NULL);
    library = 0;
    fire(&resting);
    assert(!covers);
    library = 1;
    close_canvas();

    /* A theme with another empty cover. */
    draw(&a, full, 9000, 1, 87);
    for (int i = 0; i < 64 * 64; i++)
        proxy[i] = 0x1082;
    draw(&a, full, 9000, 1, 87);

    /* Without memory the cover waits; once there is some it loads. */
    draw(&a, full, 1, 1, 100);
    load();
    dirty = 0;
    no_memory = 1;
    rvx_drawing = &a;
    assert(rv_cover_get((rv_extension_handle)&one, 2, 100, &picture) == RV_NO_MEMORY);
    rvx_drawing = NULL;
    rvx_ui_pass++;
    no_memory = 0;
    draw(&a, full, 2, 1, 100);
    rest_of(&a, 2, 1, 100);
    all(1, RV_OK);
    close_canvas();
    nothing_left();

    /* The library goes while covers wait for their turn, and comes back. */
    open_canvas(&a, &one);
    draw(&a, full, 1, 6, 87);
    library = 0;
    load();
    draw(&a, full, 1, 6, 87);
    assert(count_state(QUEUED) && turn.armed);
    library = 1;
    fire(&turn);
    rest_of(&a, 1, 6, 87);
    all(6, RV_OK);

    /* A size that changes with each draw keeps one empty cover or two. */
    for (int size = 55; size <= 240; size++)
        draw(&a, full, 9000, 1, size);
    int empties = 0;
    for (struct cover *c = covers; c; c = c->next)
        empties += !c->artwork;
    assert(empties <= 2);
    close_canvas();
    nothing_left();

    /* Anything in any order. */
    srand(7);
    struct frame frames[4];
    int depth = 0;
    for (int n = 0; n < 60000; n++) {
        int what = rand() % 40;
        no_memory = rand() % 50 == 0;
        library = rand() % 60 != 0;
        if (what == 0 && depth < 4)
            open_canvas(frames + depth++, rand() % 2 ? &one : &two);
        else if (what == 1 && depth)
            close_canvas(), depth--;
        else if (what == 2)
            fire(&resting);
        else if (what < 6)
            fire(&turn);
        else if (what == 6 && rand() % 9 == 0)
            rvx_artwork_loads++;
        else if (what < 20)
            load();
        else if (depth) {
            int row = rand() % 5;
            struct rv_rect part = {0, (int16_t)(row * 44), 320, 44};
            struct frame *f = frames + depth - 1 - (depth > 1 && rand() % 9 == 0);
            static const int sizes[] = {44, 55, 87, 180, 240};
            rvx_drawing = f;
            clip_now = rand() % 3 ? full : part;
            int size = sizes[rand() % 5], got[20], calls = rand() % 20;
            for (int i = 0; i < calls; i++) {
                u32 id = (u32)(rand() % 60) + (rand() % 9 ? 0 : 7980);
                got[i] =
                    rv_cover_get((rv_extension_handle)f->ctx.self, id, size, shown + i);
                assert(got[i] != RV_BAD_ARGUMENT);
                if (got[i] == RV_OK)
                    assert(pixel(shown[i]) == color_of(id));
            }
            for (int i = 0; i < calls; i++)
                touched += shown[i] ? pixel(shown[i]) : 0;
            rvx_drawing = NULL;
            rvx_ui_pass++;
        }
        assert(held <= BUDGET);
    }
    no_memory = 0;
    library = 1;
    while (depth--)
        close_canvas();
    nothing_left();
    return 0;
}
