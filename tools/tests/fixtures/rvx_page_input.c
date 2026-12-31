/* SPDX-License-Identifier: GPL-3.0-only */
/* What a drawn page and its interface get of wheel motion and of a held Menu. */
#include <assert.h>
#include <stdlib.h>
/* The firmware's addresses fit 32 bits, the host's do not. */
#pragma GCC diagnostic ignored "-Wpragmas"
#pragma GCC diagnostic ignored "-Wunknown-warning-option"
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
#undef _Static_assert
static uint8_t app_block[App_disk_mode_state + 1];
static void *host_app = app_block;
static int clicks;
static void click(void) { clicks++; }
#undef ADDR_App
#define ADDR_App &host_app
#undef ADDR_Clicker_PlayClick
#define ADDR_Clicker_PlayClick click
#undef NATIVE_CALL
#define NATIVE_CALL(name) name
#define osos_import_alloc(bytes) calloc(1, bytes)
#define osos_import_free free
/* The host's linker has other section names. */
#define section(name) unused
#include "../../../core/runtime/libraries/pages/pages.c"

struct frame *rvx_top, *rvx_closing, *rvx_drawing;
struct installed *rvx_installed;
struct cached_bitmap *rvx_interface_bitmaps;
const struct context *rvx_origin;
const struct rvx_library_export rvx_library_exports[1];
static int pops;

struct frame *rvx_shown(void) { return rvx_top; }
struct frame *rvx_frame_of(void *c)
{
    return rvx_top && rvx_top->ctx.controller == c ? rvx_top : NULL;
}
void rvx_pop_frame(struct frame *f) { (void)f, pops++; }
u32 page_count(struct frame *f)
{
    unsigned kind = f->page->kind;
    return kind == RV_SCREEN_KIND_LIST || kind == RV_SCREEN_KIND_SLIDER ? 3 : 0;
}

/* What the rest of pages.c calls. */
struct frame *page_drawn_frame(void) { return NULL; }
void page_drawn_pass(void) {}
const Pkg *page_drawn_drawer(void) { return NULL; }
void page_drawn_forget_bitmaps(void) {}
void page_drawn_give_up(void) {}
void page_slideshow_ended(struct frame *f, int leaves) { (void)f, (void)leaves; }
int page_choose_stock(u32 item) { (void)item; return 0; }
void page_read_rows(struct frame *f) { (void)f; }
int page_read_bar(struct frame *f) { (void)f; return 0; }
void page_sync(struct frame *f) { (void)f; }
const struct screen page_apple_list, page_apple_question, page_apple_text,
    page_apple_alarm = {.id = "alarm", .kind = RV_SCREEN_KIND_DIALOG},
    page_apple_brightness = {.id = "brightness", .kind = RV_SCREEN_KIND_SLIDER},
    page_apple_limit = {.id = "volume-limit", .kind = RV_SCREEN_KIND_SLIDER};
static int slid, slider_selects, slider_buttons;
int page_slider_move(const struct frame *f, int steps) { (void)f; slid += steps; return 1; }
void page_slider_select(struct frame *f) { (void)f, slider_selects++; }
int page_slider_button(struct frame *f, const struct input *in)
{
    (void)f, slider_buttons++;
    return in->button == RV_BUTTON_MENU;
}
int page_apple_button(struct frame *f, const struct input *in) { (void)f, (void)in; return 0; }
void page_apple_covered(struct frame *f) { (void)f; }
void page_apple_uncovered(struct frame *f) { (void)f; }
static int selects;
void page_apple_select(struct frame *f) { (void)f, selects++; }
const char *page_text_id(void *c) { (void)c; return "about"; }
void page_text_read(struct frame *f) { (void)f; }
void page_text_free(struct frame *f) { (void)f; }
static u32 followed;
void page_note_follow(struct frame *f, u32 chosen) { (void)f, followed = chosen + 1; }
int page_notes_idle(void) { return 1; }
int page_bind_hooks(void) { return 1; }
int page_replace_forget(const Pkg *p) { (void)p; return 0; }
void page_bind_places(Pkg *p) { (void)p; }
int page_view_input(struct frame *f, const struct input *in) { (void)f, (void)in; return 0; }
void page_stand_in_closed(const struct frame *f) { (void)f; }
int page_replace_idle(void) { return 1; }
void rows_changed(void) {}
int rows_idle(void) { return 1; }
int page_main_role(const Pkg *p) { (void)p; return RVX_INTERFACE_NONE; }
static int take(const Pkg *p) { (void)p; return RV_OK; }
static const struct rvx_trial_calls trial_calls = {.take = take};
const struct rvx_trial_calls *rvx_trial_library(int load) { (void)load; return &trial_calls; }
const char *(rv_page_text)(const struct rv_page *p, enum rv_page_text t)
{
    (void)p, (void)t;
    return "";
}
int rvx_act(const struct context *c, const struct row *r, const struct pane *p)
{
    (void)c, (void)r, (void)p;
    return 0;
}
int rvx_menu_action(void *c, const char *a, uint32_t n, int s)
{
    (void)c, (void)a, (void)n, (void)s;
    return 0;
}
const char *rvx_paragraph_text(struct frame *f, u32 i) { (void)f, (void)i; return ""; }
void rvx_want_glyphs(unsigned font, const char *text) { (void)font, (void)text; }
int rvx_build_wanted_glyphs(void) { return 0; }
int(rv_page_row)(const struct rv_page *p, uint32_t i, struct rv_page_row *row)
{
    (void)p, (void)i, (void)row;
    return RV_NOT_FOUND;
}
void rvx_canvas_redraw(struct frame *f) { (void)f; }
void rvx_clear_cached_bitmaps(struct cached_bitmap **l) { (void)l; }
void rvx_forget_missing_bitmaps(struct cached_bitmap **l) { (void)l; }
void rvx_count_alloc(Pkg *p, u32 bytes) { (void)p, (void)bytes; }
void rvx_count_free(Pkg *p, u32 bytes) { (void)p, (void)bytes; }
u32 rvx_enter(const Pkg *p) { (void)p; return 0; }
void rvx_leave(u32 outer) { (void)outer; }
int32_t rvx_get_int(Pkg *p, uint16_t k) { (void)p, (void)k; return 0; }
int rvx_set_int(Pkg *p, uint16_t k, int32_t v) { (void)p, (void)k, (void)v; return 0; }
void rvx_pop_later(struct frame *f) { (void)f; }
int rvx_slide(struct frame *f, int steps) { (void)f, (void)steps; return 0; }

