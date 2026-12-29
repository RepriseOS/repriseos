/* SPDX-License-Identifier: GPL-3.0-only */
/* Apple's slideshow above a canvas: when it opens, and that each session of the photos is
 * opened and closed once. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#pragma GCC diagnostic ignored "-Wpragmas"
#pragma GCC diagnostic ignored "-Wunknown-warning-option"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/resident/patch.h"
#undef PATCH_ARM
#define PATCH_ARM
#include "../../../core/runtime/internal.h"
#include "../../../core/runtime/libraries/pages/page.h"
#undef _Static_assert
#undef NATIVE_CALL
#define NATIVE_CALL(name) host_##name
/* The firmware's offsets do not align the host's pointers. */
#undef RV_FIELD
#define RV_FIELD(base, offset, type)                                                   \
    (((struct __attribute__((packed)) { type at; } *)((uint8_t *)(base) + (offset)))->at)

enum { ALBUM = 2, PHOTOS = 5 };

static _Alignas(8) uint8_t service[PhotoBrowseService_bytes], navigator[64], canvas[8],
    slideshow[256];
static int attached, attaches, chosen_album, chosen_photo, opens = 1;
static void *top = canvas;
static u32 top_screen;

static void *host_PhotoBrowseService_Get(void) { return service; }
static void mode(uint8_t value) { service[PhotoBrowseService_mode] = value; }
static void host_PhotoBrowseService_Attach(void *s)
{
    assert(!attached);
    attached = 1;
    attaches++;
}
static void host_PhotoBrowseService_Release(void *s)
{
    assert(attached);
    attached = 0;
    mode(0);
}
static void host_PhotoBrowseService_SetAlbum(void *s, int album) { chosen_album = album; }
static void host_PhotoBrowseService_SetPhoto(void *s, int photo) { chosen_photo = photo; }
static void *host_SlideshowModel_Get(void) { return service; }
static void host_SlideshowModel_OpenScreen(void *model, int from_question)
{
    assert(attached && from_question && rvx_top->stock_above == STOCK_SLIDESHOW);
    if (!opens)
        return;
    top = slideshow;
    rvx_top->covered = 1;
    mode(3);
}
static void *host_Navigator_Get(void) { return navigator; }

/* The albums of the photo database. */
#define media_browser host_browser
#define photo_album host_album
#include "../../../core/runtime/libraries/covers/albums.h"
#undef media_browser
#undef photo_album
static int no_library;
static void *media_browser(void) { return no_library ? NULL : service; }
static uint8_t album[256];
static uint8_t *photo_album(void *browser, u32 index)
{
    u32 photos = PHOTOS;
    memcpy(album + PhotoAlbum_photo_count, &photos, sizeof photos);
    return index == ALBUM ? album : NULL;
}

#include "../../../core/runtime/libraries/pages/slideshow.c"

struct frame *rvx_top;
void *rvx_top_controller(void) { return top; }
u32 rvx_screen_id(void *controller) { return top_screen; }
struct frame *rvx_shown(void) { return rvx_top; }
uint8_t page_opening;
static int may = RV_OK;
int page_may_open(void) { return may; }
int page_bind_hooks(void) { return RV_OK; }
int rvx_leave_game(void) { return 0; }
u32 rvx_slide_begin(int leaving) { return 1; }
void rvx_slide_end(u32 slides) {}
static struct rvx_ui_timer *waits;
void rvx_ui_timer_start(struct rvx_ui_timer *t, uint32_t ms)
{
    assert(ms);
    waits = t;
}
void rvx_ui_timer_stop(struct rvx_ui_timer *t) { waits = NULL; }
static void time_passes(void)
{
    struct rvx_ui_timer *t = waits;
    waits = NULL;
    if (t)
        t->fired(t);
}

static Pkg own, other;
static const struct screen drawn = {.kind = RV_SCREEN_KIND_CANVAS}, list;
static struct frame frame = {.screen = &drawn};

static int open(void)
{
    return rv_photo_slideshow_open((rv_extension_handle)&own, ALBUM, PHOTOS - 1);
}

/* The slideshow closed and the canvas shows again. */
static void back(void)
{
    top = canvas;
    page_slideshow_ended(&frame, 0);
    frame.covered = 0;
}

static void test_refuses(void)
{
    may = RV_NOT_READY;
    assert(open() == RV_NOT_READY);
    may = RV_OK;
    navigator[Navigator_popping] = 1;
    assert(open() == RV_BAD_CONTEXT);
    navigator[Navigator_popping] = 0;
    frame.covered = 1;
    assert(open() == RV_BAD_CONTEXT);
    frame.covered = 0;
    frame.ctx.self = &other;
    assert(open() == RV_BAD_CONTEXT);
    frame.ctx.self = &own;
    frame.screen = &list;
    assert(open() == RV_BAD_CONTEXT);
    frame.screen = &drawn;
    top = slideshow;
    assert(open() == RV_BAD_CONTEXT);
    top = canvas;
    no_library = 1;
    assert(open() == RV_NOT_READY);
    no_library = 0;
    mode(4); /* Apple's album list below */
    assert(open() == RV_CONFLICT);
    mode(0);
    assert(rv_photo_slideshow_open((rv_extension_handle)&own, ALBUM, PHOTOS) == RV_NOT_FOUND);
    assert(rv_photo_slideshow_open((rv_extension_handle)&own, 0, 0) == RV_NOT_FOUND);
    opens = 0;
    assert(open() == RV_NO_MEMORY && attaches == 1 && !attached && !frame.stock_above);
    opens = 1;
}

static void test_sessions(void)
{
    attaches = 0;
    assert(open() == RV_OK && attached && chosen_album == ALBUM && chosen_photo == PHOTOS - 1);
    assert(page_slideshow_below(RES_PhotosMenu_Screen) == &frame);
    assert(!page_slideshow_below(RES_MainMenus_Main_Screen));
    top_screen = RES_PhotosMenu_Screen; /* Apple's list on top */
    assert(!page_slideshow_below(RES_PhotosMenu_Screen));
    top_screen = 0;
    /* The slideshow still moves out with its photo. */
    back();
    assert(attached && !page_slideshow_below(RES_PhotosMenu_Screen));
    time_passes();
    assert(!attached && attaches == 1);

    /* Again before the first has moved out. */
    assert(open() == RV_OK);
    back();
    assert(open() == RV_OK && attached && attaches == 3);
    time_passes();
    assert(attached);
    back();
    time_passes();
    assert(!attached);

    /* The canvas closes below it. */
    assert(open() == RV_OK);
    page_slideshow_ended(&frame, 1);
    assert(!attached);
    page_slideshow_ended(&frame, 1);
    top = canvas, frame.covered = 0;

    /* Apple's album list opens while it moves out. */
    assert(open() == RV_OK);
    page_slideshow_makes_way(NULL);
    top_screen = RES_PhotosMenu_Screen;
    page_slideshow_makes_way(NULL);
    assert(attached);
    back();
    page_slideshow_makes_way(NULL);
    assert(!attached);
    host_PhotoBrowseService_Attach(service);
    time_passes();
    assert(attached);
}

int main(void)
{
    memset(service, 0xa5, sizeof service);
    mode(0);
    void *below = canvas;
    memcpy(slideshow + ScreenController_below, &below, sizeof below);
    frame.ctx.self = &own;
    frame.ctx.controller = canvas;
    rvx_top = &frame;
    test_refuses();
    test_sessions();
    puts("PASS: slideshow above a canvas");
    return 0;
}
