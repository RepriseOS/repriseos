/* SPDX-License-Identifier: GPL-3.0-only */
/* The part of the runtime that rows.c reads, for the host. */
#pragma once
#include "osos-2.0.5.h"
#include "rv_interface.h"
#include <stddef.h>
#include <stdint.h>

typedef uint32_t u32;
typedef struct rvx_package Pkg;

enum { OK = RV_OK, MENU_SLOTS = 6 };

#define MENU_SLOT(menu) ((menu) == RV_MENU_PHOTOS ? 5u : (unsigned)(menu) - 1)
#define SLOT_BIT(slot) (1u << ((slot) == 5 ? (unsigned)RV_MENU_PHOTOS : (slot) + 1))
#define MENU_TABLES (0x3eu | 1u << RV_MENU_PHOTOS)

struct context {
    Pkg *self;
    void *controller;
    int row;
};

struct bitmap {
    const char *name;
};
struct cached_bitmap;
struct pane;

struct row {
    const char *id;
    uint8_t kind;
    uint16_t key;
};

struct menu_entry {
    u32 menus, after;
    uint16_t shown;
    struct row row;
    const struct pane *pane;
    const char *label;
};

struct installed {
    struct installed *next;
    const struct menu_entry *entry;
    Pkg *pkg;
    u32 item;
    Pkg *host;
    uint8_t off;
};

int rvx_get_int(Pkg *, u32);
static inline int rvx_entry_on(const struct installed *i)
{
    return !i->off && (!i->entry->shown || rvx_get_int(i->pkg, i->entry->shown));
}

struct screen {
    uint8_t kind;
};

struct frame {
    struct frame *parent;
    struct context ctx;
    const struct screen *screen;
    struct cached_bitmap *bitmaps;
    uint8_t reads_rows, covered, leaving;
};

struct rvx_descriptor {
    const void *indicators;
    u32 indicator_count;
};

struct rvx_module {
    const struct rvx_descriptor *desc;
    int loading;
};

struct rvx_package {
    Pkg *next;
    struct rvx_module *modules;
    u32 state;
    char id[33];
};

struct rvx_hook {
    u32 site;
    uintptr_t handler;
    int priority, mode, module;
};

struct core_block {
    const uint8_t *data;
    u32 bytes, kind;
};

#undef RV_FIELD
#define RV_FIELD(p, o, t) (*(t *)((uint8_t *)(p) + (o)))
extern void *rvx_bank;
extern struct installed *rvx_installed;
extern Pkg *rvx_packages;
extern struct frame *rvx_top, *rvx_drawing;
extern const struct context *rvx_origin;
int rvx_plays(uint32_t kinds);
const void *osos_resource_get(void *, u32, u32, u32 *);
u32 rvx_menu_table(unsigned), rvx_menu_anchor(unsigned);
const uint8_t *core_block_with_word(const void *, u32, u32, u32 *);
int core_block_at(const void *, u32, struct core_block *);
u32 core_word_at(const void *, u32);
int rvx_get_int(Pkg *, u32);
const char *page_row_text(const uint8_t *, u32);
u32 rvx_enter(const Pkg *);
void rvx_leave(u32);
const char *rvx_entry_label(const struct menu_entry *, Pkg *);
const char *rvx_setting_label(Pkg *, uint16_t);
u32 rvx_copy_text(char *, u32, const char *);
struct frame *rvx_shown(void);
void rvx_canvas_redraw(struct frame *);
u32 rvx_next(const void *, u32, u32, u32, u32, u32, u32);
int rvx_bind_core(const struct rvx_hook *);
Pkg *rvx_drawer(const struct frame *);
void *rvx_top_controller(void), *page_main_menu(void);
u32 rvx_slide_begin(int);
void rvx_slide_end(u32);
int rvx_act(const struct context *, const struct row *, const struct pane *);
int pages_busy(void), rvx_locked(void), rvx_leave_game(void), page_choose_stock(u32);
const void *rvx_cached_bitmap(Pkg *, struct cached_bitmap **, const struct bitmap *,
                              u32 *);
#define NATIVE_CALL(name) rvx_##name
void rvx_MainMediaMenu_InvalidateLibraryBrowserCache(void *menu);
int rvx_on_ui_task(void);

enum rvx_core_post { RVX_CORE_POST_ROWS };

void rvx_post_core(enum rvx_core_post place, void (*call)(void));
void rows_changed(void);
int rows_idle(void);
u32 rows_count(const Pkg *, enum rv_menu, u32 item, u32 *index);
int rows_read(const Pkg *, enum rv_menu, u32 index, struct rv_menu_row *);
int rows_select(u32 item);
const char *rows_title(enum rv_menu), *apple_title_of(void *);
