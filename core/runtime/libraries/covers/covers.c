/* SPDX-License-Identifier: GPL-3.0-only */

/* Covers and photos for a canvas (rv_cover_get, rv_photo_picture_get,
 * rv_contact_photo_get).
 *
 * The iPod's ArtworkDB lists each cover as thumbnails of fixed sizes in large files. The
 * photo database does the same for photos. A photo is a `struct cover` here too, and so
 * is the photo of a contact (contacts.c).
 * The UI task looks the thumbnail up and copies its path and place. The file task
 * reads and scales it, a few rows at a time, and never touches the database, which a
 * library load can free. One cover loads at a time, so the file work of extensions
 * goes between two covers. A picture stays until BUDGET is spent or the library loads
 * again. REST_MS after the canvas was covered only what is on it stays, and after it
 * closed nothing. */

#include "covers.h"
#include "runtime/libraries/pages/video.h"
#include "runtime/loader/assets.h"
#include "runtime/services/ui_timer.h"
#include "runtime/ui/pages.h"
#include "osos.h"
#include "osos-2.0.5.h"
#include "rv_api.h"
#include "rv_contacts.h"
#include "rv_photos.h"

enum {
    BUDGET = 384 * 1024, /* two and a half screens of 16-bit pixels */
    MISSING_MAX = 32,
    REDRAW_US = 100000, /* while more covers load */
    RETRY_MS = 100,     /* no memory for a load, or the library is not there yet */
    REST_MS = 2000,     /* a screen above the canvas may close at once */
};

enum { QUEUED, LOADING, READY, MISSING };
enum { AWAIT_LIBRARY = 1, AWAIT_CONTACTS = 2 };

static struct cover {
    struct cover *next;
    Pkg *owner;                /* counts its bytes */
    const struct frame *frame; /* the canvas that asked, only compared */
    void *bmap;                /* NULL when MISSING */
    struct cover_key key;      /* id 0: Apple's empty cover */
    u32 pass;                  /* rvx_ui_pass of its last call */
    u32 order;                 /* of its last call */
    u32 stamp;                 /* of the picture the empty cover was made from */
    struct rv_rect clip;       /* what the draw of its last call covered */
    uint8_t state;
    uint8_t gone; /* a later draw of the same part did not ask for it */
} *covers;

static struct cover_job *job;
static struct cover *loading;
static uint8_t dropped; /* `loading` left the list */
static uint8_t started, stale, waiting;
static uint8_t awaited;     /* what a canvas asked for before it was there */
static struct frame *asker; /* the canvas in front that called last */
static u32 held;            /* bytes of the pictures, without the empty covers */
static u32 order, loads, last_redraw, last_pass;

/* The latest draw of the canvas in front, NULL once settle has gone over it. */
static struct {
    const struct frame *frame;
    u32 pass;
    struct rv_rect clip;
} drawn;

static u32 bmap_bytes(u32 size)
{
    return BMap_payload +
           (size ? 2 * ((size + 1) & ~1u) * size : 2u * PHOTO_WIDTH * PHOTO_HEIGHT);
}

static void free_picture(struct cover *c)
{
    if (!c->bmap)
        return;
    held -= c->key.id ? bmap_bytes(c->key.size) : 0;
    rvx_count_free(c->owner, bmap_bytes(c->key.size));
    osos_import_free(c->bmap);
    c->bmap = NULL;
}

static void discard(struct cover *c)
{
    free_picture(c);
    rvx_count_free(c->owner, sizeof *c);
    osos_import_free(c);
}

/* The file task still writes to a cover that loads: `loaded` frees it. */
static void drop(struct cover *c)
{
    struct cover **link = &covers;
    while (*link != c)
        link = &(*link)->next;
    *link = c->next;
    if (c == loading)
        dropped = 1;
    else
        discard(c);
}

static void drop_all(void)
{
    while (covers)
        drop(covers);
}

static int older(const struct cover *a, const struct cover *b)
{
    return (int32_t)(a->pass - b->pass) < 0;
}

/* The cover to give up first: one no canvas shows, then the longest unused. Never
 * one this draw asked for: pictures the callback got stay until it returns. */
