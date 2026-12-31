/* SPDX-License-Identifier: GPL-3.0-only */
#include "page.h"
#include "rv_sites.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

void *rvx_bank = &rvx_bank;
struct installed *rvx_installed;
Pkg *rvx_packages;
struct frame *rvx_top, *rvx_drawing;
const struct context *rvx_origin;
static struct rvx_hook hook;
static int settings[8], redraws, busy, other_task, emptied;
static void (*posted)(void);
static u32 chosen;
static void *acted_on, *origin;
static int canvas, main_menu;

/* Apple's Main and Extras rows: id, visible. */
static struct {
    u32 count;

    struct {
        u32 bytes, kind;
        uint8_t row[MenuRow_bytes];
    } rows[3];
} tables[2];

static u32 table_ids[MENU_SLOTS] = {RES_MainMenu_Items,   RES_MusicMenu_Items,
                                    RES_ExtrasMenu_Items, RES_SettingsMenu_Items,
                                    RES_VideosMenu_Items, RES_PhotosMenu_Items};

const void *osos_resource_get(void *b, u32 t, u32 id, u32 *n)
{
    (void)b;
    (void)t;
    *n = 0;
    return id == table_ids[0] ? &tables[0] : id == table_ids[2] ? &tables[1] : NULL;
}

u32 rvx_menu_table(unsigned s)
{
    return table_ids[s];
}

u32 rvx_menu_anchor(unsigned s)
{
    return s ? RES_ExtrasMenu_Stopwatch_Item : RES_MainMenu_Sleep_Item;
}

u32 core_word_at(const void *p, u32 o)
{
    u32 v;
    memcpy(&v, (const char *)p + o, 4);
    return v;
}

int core_block_at(const void *l, u32 i, struct core_block *o)
{
    const __typeof__(tables[0]) *t = l;
    if (i >= t->count)
        return 0;
    *o = (struct core_block){t->rows[i].row, t->rows[i].bytes, 0};
    return 1;
}

const uint8_t *core_block_with_word(const void *l, u32 o, u32 id, u32 *n)
{
    struct core_block b;
    for (u32 i = 0; core_block_at(l, i, &b); i++)
        if (core_word_at(b.data, o) == id) {
            *n = b.bytes;
            return b.data;
        }
    return NULL;
}

int rvx_get_int(Pkg *p, u32 k)
{
    (void)p;
    return settings[k];
}

const char *page_row_text(const uint8_t *r, u32 d)
{
    (void)r;
    return d == SourceDestination_Title ? "apple" : NULL;
}

static uint32_t plays = MediaKind_Music;
int rvx_plays(uint32_t kinds)
{
    return !kinds || (kinds & plays);
}

u32 rvx_enter(const Pkg *p)
{
    (void)p;
    return 0;
}

void rvx_leave(u32 o)
{
    (void)o;
}

static char shared[16];

const char *rvx_entry_label(const struct menu_entry *e, Pkg *p)
{
    (void)p;
    strcpy(shared, e->label);
    return shared;
}

const char *rvx_setting_label(Pkg *p, uint16_t k)
{
    (void)p;
    strcpy(shared, settings[k] ? "On" : "Off");
    return shared;
}

u32 rvx_copy_text(char *o, u32 n, const char *t)
{
    return (u32)snprintf(o, n, "%s", t);
}

struct frame *rvx_shown(void)
{
    return rvx_top;
}

void rvx_canvas_redraw(struct frame *f)
{
    (void)f;
    redraws++;
}

u32 rvx_next(const void *n, u32 item, u32 v, u32 a, u32 b, u32 c, u32 d)
{
    (void)n;
    (void)a;
    (void)b;
    (void)c;
    (void)d;
    u32 s;
    for (int t = 0; t < 2; t++) {
        uint8_t *r = (uint8_t *)core_block_with_word(&tables[t], MenuRow_id, item, &s);
        if (r)
            r[MenuRow_visible] = (uint8_t)v;
    }
    return 1;
}

