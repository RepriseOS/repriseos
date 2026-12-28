/* SPDX-License-Identifier: GPL-3.0-only */

/* What the two files of the pages library share. */

#pragma once
#include "runtime/ui/menus.h"
#include "runtime/ui/pages.h"
#include "runtime/ui/screens.h"
#include "rv_page.h"

enum { MENU_ROWS = 16 };

struct page_row {
    const struct installed *guest; /* NULL for a declared row or a choice */
    u32 index;
};

struct rvx_page {
    struct rv_page page; /* first: the interface holds this address */
    struct frame *frame;
    const struct screen *skin;
    struct screen canvas;
    uint8_t dead;   /* the interface gave the pages up: waits to close */
    uint8_t center; /* the page saw the press of Select */
    uint8_t begun;  /* the interface got `opened`, before any other of its events */
    uint8_t hidden; /* it got `covered` */
    uint8_t menu[MENU_ROWS], menu_count;
    u32 menu_selected, rows;
    struct page_row entries[];
};

static inline int choices(const struct screen *d)
{
    return d->kind == RV_SCREEN_KIND_CHOICE || d->kind == RV_SCREEN_KIND_MULTI_CHOICE;
}

static inline int message(const struct screen *d)
{
    return d->kind == RV_SCREEN_KIND_DIALOG || d->kind == RV_SCREEN_KIND_PROGRESS ||
           d->kind == RV_SCREEN_KIND_STATUS;
}

/* The entry under the highlight of a list or choice page, NULL for none. */
static inline const struct page_row *highlighted(const struct frame *f)
{
    return f->selected < f->drawn->rows ? f->drawn->entries + f->selected : NULL;
}

/* While the library loads, disk mode owns the disk, the fonts and the stack. */
static inline int pages_busy(void)
{
    void *app = *(void **)ADDR_App;
    return !app || RV_FIELD(app, App_disk_mode_state, uint8_t) != DiskModeState_Idle;
}

/* replace.c */
void page_replace_forget(const Pkg *p);
void page_stand_in_closed(const struct frame *f);
int page_replace_idle(void);
/* What `p` is by the Main menu it replaces (enum rvx_interface_role). */
int page_main_role(const Pkg *p);

/* `p` becomes the interface: RV_OK when a boot after a fault will ask. */
static inline int page_take_interface(const Pkg *p)
{
    const struct rvx_trial_calls *trial = rvx_trial_library(1);
    return trial ? trial->take(p) : RV_NO_MEMORY;
}

/* stock.c */
int page_choose_stock(u32 item);
/* The text of Apple's Settings row `item` that goes to `destination`
 * (SourceDestination_), NULL for none. */
const char *page_stock_text(u32 item, u32 destination);
/* The same of any row of an ITEM table. */
const char *page_row_text(const uint8_t *row, u32 destination);
/* The controller of Apple's Main menu, below every screen. NULL for none. */
void *page_main_menu(void);

/* rows.c */
/* A row of a menu or an indicator changed: the canvas that shows them redraws. */
void rows_changed(void);
int rows_idle(void);

/* content.c */
void page_read_rows(struct frame *f);
u32 page_count(struct frame *f);
/* Brings the struct the interface reads up to date. */
void page_sync(struct frame *f);
/* 1 when the bar moved. */
int page_read_bar(struct frame *f);