static int answer, seen, page_seen;
static struct input last, page_last;

static void draw_page(const struct context *c, int w, int h) { (void)c, (void)w, (void)h; }
static int interface_input(const struct context *ctx, const struct input *in)
{
    (void)ctx;
    seen++;
    last = *in;
    return answer;
}
static int status_input(const struct context *ctx, const struct input *in)
{
    (void)ctx;
    page_seen++;
    page_last = *in;
    return 0;
}

static int slower(const struct context *ctx, const char *below, struct rv_move *move)
{
    const struct rv_page *page = ctx->arg;
    assert(!__builtin_strcmp(page->screen, "list") && !__builtin_strcmp(below, "below"));
    move->ms *= 2;
    return RV_TRANSITION_PARALLAX;
}

static struct screen skins[] = {{.id = "page",
                                 .kind = RV_SCREEN_KIND_CANVAS,
                                 .transition = RV_TRANSITION_INSTANT,
                                 .canvas = {.draw = draw_page,
                                            .input = interface_input,
                                            .wheel_motion = 1,
                                            .menu_long_press = 1}}};
static struct row rows[3];
static const struct context_row held[1];
static Pkg own;

/* `page` drawn by the interface, as rvx_present makes it. */
static void open_page(struct frame *f, const struct screen *page)
{
    *f = (struct frame){.screen = page, .ctx = {.self = &own, .controller = f}};
    rvx_top = NULL;
    wrap(f);
    assert(f->page == page && f->screen == &f->drawn->canvas);
    rvx_top = f;
}

static int send(struct frame *f, struct input in)
{
    seen = page_seen = clicks = 0;
    return f->screen->canvas.input(&f->ctx, &in);
}