int rvx_bind_core(const struct rvx_hook *h)
{
    hook = *h;
    return OK;
}

Pkg *rvx_drawer(const struct frame *f)
{
    return f->ctx.self;
}

void *rvx_top_controller(void)
{
    return &canvas;
}

void *page_main_menu(void)
{
    return &main_menu;
}

u32 rvx_slide_begin(int l)
{
    return (u32)l;
}

void rvx_slide_end(u32 s)
{
    (void)s;
}

int rvx_act(const struct context *c, const struct row *r, const struct pane *p)
{
    (void)r;
    (void)p;
    acted_on = c->controller;
    origin = rvx_origin->controller;
    return OK;
}

int rvx_on_ui_task(void)
{
    return !other_task;
}

void rvx_post_core(enum rvx_core_post place, void (*call)(void))
{
    (void)place;
    posted = call;
}

void rvx_MainMediaMenu_InvalidateLibraryBrowserCache(void *menu)
{
    assert(menu == &main_menu);
    emptied++;
}

int pages_busy(void)
{
    return busy;
}

static int lock_screen;
int rvx_locked(void)
{
    return lock_screen;
}

int rvx_leave_game(void)
{
    return 0;
}

int page_choose_stock(u32 i)
{
    chosen = i;
    return RV_OK;
}

static uint8_t picture[BMap_payload];
static struct cached_bitmap **kept_in;

const void *rvx_cached_bitmap(Pkg *p, struct cached_bitmap **l, const struct bitmap *b,
                              u32 *s)
{
    (void)p;
    (void)s;
    kept_in = l;
    return b->name ? picture : NULL;
}

static void mask(int32_t width, int32_t height)
{
    const int32_t bounds[] = {0, 0, height, width};
    const uint16_t format = BMapFormat_Mask8, depth = 8;
    memcpy(picture + BMap_bounds, bounds, sizeof bounds);
    memcpy(picture + BMap_format, &format, 2);
    memcpy(picture + BMap_depth, &depth, 2);
}

static void apple(int t, u32 id, int visible)
{
    u32 i = tables[t].count++;
    tables[t].rows[i].bytes = MenuRow_bytes;
    memcpy(tables[t].rows[i].row + MenuRow_id, &id, 4);
    tables[t].rows[i].row[MenuRow_visible] = (uint8_t)visible;
}

static void order(const Pkg *self, enum rv_menu menu, const u32 *want)
{
    struct rv_menu_row r = {.size = sizeof r};
    u32 n = 0;
    for (; rows_read(self, menu, n, &r) == RV_OK; n++)
        assert(r.item == want[n]);
    assert(!want[n]);
    for (u32 i = 0; i < n; i++) {
        u32 at = n;
        assert(rows_count(self, menu, want[i], &at) == n && at == i);
    }
    while (n--) {
        assert(rows_read(self, menu, n, &r) == RV_OK);
        assert(r.item == want[n]);
    }
}

static const char *ready(const struct rv_context *c)
{
    (void)c;
    return "1:30";
}

static const char *none(const struct rv_context *c)
{
    (void)c;
    return "";
}

const char *apple_title_of(void *controller)
{
    return controller == &main_menu ? "iPod" : NULL;
}

