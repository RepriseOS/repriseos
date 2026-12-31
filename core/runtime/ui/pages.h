/* SPDX-License-Identifier: GPL-3.0-only */
/* What the runtime knows of drawn pages: screens an interface draws (the core
 * library pages). A drawn page is a frame whose `screen` is a canvas and whose
 * `page` keeps the declaration. */
#pragma once
#include "osos-2.0.5.h"
#include "screen.h"

struct rvx_page;

enum rvx_page_event {
    RVX_PAGE_OPENED,
    RVX_PAGE_SETTLED,
    RVX_PAGE_CLOSED,
    RVX_PAGE_RELEASED,
};

struct rvx_pages_calls {
    /* Makes `f`, whose declaration is valid, a drawn page when an interface
     * draws its kind. It stays as it is without memory. */
    void (*wrap)(struct frame *f);
    /* `f` has its controller: reads the rows and places the highlight. */
    void (*start)(struct frame *f);
    /* The interface's callback, after the page's own. */
    void (*event)(struct frame *f, enum rvx_page_event);
    /* Reads the rows and values again and redraws the page when it shows. */
    void (*refresh)(struct frame *f);
    u32 (*count)(struct frame *f);
    /* The progress timer's turn for `f` on top. */
    void (*progress)(struct frame *f);
    /* `f` takes its layout for itself: a page that slides out on it lets go. */
    void (*take_layout)(const struct frame *f);
    /* Whether the page only waits to close. */
    int (*dead)(const struct frame *f);
    void (*free)(struct frame *f);
    /* The interface's cached pictures go, after a theme change. */
    void (*forget_bitmaps)(void);
    /* A row of one of Apple's menus or an indicator changed. */
    void (*rows_changed)(void);
    /* `f`, which stood in for one of Apple's screens, is off the stack. */
    void (*stand_in_closed)(const struct frame *f);
    int (*role)(const Pkg *p); /* enum rvx_interface_role */
    /* The frame that draws the screen of Apple's on top, such as the lock screen. NULL
     * for Apple's picture. */
    struct frame *(*drawn_frame)(void);
    /* After every UI pass: that screen redraws when it changed. */
    void (*drawn_pass)(void);
    /* The interface that drew that screen, NULL for none. Reads memory only. */
    const Pkg *(*drawn_drawer)(void);
    /* The slideshow that `f` opened is over: `f` shows again, or it leaves. */
    void (*slideshow_ended)(struct frame *f, int leaves);
    /* The canvases of `p` for Apple's screens (RV_BINDINGS), at the start. */
    void (*bind_places)(Pkg *p);
    /* What the canvas `f` in place of one of Apple's screens left of its input. 1 when it
     * did something. */
    int (*view_input)(struct frame *f, const struct input *in);
};
/* The calls of the library, NULL while it is not loaded (library.c). A frame
 * with a `page` keeps the library loaded. */
const struct rvx_pages_calls *rvx_pages_library(void);

/* The declaration of the screen `f` shows, also behind a drawn page. */
static inline const struct screen *rvx_page_of(const struct frame *f)
{
    return f->page ? f->page : f->screen;
}

/* The extension whose code draws canvas `f`. */
static inline Pkg *rvx_drawer(const struct frame *f)
{
    return f->page ? f->drawer : f->ctx.self;
}

/* While the library loads, disk mode owns the disk, the fonts and the stack. */
static inline int pages_busy(void)
{
    void *app = *(void **)ADDR_App;
    return !app || RV_FIELD(app, App_disk_mode_state, uint8_t) != DiskModeState_Idle;
}