static struct cover *spare(void)
{
    struct cover *found = NULL;
    for (struct cover *c = covers; c; c = c->next)
        if (c->bmap && c != loading && c->pass != rvx_ui_pass &&
            (!found || c->gone > found->gone ||
             (c->gone == found->gone && older(c, found))))
            found = c;
    return found;
}

static struct cover *find(struct cover_key key)
{
    struct cover *c = covers;
    while (c && (c->key.id != key.id || c->key.size != key.size ||
                 c->key.kind != key.kind))
        c = c->next;
    return c;
}

/* ---- Which covers are on screen ---- */

static int contains(const struct rv_rect *a, const struct rv_rect *b)
{
    return b->x >= a->x && b->y >= a->y && b->x + b->width <= a->x + a->width &&
           b->y + b->height <= a->y + a->height;
}

static int same_rect(const struct rv_rect *a, const struct rv_rect *b)
{
    return contains(a, b) && contains(b, a);
}

/* The latest draw has ended. A cover whose part of the canvas it drew and which it did
 * not ask for has left the screen. One that waits needs no load then. */
static void settle(void)
{
    if (!drawn.frame)
        return;
    for (struct cover *c = covers, *next; c; c = next) {
        next = c->next;
        if (c->frame != drawn.frame || (int32_t)(c->pass - drawn.pass) >= 0 ||
            !contains(&drawn.clip, &c->clip))
            continue;
        c->gone = 1;
        if (c->state == QUEUED)
            drop(c);
    }
    drawn.frame = NULL;
}

static int shows(const struct frame *f)
{
    return f && f == rvx_shown() && !f->covered;
}

static int is_open(const struct frame *f)
{
    const struct frame *open = rvx_top;
    while (open && open != f)
        open = open->parent;
    return open && !open->leaving;
}

static void asked(struct cover *c, const struct frame *f, int front)
{
    c->pass = rvx_ui_pass;
    c->order = order++;
    c->gone = 0;
    c->clip = *rv_gfx_clip();
    /* The canvas that slides out may share a cover with the one in front. */
    if (front || !is_open(c->frame))
        c->frame = f;
}

static struct cover *add(Pkg *owner, struct cover_key key)
{
    u32 bytes = bmap_bytes(key.size);
    struct cover *c;
    /* There is one empty cover per size, beside the budget. One of a size the canvas
     * no longer draws makes room. */
    for (struct cover *next, *old = key.id ? NULL : covers; old; old = next) {
        next = old->next;
        if (!old->key.id && old->gone)
            drop(old);
    }
    while (key.id && held + bytes > BUDGET) {
        if (!(c = spare()))
            return NULL;
        drop(c);
    }
    rvx_trim_bitmaps(bytes + sizeof *c);
    uint8_t *b;
    while (!(b = osos_import_alloc(bytes))) {
        if (!(c = spare()))
            return NULL;
        drop(c);
    }
    if (!(c = osos_import_alloc(sizeof *c))) {
        osos_import_free(b);
        return NULL;
    }
    u32 width = key.size ? key.size : PHOTO_WIDTH,
        height = key.size ? key.size : PHOTO_HEIGHT, stride = 2 * ((width + 1) & ~1u);
    RV_FIELD(b, BMap_format, uint16_t) = BMapFormat_RGB565;
    RV_FIELD(b, BMap_stride, uint16_t) = (uint16_t)stride;
    RV_FIELD(b, BMap_depth, uint8_t) = 16;
    ((int32_t *)(void *)(b + BMap_bounds))[2] = (int32_t)height;
    ((int32_t *)(void *)(b + BMap_bounds))[3] = (int32_t)width;
    RV_FIELD(b, BMap_payload_bytes, u32) = stride * height;
    rvx_count_alloc(owner, bytes);
    rvx_count_alloc(owner, sizeof *c);
    held += key.id ? bytes : 0;
    c->owner = owner;
    c->bmap = b;
    c->key = key;
    c->next = covers;
    covers = c;
    return c;
}

/* ---- Loading ---- */

