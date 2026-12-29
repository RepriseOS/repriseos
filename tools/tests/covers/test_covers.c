/* SPDX-License-Identifier: GPL-3.0-only */
/* rv_cover_get, rv_photo_picture_get and rv_contact_photo_get with a file task and a library that this test
 * plays: what loads, in which order, what stays and what goes. */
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

/* A video in Now Playing. */
static int video;
#define plays_video apple_plays_video
#include "../../../core/runtime/libraries/pages/video.h"
#undef plays_video
#define plays_video() video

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

/* Album 1 has the photos of album 0 from the tenth on, each album has 1000. */
u32 cover_photo_id(void *browser, u32 album, u32 photo)
{
    assert(browser);
    return album < 2 && photo < 1000 ? 1 + photo + album * 10 : 0;
}

/* The contacts from 0: 100 of them, every tenth without a photo. */
static int contacts_loading, decodes;
static int start_after; /* so many looks at it a load starts, on Apple's task */

int cover_contacts_load(void)
{
    if (start_after && !--start_after)
        return contacts_loading = 1;
    return contacts_loading;
}

u32 cover_contact_id(u32 index)
{
    return !cover_contacts_load() && index < 100 && index % 10 != 9 ? 1 + index : 0;
}

int cover_find(void *browser, struct cover_key key, struct cover_job *j)
{
    u32 artwork = key.id;
    assert(browser && artwork && (key.size || key.kind == COVER_PHOTO));
    if (key.kind == COVER_CONTACT && cover_contacts_load())
        return 0;
    if (artwork >= 9000 || (j && artwork >= 7000 && artwork < 8000))
        return 0;
    if (j) {
        j->offset = artwork | (u32)key.kind << 16;
        j->text_bytes = key.kind == COVER_CONTACT ? 100 : 0;
        j->size = key.size;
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
    u32 pixels = j->size ? ((j->size + 1) & ~1u) * j->size : 320 * 240;
    asked_for[done_loads++ % 4096] = j->offset;
    assert(!j->text == (j->offset >> 16 != COVER_CONTACT));
    if (j->text) { /* contact 66 has a photo the iPod cannot show */
        j->text[j->text_bytes - 1] = 1;
        return j->offset == (67 | COVER_CONTACT << 16) ? NOT_FOUND : OK;
    }
    for (u32 i = 0; i < pixels; i++)
        j->out[i] = color_of(j->offset);
    return (j->offset & 0xffff) >= 8000 ? NOT_FOUND : OK;
}

static struct {
    int (*work)(void *);
    void (*done)(void *, int);
    void *arg;
} pending;

/* Never on the file task, nor for a picture that left the list. */
int cover_contact_decode(struct cover_job *j)
{
    assert(!pending.work && !video && j->text[j->text_bytes - 1] == 1);
    decodes++;
    for (u32 i = 0; i < ((j->size + 1u) & ~1u) * j->size; i++)
        j->out[i] = color_of(j->offset);
    return j->offset == (68 | COVER_CONTACT << 16) ? NOT_FOUND : OK;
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
        n += c->key.id && c->state == state;
    return n;
}

static struct cover *cover(u32 id, u32 size)
{
    return find((struct cover_key){id, (uint16_t)size, 0});
}

static int photo(struct frame *f, u32 album, u32 index, int size, const void **bitmap)
{
    return rv_photo_picture_get((rv_extension_handle)f->ctx.self, album, index, size,
                                bitmap);
}

/* Photos of album 0 from `first` on, until nothing loads. */
static void draw_photos(struct frame *f, u32 first, int count, int size)
{
    int steps = 0;
    do {
        assert(++steps < 200);
        dirty = 0;
        rvx_drawing = f;
        clip_now = full;
        for (int i = 0; i < count; i++) {
            results[i] = photo(f, 0, first + (u32)i, size, shown + i);
            assert(!shown[i] == (results[i] != RV_OK));
        }
        for (int i = 0; i < count; i++)
            assert(!shown[i] ||
                   pixel(shown[i]) == color_of((1 + first + (u32)i) | 1u << 16));
        rvx_drawing = NULL;
        rvx_ui_pass++;
        while (!dirty && load())
            ;
    } while (dirty);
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

static int contact(struct frame *f, u32 index, int size, const void **bitmap)
{
    return rv_contact_photo_get((rv_extension_handle)f->ctx.self, index, size, bitmap);
}

/* One draw with one contact. */
static int draw_contact(struct frame *f, u32 index, int size, const void **bitmap)
{
    dirty = 0;
    rvx_drawing = f;
    clip_now = full;
    int result = contact(f, index, size, bitmap);
    assert(!*bitmap == (result != RV_OK));
    if (result == RV_OK)
        assert(pixel(*bitmap) == color_of((1 + index) | COVER_CONTACT << 16));
    rvx_drawing = NULL;
    rvx_ui_pass++;
    return result;
}

static void test_contacts(struct frame *f)
{
    const void *picture = f;
    open_canvas(f, &one);
    assert(contact(f, 0, 40, &picture) == RV_BAD_CONTEXT && !picture);
    assert(contact(f, 0, 40, NULL) == RV_BAD_ARGUMENT);
    assert(contact(f, 0, 0, &picture) == RV_BAD_ARGUMENT);
    assert(contact(f, 0, 241, &picture) == RV_BAD_ARGUMENT);

    assert(draw_contact(f, 3, 40, &picture) == RV_NOT_READY);
    assert(load() && dirty && decodes == 1);
    assert(draw_contact(f, 3, 40, &picture) == RV_OK && !pending.work);
    assert(draw_contact(f, 9, 40, &picture) == RV_NOT_FOUND);
    assert(draw_contact(f, 100, 40, &picture) == RV_NOT_FOUND && !pending.work);

    /* Files the iPod cannot show, found on either task: no second try. */
    for (u32 index = 66; index < 68; index++) {
        assert(draw_contact(f, index, 40, &picture) == RV_NOT_READY);
        assert(load() && dirty);
        assert(draw_contact(f, index, 40, &picture) == RV_NOT_FOUND && !pending.work);
    }

    /* The iPod reads the contacts: the canvas draws once they are there. */
    contacts_loading = 1;
    assert(draw_contact(f, 4, 40, &picture) == RV_NOT_READY && !pending.work);
    fire(&turn);
    assert(!dirty && turn.armed);
    contacts_loading = 0;
    fire(&turn);
    assert(dirty);
    assert(draw_contact(f, 4, 40, &picture) == RV_NOT_READY);
    load();

    /* They start to load while one waits behind another. */
    rvx_drawing = f;
    clip_now = full;
    assert(contact(f, 5, 40, &picture) == RV_NOT_READY);
    assert(contact(f, 6, 40, &picture) == RV_NOT_READY);
    rvx_drawing = NULL;
    rvx_ui_pass++;
    contacts_loading = 1;
    assert(load() && !pending.work && dirty);
    assert(draw_contact(f, 6, 40, &picture) == RV_NOT_READY && turn.armed);
    contacts_loading = 0;
    fire(&turn);
    assert(draw_contact(f, 6, 40, &picture) == RV_NOT_READY && load());
    assert(draw_contact(f, 6, 40, &picture) == RV_OK);

    /* They start to load between any two steps of a draw. */
    for (int n = 1; n < 9; n++) {
        u32 index = 10 + (u32)n;
        start_after = n;
        int result = draw_contact(f, index, 40, &picture);
        assert(result == RV_NOT_READY);
        start_after = 0;
        for (int i = 0; i < 4 && result != RV_OK; i++) {
            contacts_loading = 0;
            assert(load() || fire(&turn));
            result = draw_contact(f, index, 40, &picture);
        }
        assert(result == RV_OK);
        load();
        fire(&turn);
    }

    /* A cover does not wait for the contacts, whether the library is there or not. */
    for (int there = 0; there < 2; there++) {
        library = there;
        contacts_loading = 1;
        assert(draw_contact(f, 20, 40, &picture) == RV_NOT_READY);
        rvx_drawing = f;
        assert(rv_cover_get((rv_extension_handle)f->ctx.self, 30 + (u32)there, 40,
                            &picture) == RV_NOT_READY);
        rvx_drawing = NULL;
        rvx_ui_pass++;
        dirty = 0;
        library = 1;
        assert(there ? load() : fire(&turn));
        assert(dirty && turn.armed);
        dirty = contacts_loading = 0;
        assert(fire(&turn) && dirty);
        load();
    }

    /* A video has the decoder. What is there stays. */
    video = 1;
    assert(draw_contact(f, 6, 40, &picture) == RV_OK);
    assert(draw_contact(f, 7, 40, &picture) == RV_NOT_READY && !pending.work);
    video = 0;
    int before = decodes;
    assert(draw_contact(f, 7, 40, &picture) == RV_NOT_READY && pending.work);
    video = 1;
    assert(load() && decodes == before && dirty);
    assert(draw_contact(f, 7, 40, &picture) == RV_NOT_READY && !pending.work);
    fire(&turn);
    assert(!dirty && !pending.work);
    video = 0;

    /* The canvas closes while one loads: nothing is decoded. */
    assert(draw_contact(f, 8, 40, &picture) == RV_NOT_READY && pending.work);
    close_canvas();
    fire(&resting);
    before = decodes;
    assert(load() && decodes == before);
    nothing_left();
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
    assert(rv_cover_get((rv_extension_handle)&one, 1, 87, &picture) == RV_BAD_CONTEXT);
    assert(!picture && !started);
    open_canvas(&a, &one);
    rvx_drawing = &a;
    clip_now = full;
    assert(rv_cover_get((rv_extension_handle)&two, 1, 87, &picture) == RV_BAD_CONTEXT);
    assert(rv_cover_get((rv_extension_handle)&one, 1, 0, &picture) == RV_BAD_ARGUMENT);
    assert(rv_cover_get((rv_extension_handle)&one, 1, 241, &picture) ==
           RV_BAD_ARGUMENT);
    assert(rv_cover_get((rv_extension_handle)&one, 1, 87, NULL) == RV_BAD_ARGUMENT);
    rvx_drawing = NULL;

    /* A screen of albums: in the order of the calls, few draws. */
    draw(&a, full, 1, 12, 87);
    all(12, RV_NOT_READY);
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
    assert(!cover(3, 87) && cover(4, 87));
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
    all(2, RV_NOT_READY);
    assert(!pending.work && !cover(300, 55));
    assert(fire(&resting));
    assert(count_state(READY) == 12 && !cover(100, 55) && cover(112, 55));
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
    assert(!cover(600, 240));
    rest_of(&a, 112, 12, 55);
    all(12, RV_OK);

    /* The library loads again while a cover is read: the picture is of an old id. */
    draw(&a, full, 200, 6, 55);
    assert(pending.work);
    rvx_artwork_loads++;
    library = 0;
    draw(&a, full, 200, 6, 55);
    all(6, RV_NOT_READY);
    assert(!dropped && turn.armed);
    dirty = 0;
    fire(&turn);
    assert(turn.armed && !dirty && pending.work);
    library = 1;
    fire(&turn);
    assert(dirty && !turn.armed);
    dirty = 0;
    draw(&a, full, 200, 6, 55);
    all(6, RV_NOT_READY);
    assert(dropped && pending.work && count_state(QUEUED) == 6);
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
        empties += !c->key.id;
    assert(empties <= 2);
    close_canvas();
    nothing_left();

    /* Photos: outside a draw, wrong sizes, positions past the end. */
    assert(photo(&a, 0, 0, 64, &picture) == RV_BAD_CONTEXT && !picture);
    open_canvas(&a, &one);
    rvx_drawing = &a;
    assert(photo(&a, 0, 0, -1, &picture) == RV_BAD_ARGUMENT);
    assert(photo(&a, 0, 0, 241, &picture) == RV_BAD_ARGUMENT);
    assert(photo(&a, 0, 0, 64, NULL) == RV_BAD_ARGUMENT);
    assert(rv_photo_picture_get((rv_extension_handle)&two, 0, 0, 64, &picture) ==
           RV_BAD_CONTEXT);
    assert(photo(&a, 0, 1000, 64, &picture) == RV_NOT_FOUND && !picture);
    assert(photo(&a, 2, 0, 64, &picture) == RV_NOT_FOUND && !covers);

    /* A cover and a photo with one id are two pictures, a photo of two albums is one. */
    clip_now = full;
    assert(photo(&a, 0, 10, 64, &picture) == RV_NOT_READY && !picture);
    assert(photo(&a, 1, 0, 64, &picture) == RV_NOT_READY);
    assert(rv_cover_get((rv_extension_handle)&one, 11, 64, &picture) == RV_NOT_READY);
    assert(picture && pixel(picture) == proxy[0]);
    rvx_drawing = NULL;
    rvx_ui_pass++;
    while (load())
        ;
    assert(done_loads == 2 && dirty);
    rvx_drawing = &a;
    assert(photo(&a, 1, 0, 64, &picture) == RV_OK &&
           pixel(picture) == color_of(11 | 1u << 16));
    assert(rv_cover_get((rv_extension_handle)&one, 11, 64, &picture) == RV_OK &&
           pixel(picture) == color_of(11));
    rvx_drawing = NULL;
    rvx_ui_pass++;

    /* A grid, then whole photos: two fit into one draw. */
    draw_photos(&a, 0, 16, 64);
    all(16, RV_OK);
    draw_photos(&a, 0, 3, RV_PHOTO_FULL);
    assert(results[0] == RV_OK && results[1] == RV_OK && results[2] == RV_NO_MEMORY);
    assert(RV_FIELD(shown[0], BMap_stride, uint16_t) == 640);
    const int32_t *size =
        (const int32_t *)(const void *)((const uint8_t *)shown[0] + BMap_bounds);
    assert(!size[0] && !size[1] && size[2] == 240 && size[3] == 320);
    assert(RV_FIELD(shown[0], BMap_payload_bytes, u32) == 153600);
    /* From photo to photo, each with a small one to show until it is there. */
    for (u32 i = 2; i < 40; i++) {
        int found = 0;
        for (int tries = 0; !found; tries++) {
            assert(tries < 4);
            rvx_drawing = &a;
            int small = photo(&a, 0, i, 64, &picture);
            found = photo(&a, 0, i, RV_PHOTO_FULL, &picture) == RV_OK;
            assert(small == (tries ? RV_OK : i < 16 ? small : RV_NOT_READY));
            rvx_drawing = NULL;
            rvx_ui_pass++;
            load();
        }
        assert(held <= BUDGET);
    }
    while (load())
        ;

    /* The library goes. The canvas draws again for a picture, and for the albums. */
    dirty = 0;
    library = 0;
    rvx_artwork_loads++;
    rvx_drawing = &a;
    assert(photo(&a, 0, 0, 64, &picture) == RV_NOT_READY && !picture);
    rvx_drawing = NULL;
    rvx_ui_pass++;
    assert(turn.armed && covers);
    library = 1;
    fire(&turn);
    assert(dirty && !turn.armed);
    rvx_drawing = &a;
    assert(photo(&a, 0, 1000, 64, &picture) == RV_NOT_FOUND && !covers);
    rvx_drawing = NULL;
    rvx_ui_pass++;
    dirty = 0;
    library = 0;
    rvx_drawing = &a;
    cover_await();
    rvx_drawing = NULL;
    assert(turn.armed);
    library = 1;
    fire(&turn);
    assert(dirty);
    cover_await(); /* outside a draw */
    assert(!turn.armed);
    close_canvas();
    nothing_left();

    test_contacts(&a);

    /* Anything in any order. */
    srand(7);
    struct frame frames[4];
    int depth = 0;
    for (int n = 0; n < 60000; n++) {
        int what = rand() % 40;
        no_memory = rand() % 50 == 0;
        library = rand() % 60 != 0;
        contacts_loading = rand() % 60 == 0;
        video = rand() % 60 == 0;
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
                if (rand() % 3 == 0) {
                    u32 index = (u32)rand() % 60, side = rand() % 4 ? (u32)size : 0;
                    got[i] = photo(f, 0, index, (int)side, shown + i);
                    assert(got[i] != RV_BAD_ARGUMENT && got[i] != RV_BAD_CONTEXT &&
                           !shown[i] == (got[i] != RV_OK));
                    if (got[i] == RV_OK)
                        assert(pixel(shown[i]) == color_of((1 + index) | 1u << 16));
                    continue;
                }
                if (rand() % 3 == 0) {
                    u32 index = (u32)rand() % 110;
                    got[i] = contact(f, index, size, shown + i);
                    assert(got[i] != RV_BAD_ARGUMENT && got[i] != RV_BAD_CONTEXT &&
                           !shown[i] == (got[i] != RV_OK));
                    if (got[i] == RV_OK)
                        assert(pixel(shown[i]) ==
                               color_of((1 + index) | COVER_CONTACT << 16));
                    continue;
                }
                got[i] =
                    rv_cover_get((rv_extension_handle)f->ctx.self, id, size, shown + i);
                assert(got[i] != RV_BAD_ARGUMENT && got[i] != RV_BAD_CONTEXT);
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
    no_memory = contacts_loading = video = 0;
    library = 1;
    while (depth--)
        close_canvas();
    nothing_left();
    return 0;
}