int main(void)
{
    struct rvx_module module = {0};
    Pkg p = {.id = "one", .state = 2, .modules = &module};
    const Pkg *self = &p;
    struct screen s = {.kind = RV_SCREEN_KIND_CANVAS};
    struct frame f = {.ctx = {.self = &p, .controller = &canvas}, .screen = &s};
    rvx_top = &f;
    apple(0, RES_MainMenu_Music_Item, 1);
    apple(0, RES_MainMenu_Extras_Item, 0);
    apple(0, RES_MainMenu_Sleep_Item, 1);
    apple(1, RES_ExtrasMenu_Clocks_Item, 1);
    apple(1, RES_ExtrasMenu_Stopwatch_Item, 0);
    const u32 M = 1u << RV_MENU_MAIN, X = 1u << RV_MENU_EXTRAS;
    struct menu_entry e[] = {
        {.menus = M | X, .label = "both", .row = {"a", RV_ROW_KIND_ACTION, 0}},
        {.menus = M,
         .after = RES_MainMenu_Extras_Item,
         .label = "hidden anchor",
         .row = {"b", RV_ROW_KIND_SETTING, 2}},
        {.menus = M,
         .shown = 1,
         .label = "switched",
         .row = {"c", RV_ROW_KIND_PUSH, 0}},
        {.menus = M, .label = "hosted", .row = {"d", RV_ROW_KIND_PUSH, 0}},
    };
    struct installed i[4] = {{&i[1], &e[0], &p, 100, NULL, 0},
                             {&i[2], &e[1], &p, 103, NULL, 0},
                             {&i[3], &e[2], NULL, 106, NULL, 0},
                             {NULL, &e[3], &p, 109, &p, 0}};
    rvx_installed = i;

    order(self, RV_MENU_MAIN,
          (u32[]){RES_MainMenu_Music_Item, 103, RES_MainMenu_Sleep_Item, 100, 0});
    settings[1] = 1;
    order(self, RV_MENU_MAIN,
          (u32[]){RES_MainMenu_Music_Item, 103, RES_MainMenu_Sleep_Item, 100, 106, 0});
    i[2].off = 1;
    order(self, RV_MENU_MAIN,
          (u32[]){RES_MainMenu_Music_Item, 103, RES_MainMenu_Sleep_Item, 100, 0});
    assert(rows_select(106) == RV_NOT_FOUND);
    i[2].off = 0;
    order(self, RV_MENU_EXTRAS, (u32[]){RES_ExtrasMenu_Clocks_Item, 100, 0});
    order(self, RV_MENU_MUSIC, (u32[]){0});

    assert(!strcmp(rows_title(RV_MENU_MAIN), "iPod") && !rows_title(RV_MENU_NONE));

    struct rv_menu_row r = {.size = sizeof r};
    assert(rows_read(self, RV_MENU_MAIN, 1, &r) == RV_OK);
    assert(!strcmp(r.label, "hidden anchor") && !strcmp(r.value, "Off") &&
           !strcmp(r.id, "b") && !strcmp(r.extension, "one"));
    assert(rows_read(self, RV_MENU_MAIN, 4, &r) == RV_OK &&
           !strcmp(r.extension, "reprise") && r.opens);
    assert(rows_read(self, RV_MENU_MAIN, 0, &r) == RV_OK && !r.id && !*r.value &&
           !*r.extension);
    /* An interface without a selected row passes -1. */
    assert(rows_read(self, RV_MENU_MAIN, (u32)-1, &r) == RV_NOT_FOUND && !r.item);

    assert(f.reads_rows && hook.site == RV_SITE_MenuItem_SetVisible_branch);
    u32 (*set)(u32, u32, const void *) = (u32 (*)(u32, u32, const void *))hook.handler;
    set(RES_MainMenu_Music_Item, 1, NULL);
    assert(redraws == 0);
    set(RES_MainMenu_Music_Item, 0, NULL);
    assert(redraws == 1);
    set(0x1234, 1, NULL);
    assert(redraws == 1);
    f.covered = 1;
    rows_changed();
    assert(redraws == 1);
    f.covered = 0;
    rvx_drawing = &f;
    rows_changed();
    assert(redraws == 1);
    rvx_drawing = NULL;
    busy = 1;
    assert(rows_select(100) == RV_NOT_READY);
    busy = 0;
    lock_screen = 1;
    assert(rows_select(100) == RV_NOT_READY);
    lock_screen = 0;

    assert(rows_select(100) == RV_OK && acted_on == &main_menu &&
           origin == &canvas);
    assert(rows_select(106) == RV_OK && acted_on == &canvas &&
           !rvx_origin);
    settings[1] = 0;
    assert(rows_select(106) == RV_NOT_FOUND);
    assert(rows_select(109) == RV_NOT_FOUND);
    assert(rows_select(1) == RV_NOT_FOUND);
    assert(rows_select(RES_MainMenu_Music_Item) == RV_NOT_FOUND &&
           !chosen);
    assert(rows_select(RES_ExtrasMenu_Clocks_Item) == RV_OK &&
           chosen == RES_ExtrasMenu_Clocks_Item);
    assert(redraws == 1 && emptied == 1);

    /* A draw that starts at a later row after one went. */
    set(RES_MainMenu_Music_Item, 1, NULL);
    assert(rows_read(self, RV_MENU_MAIN, 1, &r) == RV_OK && r.item == 103);
    rvx_top = NULL; /* Apple's screen is on top */
    set(RES_MainMenu_Music_Item, 0, NULL);
    rvx_top = &f;
    assert(redraws == 2);
    assert(rows_read(self, RV_MENU_MAIN, 1, &r) == RV_OK &&
           r.item == RES_MainMenu_Sleep_Item);

    /* Apple changes a row on another task. */
    other_task = 1;
    set(RES_MainMenu_Music_Item, 1, NULL);
    assert(redraws == 2 && posted == rows_changed);
    other_task = 0;
    posted();
    assert(redraws == 3);
    assert(rows_read(self, RV_MENU_MAIN, 1, &r) == RV_OK && r.item == 103);

    const struct rv_indicator d[] = {{.text = none}, {.text = ready}, {.text = ready}};
    struct rvx_descriptor desc = {d, 3};
    module.desc = &desc;
    rvx_packages = &p;
    struct rv_indicator_info v = {.size = sizeof v};
    for (int again = 0; again < 2; again++) {
        assert(rv_indicator_get((rv_extension_handle)self, 0, &v) == RV_OK && !strcmp(v.text, "1:30") &&
               !v.icon);
        assert(rv_indicator_get((rv_extension_handle)self, 1, &v) == RV_OK);
        assert(rv_indicator_get((rv_extension_handle)self, 2, &v) == RV_NOT_FOUND && !*v.text &&
               v.size == sizeof v);
    }
    assert(rv_indicator_get((rv_extension_handle)self, 1, &v) == RV_OK);
    assert(rv_indicator_get((rv_extension_handle)self, (u32)-1, &v) == RV_NOT_FOUND);

    /* One for podcasts shows with a podcast. */
    const struct rv_indicator kinds[] = {{.text = ready, .kinds = MediaKind_Podcast}};
    desc = (struct rvx_descriptor){kinds, 1};
    assert(rv_indicator_get((rv_extension_handle)self, 0, &v) == RV_NOT_FOUND);
    plays = MediaKind_Podcast;
    assert(rv_indicator_get((rv_extension_handle)self, 0, &v) == RV_OK);

    /* The icon stays with the canvas and has the size Now Playing takes. */
    const struct rv_bitmap icon = {.asset = "icon"};
    const struct rv_indicator with = {.icon = &icon};
    desc = (struct rvx_descriptor){&with, 1};
    mask(32, 14);
    assert(rv_indicator_get((rv_extension_handle)self, 0, &v) == RV_OK && v.icon == picture && !*v.text);
    assert(kept_in == &f.bitmaps);
    struct frame above = {.ctx = {.self = &p}, .screen = &s, .parent = &f};
    rvx_top = &above;
    rvx_drawing = &f;
    assert(rv_indicator_get((rv_extension_handle)self, 0, &v) == RV_OK && kept_in == &f.bitmaps);
    rvx_drawing = NULL;
    assert(rv_indicator_get((rv_extension_handle)self, 0, &v) == RV_OK && kept_in == &above.bitmaps);
    mask(33, 14);
    assert(rv_indicator_get((rv_extension_handle)self, 0, &v) == RV_NOT_FOUND);
    mask(32, 15);
    assert(rv_indicator_get((rv_extension_handle)self, 0, &v) == RV_NOT_FOUND);
    mask(32, 14);
    rvx_top = NULL;
    assert(rv_indicator_get((rv_extension_handle)self, 0, &v) == RV_NOT_FOUND);
    puts("ok");
    return 0;
}