static void turn_fired(struct rvx_ui_timer *);
static void rest_fired(struct rvx_ui_timer *);
static void loaded(void *arg, int result);
static struct rvx_ui_timer turn = {.fired = turn_fired},
                           resting = {.fired = rest_fired};

/* The cover has no picture and is not tried again while its entry stays. Of these the
 * longest unused go above MISSING_MAX. Those of the latest draw stay, whatever their
 * number: without its entry each would load and draw again without an end. */
static void lose(struct cover *c)
{
    free_picture(c);
    c->state = MISSING;
    for (;;) {
        u32 count = 0;
        struct cover *old = NULL;
        for (c = covers; c; c = c->next)
            if (c->state == MISSING) {
                count++;
                if (c->pass != last_pass && (!old || older(c, old)))
                    old = c;
            }
        if (count <= MISSING_MAX || !old)
            return;
        drop(old);
    }
}

static void awaits(int what)
{
    awaited |= (uint8_t)what;
    rvx_ui_timer_arm(&turn, RETRY_MS);
}

/* The next cover of the latest draw, in the order it asked. The contacts can load again
 * at any time. Theirs wait then. */
static struct cover *wanted(void)
{
    struct cover *found = NULL;
    for (struct cover *c = covers; c; c = c->next)
        if (c->state == QUEUED && c->key.kind == COVER_CONTACT && cover_contacts_load())
            awaits(AWAIT_CONTACTS);
        else if (c->state == QUEUED &&
            (!found || older(found, c) ||
             (c->pass == found->pass && (int32_t)(c->order - found->order) < 0)))
            found = c;
    return found;
}

static void free_text(void)
{
    if (!job->text)
        return;
    rvx_count_free(NULL, job->text_bytes);
    osos_import_free(job->text);
    job->text = NULL;
}

/* Room for the text of a contact's photo. 1 for every other picture. */
static int take_text(void)
{
    if (job->text_bytes && (job->text = osos_import_alloc(job->text_bytes)))
        rvx_count_alloc(NULL, job->text_bytes);
    return !job->text_bytes || job->text;
}

static void free_job(void)
{
    if (!job)
        return;
    rvx_count_free(NULL, sizeof *job);
    osos_import_free(job);
    job = NULL;
}

static void load_next(void)
{
    if (loading)
        return;
    if (!rvx_drawing)
        settle();
    void *browser = shows(asker) ? cover_browser() : NULL;
    struct cover *c = browser ? wanted() : NULL;
    if (c && !job && (job = osos_import_alloc(sizeof *job)))
        rvx_count_alloc(NULL, sizeof *job);
    if (job) {
        job->text_bytes = 0;
        job->text = NULL;
    }
    while (c && job && !cover_find(browser, c->key, job)) {
        if (c->key.kind != COVER_CONTACT || !cover_contacts_load()) {
            lose(c);
            stale = 1;
        }
        c = wanted();
    }
    if (!c) {
        free_job();
        return;
    }
    if (job)
        job->out = (uint16_t *)(void *)((uint8_t *)c->bmap + BMap_payload);
    if (!job || !take_text() || rvx_core_async(cover_load, loaded, job) != OK) {
        if (job)
            free_text();
        waiting = 1;
        rvx_ui_timer_arm(&turn, RETRY_MS);
        return;
    }
    c->state = LOADING;
    loading = c;
}

/* Each redraw draws the whole canvas, so covers that come close together share one. */
static void redraw(void)
{
    u32 now = cover_clock();
    if (!stale || (loading && now - last_redraw < REDRAW_US))
        return;
    stale = 0;
    last_redraw = now;
    if (shows(asker))
        rvx_canvas_redraw(asker);
}

static void loaded(void *arg, int result)
{
    (void)arg;
    struct cover *c = loading;
    loading = NULL;
    if (dropped) {
        dropped = 0;
        discard(c); /* its room can be what a cover of the canvas lacked */
    } else if (job->text && result == OK && plays_video()) {
        c->state = QUEUED;
        drop(c); /* a later draw asks again */
    } else {
        if (job->text && result == OK)
            result = cover_contact_decode(job);
        c->state = READY;
        if (result != OK)
            lose(c);
    }
    free_text();
    stale = 1;
    load_next();
    redraw();
}

