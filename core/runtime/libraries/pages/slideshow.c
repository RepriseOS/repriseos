/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's slideshow above a canvas (rv_photo_slideshow_open).
 *
 * Its screens read the album and the photo from a session of PhotoBrowseService, which
 * Apple's album list opens and closes. Here the canvas that opened the slideshow holds the
 * session, by `stock_above`, until it closes or is back and the slideshow has moved out. */

#include "page.h"
#include "runtime/libraries/covers/albums.h"
#include "runtime/services/ui_timer.h"
#include "rv_photos.h"

enum { MOVES_OUT_MS = 800 };

static uint8_t held; /* the session, by the canvas or by `moved_out` */

static void release(struct rvx_ui_timer *timer);
static struct rvx_ui_timer moved_out = {.fired = release};

static void release(struct rvx_ui_timer *timer)
{
    (void)timer;
    rvx_ui_timer_stop(&moved_out);
    if (held)
        NATIVE_CALL(PhotoBrowseService_Release)(NATIVE_CALL(PhotoBrowseService_Get)());
    held = 0;
}

static struct frame *opener(void)
{
    struct frame *f = rvx_top;
    while (f && f->stock_above != STOCK_SLIDESHOW)
        f = f->parent;
    return f;
}

struct frame *page_slideshow_below(u32 screen)
{
    struct frame *f = screen == RES_PhotosMenu_Screen ? opener() : NULL;
    /* An album list of Apple's above it is nearer. */
    for (void *c = f ? rvx_top_controller() : NULL; c && c != f->ctx.controller;
         c = RV_FIELD(c, ScreenController_below, void *))
        if (rvx_screen_id(c) == screen)
            return NULL;
    return f;
}

void page_slideshow_ended(struct frame *f, int leaves)
{
    if (f->stock_above != STOCK_SLIDESHOW)
        return;
    f->stock_above = 0;
    if (leaves)
        release(NULL);
    else
        rvx_ui_timer_start(&moved_out, MOVES_OUT_MS);
}

void page_slideshow_makes_way(void *controller)
{
    if (held && rvx_screen_id(controller) == RES_PhotosMenu_Screen && !opener())
        release(NULL);
}

int rv_photo_slideshow_open(rv_extension_handle self, uint32_t album, uint32_t photo)
{
    struct frame *f = rvx_shown();
    void *top = rvx_top_controller();
    if (!self)
        return RV_BAD_ARGUMENT;
    int may = page_may_open();
    if (may != RV_OK)
        return may;
    /* During a pop the navigator keeps the push and makes it afterwards. */
    if (!f || f->ctx.controller != top || f->covered || f->stock_above ||
        f->screen->kind != RV_SCREEN_KIND_CANVAS || rvx_drawer(f) != (Pkg *)self ||
        RV_FIELD(NATIVE_CALL(Navigator_Get)(), Navigator_popping, uint8_t))
        return RV_BAD_CONTEXT;
    void *browser = media_browser();
    if (!browser)
        return RV_NOT_READY;
    void *service = NATIVE_CALL(PhotoBrowseService_Get)();
    if (opener())
        return RV_CONFLICT;
    release(NULL);
    if (RV_FIELD(service, PhotoBrowseService_mode, uint8_t))
        return RV_CONFLICT;
    const uint8_t *a = photo_album(browser, album);
    if (!a || photo >= RV_FIELD(a, PhotoAlbum_photo_count, u32))
        return RV_NOT_FOUND;
    int result = page_bind_hooks();
    if (result != RV_OK)
        return result;
    rvx_leave_game();
    NATIVE_CALL(PhotoBrowseService_Attach)(service);
    held = 1;
    f->stock_above = STOCK_SLIDESHOW;
    NATIVE_CALL(PhotoBrowseService_SetAlbum)(service, (int)album);
    NATIVE_CALL(PhotoBrowseService_SetPhoto)(service, (int)photo);
    page_opening = 1;
    u32 slides = rvx_slide_begin(1);
    NATIVE_CALL(SlideshowModel_OpenScreen)(NATIVE_CALL(SlideshowModel_Get)(), 1);
    rvx_slide_end(slides);
    page_opening = 0;
    if (rvx_top_controller() != top)
        return RV_OK;
    page_slideshow_ended(f, 1);
    return RV_NO_MEMORY;
}