int main(void)
{
    static const struct screen list = {.id = "list",
                                       .kind = RV_SCREEN_KIND_LIST,
                                       .context_rows = held,
                                       .context_count = 1,
                                       .list = {.rows = rows, .count = 3}};
    static const struct screen status = {.id = "status",
                                         .kind = RV_SCREEN_KIND_STATUS,
                                         .status = {.input = status_input}};
    static const struct screen note = {.id = "text", .kind = RV_SCREEN_KIND_TEXT};
    const struct input lift = {.kind = RV_INPUT_KIND_WHEEL};
    const struct input creep = {.kind = RV_INPUT_KIND_WHEEL, .motion = 2, .touched = 1};
    const struct input step = {
        .kind = RV_INPUT_KIND_WHEEL, .delta = 1, .motion = 5, .touched = 1};
    const struct input menu = {.kind = RV_INPUT_KIND_LONG_PRESS, .button = RV_BUTTON_MENU};
    static struct frame f;
    static struct rvx_module module;
    static struct rvx_descriptor descriptor;
    descriptor.screens = (const void *)skins;
    descriptor.screen_count = 1;
    module.desc = &descriptor;
    own.modules = &module;
    app_block[App_disk_mode_state] = DiskModeState_Idle;
    assert(rv_interface_set((rv_extension_handle)&own, "page", RV_PAGES_ALL) == RV_OK);

    open_page(&f, &list);
    assert(f.screen->transition == RV_TRANSITION_INSTANT);
    assert(f.screen->canvas.wheel_motion && f.screen->canvas.menu_long_press);
    /* The interface sees every event; only a whole step moves the highlight. */
    assert(send(&f, creep) && seen == 1 && last.motion == 2 && last.touched);
    assert(send(&f, lift) && seen == 1 && !f.selected && !clicks);
    assert(send(&f, step) && f.selected == 1 && clicks == 1);
    /* A held Menu the interface leaves goes to Apple, with the page's menu open too. */
    assert(!send(&f, menu) && seen == 1);
    f.selected = 0;
    open_menu(&f);
    assert(f.drawn->menu_count == 1);
    assert(!send(&f, menu) && !pops);
    answer = 1;
    assert(send(&f, menu) == 1 && !pops);
    answer = 0;
    free_page(&f);

    /* A status screen's own input gets what the stock screen gives it. */
    open_page(&f, &status);
    assert(send(&f, creep) && seen == 1 && !page_seen);
    assert(send(&f, lift) && seen == 1 && !page_seen);
    assert(!send(&f, menu) && seen == 1 && !page_seen);
    assert(send(&f, step) && seen == 1 && page_seen == 1);
    assert(page_last.delta == 1 && !page_last.motion && !page_last.touched);
    assert(last.motion == 5 && last.touched);
    free_page(&f);

    /* The links of a note are a menu on its page: the wheel moves in it and the text stays.
     * Cancel is below the last one. */
    const struct input press = {.kind = RV_INPUT_KIND_PRESS, .button = RV_BUTTON_CENTER},
                       release = {.kind = RV_INPUT_KIND_RELEASE,
                                  .button = RV_BUTTON_CENTER};
    f = (struct frame){0};
    open_page(&f, &list);
    f.page = &note;
    f.drawn->page.scroll_max = 100;
    f.drawn->menu_count = 300;
    f.drawn->menu_selected = 298;
    send(&f, step);
    assert(f.drawn->menu_selected == 299 && !f.drawn->page.scroll && clicks == 1);
    f.page = &page_apple_text;
    send(&f, press);
    send(&f, release);
    assert(followed == 300 && !f.drawn->menu_count);
    f.drawn->menu_count = 2;
    f.drawn->menu_selected = 2;
    followed = 0;
    send(&f, press);
    send(&f, release);
    assert(!followed && !f.drawn->menu_count);
    f.page = &note;
    send(&f, step);
    assert(f.drawn->page.scroll == SCROLL_STEP);
    free_page(&f);

    /* An interface that keeps every event does not keep the answers of an alarm. */
    f = (struct frame){0};
    open_page(&f, &page_apple_alarm);
    assert(f.drawn->page.screen == page_apple_alarm.id);
    answer = 1;
    assert(send(&f, step) && seen == 1);
    assert(send(&f, press) && !seen);
    assert(send(&f, release) && !seen && selects == 1);
    const struct input held = {.kind = RV_INPUT_KIND_LONG_PRESS, .button = RV_BUTTON_CENTER};
    assert(send(&f, held) && selects == 1); /* pressed on another screen */
    assert(send(&f, press) && send(&f, held) && !seen && selects == 2);
    assert(!send(&f, menu) && !seen);
    assert(send(&f, (struct input){.kind = RV_INPUT_KIND_PRESS, .button = RV_BUTTON_NEXT}) &&
           seen == 1);
    answer = 0;
    free_page(&f);

    /* Apple's sliders move and close by code of their own. */
    f = (struct frame){0};
    open_page(&f, &page_apple_limit);
    clicks = 0;
    send(&f, (struct input){.kind = RV_INPUT_KIND_WHEEL, .delta = 3});
    assert(slid == 3 && clicks == 1);
    send(&f, (struct input){.kind = RV_INPUT_KIND_PRESS, .button = RV_BUTTON_PREVIOUS});
    assert(slid == 2 && slider_buttons == 1);
    const struct input leaves = {.kind = RV_INPUT_KIND_RELEASE, .button = RV_BUTTON_MENU};
    assert(send(&f, leaves) && slider_buttons == 2);
    send(&f, press);
    send(&f, release);
    assert(slider_selects == 1);
    free_page(&f);

    /* Any other transition of the page canvas slides. */
    skins[0].transition = RV_TRANSITION_REVEAL;
    open_page(&f, &list);
    assert(f.screen->transition == RV_TRANSITION_SLIDE);
    free_page(&f);

    /* A page moves as the page canvas declares, or as it answers for the page. */
    static const struct rv_move cover = {.from = RV_EDGE_LEFT, .ms = 400};
    skins[0].transition = RV_TRANSITION_COVER;
    skins[0].move = &cover;
    skins[0].transition_over = slower;
    open_page(&f, &list);
    assert(f.screen->transition == RV_TRANSITION_COVER && f.screen->move == &cover);
    struct rv_move move = cover;
    assert(f.screen->transition_over(&f.ctx, "below", &move) == RV_TRANSITION_PARALLAX);
    assert(move.from == RV_EDGE_LEFT && move.ms == 800);
    free_page(&f);
    return 0;
}