static void turn_fired(struct rvx_ui_timer *timer)
{
    waiting = 0;
    int wait = 0;
    if (shows(asker)) /* one that is covered draws when it returns */
        wait = awaited & ((cover_browser() ? 0 : AWAIT_LIBRARY) |
                          (cover_contacts_load() ? AWAIT_CONTACTS : 0));
    stale |= awaited != wait;
    awaited = (uint8_t)wait;
    if (wait)
        rvx_ui_timer_start(timer, RETRY_MS);
    load_next();
    redraw();
}

/* ---- The canvas ---- */

/* The canvas in front keeps all. One that is covered keeps what is on it while the
 * heap has room and the library is there, so its return reads nothing from the disk. */
static void rest_fired(struct rvx_ui_timer *timer)
{
    (void)timer;
    settle();
    int keep = cover_browser() && bitmap_room(rv_heap_free_bytes(), 0);
    for (struct cover *c = covers, *next; c; c = next) {
        next = c->next;
        if (!shows(c->frame) &&
            (!keep || c->gone || c->state == QUEUED || !is_open(c->frame)))
            drop(c);
    }
    load_next(); /* frees the job */
}

/* A canvas was covered or closed. It may draw once more for its transition. */
static void rest(void)
{
    if (covers)
        rvx_ui_timer_start(&resting, REST_MS);
}

/* Apple's empty cover. A theme writes over the picture in place, so some of its pixels
 * tell whether the copy is still the same. */
static const void *empty(Pkg *p, const struct frame *f, int front, u32 size)
{
    struct cover_key key = {.size = (uint16_t)size};
    struct cover *c = find(key);
    if (c && c->pass == rvx_ui_pass)
        return c->bmap;
    u32 side = 0, pitch = 0, stamp = 0x811c9dc5;
    const uint16_t *pixels = cover_proxy(&side, &pitch);
    if (!pixels)
        return NULL;
    for (u32 y = 0; y < side; y++)
        stamp = (stamp ^ pixels[y * (pitch + 1)]) * 0x01000193;
    if (!c && !(c = add(p, key)))
        return NULL;
    asked(c, f, front);
    if (c->state == READY && c->stamp == stamp)
        return c->bmap;
    struct area *area = osos_import_alloc(sizeof *area); /* too large for the stack */
    c->state = READY;
    c->stamp = area ? stamp : 0;
    if (!area)
        return c->bmap;
    area_init(area, (uint16_t *)(void *)((uint8_t *)c->bmap + BMap_payload),
              (size + 1) & ~1u, side, size);
    for (u32 y = 0; y < side; y++)
        area_row(area, pixels + y * pitch);
    osos_import_free(area);
    return c->bmap;
}

/* The canvas in front draws, `asker` from here on. */
static void begin(struct frame *f)
{
    const struct rv_rect *clip = rv_gfx_clip();
    if (drawn.frame != f || drawn.pass != rvx_ui_pass || !same_rect(&drawn.clip, clip))
        settle();
    asker = f;
    drawn.frame = f;
    drawn.pass = rvx_ui_pass;
    drawn.clip = *clip;
}

/* The canvas of `p` that draws, NULL outside its draw callback. */
static struct frame *asking(const Pkg *p)
{
    struct frame *f = rvx_drawing;
    if (!p || !f || rvx_drawer(f) != p)
        return NULL;
    if (!started) {
        started = 1;
        rvx_ui_timer_init(&turn);
        rvx_ui_timer_init(&resting);
    }
    /* An id may name another picture now. Not between two calls of one draw. A canvas
     * that slides out below the loading screen keeps what it shows. */
    if (loads != rvx_artwork_loads && last_pass != rvx_ui_pass && cover_browser()) {
        loads = rvx_artwork_loads;
        drop_all();
    }
    last_pass = rvx_ui_pass;
    if (shows(f))
        begin(f);
    return f;
}

void cover_await(void)
{
    struct frame *f = rvx_drawing ? asking(rvx_drawer(rvx_drawing)) : NULL;
    if (f && shows(f))
        awaits(AWAIT_LIBRARY);
}

/* The picture of `key` in *bitmap for RV_OK, which stays unchanged otherwise. */
static int picture(Pkg *p, const struct frame *f, struct cover_key key,
                   const void **bitmap)
{
    int front = shows(f), result = RV_NOT_READY;
    void *browser = cover_browser();
    struct cover *c = find(key);
    if ((!c || c->state == QUEUED) && front && !browser) {
        awaits(AWAIT_LIBRARY);
    } else if (!c && front) {
        if (!cover_find(browser, key, NULL))
            result = RV_NOT_FOUND;
        else if (!(c = add(p, key)))
            result = RV_NO_MEMORY;
    }
    if (c) {
        asked(c, f, front);
        if (c->state == QUEUED && !waiting)
            load_next();
        /* The lookup can fail in there. */
        if (c->state == MISSING)
            result = RV_NOT_FOUND;
        if (c->state == READY) {
            *bitmap = c->bmap;
            result = RV_OK;
        }
    }
    return result;
}

int rv_cover_get(rv_extension_handle self, uint32_t artwork, int size,
                 const void **bitmap)
{
    Pkg *p = (Pkg *)self;
    if (!bitmap)
        return RV_BAD_ARGUMENT;
    *bitmap = NULL;
    if (!p || size < 1 || size > AREA_SIZE_MAX)
        return RV_BAD_ARGUMENT;
    struct frame *f = asking(p);
    if (!f)
        return RV_BAD_CONTEXT;
    struct cover_key key = {artwork, (uint16_t)size, COVER_MUSIC};
    int result = artwork ? picture(p, f, key, bitmap) : RV_NOT_FOUND;
    if (result != RV_OK)
        *bitmap = empty(p, f, shows(f), (u32)size);
    return result;
}

int rv_photo_picture_get(rv_extension_handle self, uint32_t album, uint32_t photo,
                         int size, const void **bitmap)
{
    Pkg *p = (Pkg *)self;
    if (!bitmap)
        return RV_BAD_ARGUMENT;
    *bitmap = NULL;
    if (!p || size < 0 || size > RV_PHOTO_SIDE_MAX)
        return RV_BAD_ARGUMENT;
    struct frame *f = asking(p);
    if (!f)
        return RV_BAD_CONTEXT;
    void *browser = cover_browser();
    if (!browser) {
        cover_await();
        return RV_NOT_READY;
    }
    struct cover_key key = {cover_photo_id(browser, album, photo), (uint16_t)size,
                            COVER_PHOTO};
    return key.id ? picture(p, f, key, bitmap) : RV_NOT_FOUND;
}

int rv_contact_photo_get(rv_extension_handle self, uint32_t contact, int size,
                         const void **bitmap)
{
    Pkg *p = (Pkg *)self;
    if (!bitmap)
        return RV_BAD_ARGUMENT;
    *bitmap = NULL;
    if (!p || size < 1 || size > AREA_SIZE_MAX)
        return RV_BAD_ARGUMENT;
    struct frame *f = asking(p);
    if (!f)
        return RV_BAD_CONTEXT;
    int wait = cover_browser() ? 0 : AWAIT_LIBRARY;
    if (cover_contacts_load())
        wait |= AWAIT_CONTACTS;
    if (wait) {
        if (shows(f))
            awaits(wait);
        return RV_NOT_READY;
    }
    struct cover_key key = {cover_contact_id(contact), (uint16_t)size, COVER_CONTACT};
    /* The decoder is the one of MPEG-4 videos. */
    if (key.id && !find(key) && plays_video())
        return RV_NOT_READY;
    int result = key.id ? picture(p, f, key, bitmap) : RV_NOT_FOUND;
    if (result == RV_NOT_FOUND && cover_contacts_load()) { /* since a moment ago */
        if (shows(f))
            awaits(AWAIT_CONTACTS);
        result = RV_NOT_READY;
    }
    return result;
}

static const struct rvx_covers_calls calls = {rest};

const struct rvx_library rvx_library __attribute__((used, section(".rvx.overlay"))) = {
    RVX_LIBRARY_MAGIC, rvx_library_exports, NULL, NULL, &calls};
