/* SPDX-License-Identifier: GPL-3.0-only */

/* Drawn pages: one extension draws the screens of the others (rv_interface.h). A
 * drawn page is a canvas frame. f->page keeps the page's declaration, f->screen
 * is the canvas below, whose callbacks end in the interface's.
 *
 * The page keeps the rows it shows, declared and hosted ones: Apple's list,
 * which stock pages ask, does not exist for it. They are read when the page
 * opens, on a refresh and when a setting changes, never in a draw. */

#include "page.h"

enum { SCROLL_STEP = 16 };

static Pkg *holder;
static const struct screen *skin;
static u32 drawn_kinds;

static struct frame *frame_of(const struct context *ctx)
{
    return (struct frame *)((uintptr_t)ctx - __builtin_offsetof(struct frame, ctx));
}

static int alive(const struct frame *f, void *controller)
{
    return rvx_frame_of(controller) == f && !f->leaving && !f->ctx.leaving &&
           !f->drawn->dead;
}

/* Pictures that did not load get another try. */
static void forget_missing(struct frame *f)
{
    rvx_forget_missing_bitmaps(&f->bitmaps);
    rvx_forget_missing_bitmaps(&rvx_interface_bitmaps);
}

void page_redraw(struct frame *f)
{
    if (f == rvx_shown() && !f->covered)
        rvx_canvas_redraw(f);
}

const Pkg *page_interface(void)
{
    return holder;
}

void page_want(const char *text)
{
    rvx_want_glyphs(RV_FONT_TITLE, text);
    rvx_want_glyphs(RV_FONT_TEXT, text);
}

/* The rows around the highlighted one. */
static void want_rows(struct frame *f)
{
    enum { ROWS = 9 };
    u32 count = page_count(f), first = f->selected > ROWS ? f->selected - ROWS : 0;
    struct rv_page_row row = {.size = sizeof row};
    for (u32 i = first; i < count && i < f->selected + ROWS; i++)
        if (rv_page_row(&f->drawn->page, i, &row) == RV_OK) {
            page_want(row.label);
            page_want(row.value);
        }
    (void)rvx_build_wanted_glyphs();
}

/* The first draw then has the characters of a text that is in no text pool. */
void page_build_glyphs(struct frame *f)
{
    if (f->page == &page_apple_text)
        page_text_read(f);
    if (rvx_drawing)
        return;
    if (f->page->kind == RV_SCREEN_KIND_TEXT && f->page != &page_apple_text)
        for (u32 i = 0; i < f->page->text.count; i++)
            page_want(rvx_paragraph_text(f, i));
    if (message(f->page)) {
        page_want(rv_page_text(&f->drawn->page, RV_PAGE_TEXT_MESSAGE));
        page_want(rv_page_text(&f->drawn->page, RV_PAGE_TEXT_DETAIL));
    }
    (void)rvx_build_wanted_glyphs();
}

/* The long-press menu. */

static struct context menu_context(struct frame *f)
{
    struct context ctx = f->ctx;
    const struct page_row *e = highlighted(f);
    ctx.row = f->page->kind != RV_SCREEN_KIND_LIST ? (int32_t)f->selected
              : e && !e->guest                     ? (int32_t)e->index
                                                   : -1;
    return ctx;
}

static void open_menu(struct frame *f)
{
    struct rvx_page *p = f->drawn;
    const struct screen *d = f->page;
    if (p->menu_count || !d->context_count || !core_lists_kind(d->kind) ||
        f->selected >= page_count(f))
        return;
    struct context ctx = menu_context(f);
    u32 n = 0;
    for (u32 i = 0; i < d->context_count && i < MENU_ROWS; i++) {
        ctx.data = d->context_rows[i].row.data;
        if (!d->context_rows[i].available || d->context_rows[i].available(&ctx))
            p->menu[n++] = (uint8_t)i;
    }
    p->menu_count = (uint16_t)n;
    p->menu_selected = 0;
    page_redraw(f);
}

static void act_menu(struct frame *f)
{
    struct rvx_page *p = f->drawn;
    u32 chosen = p->menu_selected, rows = p->menu_count;
    p->menu_count = 0;
    page_redraw(f);
    if (chosen >= rows)
        return;
    if (f->page == &page_apple_text) {
        page_note_follow(f, chosen);
        return;
    }
    struct context ctx = menu_context(f);
    ctx.list = f->ctx.controller;
    const struct context *prior = rvx_origin;
    rvx_origin = &ctx;
    rvx_act(&ctx, &f->page->context_rows[p->menu[chosen]].row, NULL);
    rvx_origin = prior;
}

/* Input. */

static void act(struct frame *f)
{
    const struct screen *d = f->page;
    const struct page_row *e = highlighted(f);
    void *controller = f->ctx.controller;
    if (page_is_apple(d) && (d == &page_apple_text || !page_count(f))) {
        page_apple_select(f);
    } else if (d->kind == RV_SCREEN_KIND_DYNAMIC_LIST) {
        if (f->selected < page_count(f) && d->dynamic.select &&
            d->dynamic.select(&f->ctx, f->selected) && alive(f, controller))
            rvx_pop_frame(f);
    } else if (d->kind == RV_SCREEN_KIND_DIALOG) {
        if ((!d->dialog.chosen || d->dialog.chosen(&f->ctx, f->selected)) &&
            alive(f, controller))
            rvx_pop_frame(f);
    } else if (page_is_slider(d)) {
        page_slider_select(f);
    } else if (d->kind == RV_SCREEN_KIND_SLIDER) {
        rvx_pop_frame(f);
    } else if (e && e->guest) {
        rvx_menu_action(controller, e->guest->action, 0, 0);
    } else if (e && d->kind == RV_SCREEN_KIND_LIST &&
               d->list.rows[e->index].kind == RV_ROW_KIND_STOCK) {
        page_choose_stock(d->list.rows[e->index].stock);
    } else if (e && d->kind == RV_SCREEN_KIND_LIST) {
        rvx_act(&f->ctx, d->list.rows + e->index,
                d->list.panes ? d->list.panes + e->index : NULL);
    } else if (e && d->kind == RV_SCREEN_KIND_CHOICE) {
        rvx_set_int(f->ctx.self, d->choice.key, (int32_t)e->index);
        if (alive(f, controller))
            rvx_pop_frame(f);
    } else if (e) {
        rvx_set_int(f->ctx.self, d->choice.key,
                    rvx_get_int(f->ctx.self, d->choice.key) ^
                        (int32_t)(1u << e->index));
    }
    if (alive(f, controller))
        page_redraw(f);
}

static int32_t clamped(int32_t value, int32_t last)
{
    return value < 0 || last < 0 ? 0 : value > last ? last : value;
}

static int slide(struct frame *f, int steps)
{
    return page_is_slider(f->page) ? page_slider_move(f, steps) : rvx_slide(f, steps);
}

static void turn(struct frame *f, int steps)
{
    struct rvx_page *p = f->drawn;
    int moved;
    if (f->page->kind == RV_SCREEN_KIND_TEXT && !p->menu_count) {
        p->page.scroll =
            clamped(p->page.scroll + steps * SCROLL_STEP, p->page.scroll_max);
        page_redraw(f);
        return;
    }
    if (p->menu_count) {
        u32 to = (u32)clamped((int32_t)p->menu_selected + steps, p->menu_count);
        moved = to != p->menu_selected;
        p->menu_selected = to;
    } else if (f->page->kind == RV_SCREEN_KIND_SLIDER) {
        moved = slide(f, steps);
    } else {
        u32 to = (u32)clamped((int32_t)f->selected + steps, (int32_t)page_count(f) - 1);
        moved = to != f->selected;
        f->selected = to;
    }
    if (!moved)
        return;
    ((void (*)(void))ADDR_Clicker_PlayClick)();
    page_redraw(f);
}

/* What the interface left: as the stock screen of the kind does. */
static int stock_input(struct frame *f, const struct input *in)
{
    struct rvx_page *p = f->drawn;
    const struct screen *d = f->page;
    if (in->kind == RV_INPUT_KIND_WHEEL) {
        if (in->delta)
            turn(f, in->delta);
        return 1;
    }
    if (in->button == RV_BUTTON_CENTER) {
        int press = p->center;
        p->center = in->kind == RV_INPUT_KIND_PRESS;
        /* No release follows a long press. It answers an alarm too. */
        int held = in->kind == RV_INPUT_KIND_LONG_PRESS;
        if (press && held && d != &page_apple_alarm)
            open_menu(f);
        else if (press && (held || in->kind == RV_INPUT_KIND_RELEASE))
            (p->menu_count ? act_menu : act)(f);
        return 1;
    }
    if (page_is_apple(d) && (!p->menu_count || in->kind == RV_INPUT_KIND_LONG_PRESS) &&
        (page_is_slider(d) ? page_slider_button : page_apple_button)(f, in))
        return 1;
    if (in->button == RV_BUTTON_MENU && in->kind == RV_INPUT_KIND_LONG_PRESS)
        return 0;
    if (p->menu_count && in->button == RV_BUTTON_MENU) {
        if (in->kind == RV_INPUT_KIND_RELEASE) {
            p->menu_count = 0;
            page_redraw(f);
        }
        return 1;
    }
    if (d->kind == RV_SCREEN_KIND_PROGRESS) {
        void *controller = f->ctx.controller;
        if (in->button == RV_BUTTON_MENU && in->kind == RV_INPUT_KIND_RELEASE &&
            d->progress.cancel && d->progress.cancel(&f->ctx) && alive(f, controller))
            rvx_pop_frame(f);
        return 1;
    }
    if (d->kind == RV_SCREEN_KIND_SLIDER && !p->menu_count &&
        (in->button == RV_BUTTON_PREVIOUS || in->button == RV_BUTTON_NEXT) &&
        in->kind != RV_INPUT_KIND_LONG_PRESS) {
        if (in->kind == RV_INPUT_KIND_PRESS &&
            slide(f, in->button == RV_BUTTON_NEXT ? 1 : -1))
            page_redraw(f);
        return 1;
    }
    return 0;
}

/* The canvas's callbacks. The interface's code runs under its own name, so a
 * crash in a service it calls counts to it. */

static struct context interface_context(struct frame *f)
{
    if (!f->released && !f->ctx.leaving)
        page_sync(f);
    return (struct context){.self = f->drawer,
                            .controller = f->ctx.controller,
                            .arg = &f->drawn->page,
                            .row = -1,
                            .leaving = f->ctx.leaving};
}

static void draw(const struct context *ctx, int width, int height)
{
    struct frame *f = frame_of(ctx);
    if (f->drawn->dead || f->released)
        return;
    struct context own = interface_context(f);
    u32 outer = rvx_enter(f->drawer);
    f->drawn->skin->canvas.draw(&own, width, height);
    rvx_leave(outer);
}

/* What only a canvas with wheel_motion or menu_long_press gets. */
static int interface_only(const struct input *in)
{
    return (in->kind == RV_INPUT_KIND_WHEEL && !in->delta) ||
           (in->kind == RV_INPUT_KIND_LONG_PRESS && in->button == RV_BUTTON_MENU);
}

static int input(const struct context *ctx, const struct input *in)
{
    struct frame *f = frame_of(ctx);
    void *controller = ctx->controller;
    if (f->drawn->dead)
        return 1;
    if (f->page->kind == RV_SCREEN_KIND_STATUS && f->page->status.input &&
        in->kind != RV_INPUT_KIND_HOLD_SWITCH && !interface_only(in)) {
        /* The same event as on the stock screen. */
        struct input plain = {.kind = in->kind, .button = in->button, .delta = in->delta};
        if (f->page->status.input(&f->ctx, &plain))
            return 1;
    }
    if (!alive(f, controller))
        return 1;
    const struct screen *s = f->drawn->skin;
    int asked = s->canvas.menu_long_press || in->button != RV_BUTTON_MENU ||
                in->kind != RV_INPUT_KIND_LONG_PRESS;
    if (s->canvas.input && asked && !page_keeps_button(f, in)) {
        struct context own = interface_context(f);
        u32 outer = rvx_enter(f->drawer);
        int consumed = s->canvas.input(&own, in);
        rvx_leave(outer);
        if (consumed || !alive(f, controller)) {
            if (rvx_frame_of(controller) == f && in->button == RV_BUTTON_CENTER)
                f->drawn->center = 0;
            return 1;
        }
    }
    return in->kind == RV_INPUT_KIND_HOLD_SWITCH ? 0 : stock_input(f, in);
}

static void call(struct frame *f, void (*callback)(const struct context *))
{
    if (!callback)
        return;
    struct context own = interface_context(f);
    u32 outer = rvx_enter(f->drawer);
    callback(&own);
    rvx_leave(outer);
}

static void covered(const struct context *ctx)
{
    struct frame *f = frame_of(ctx);
    struct rvx_page *p = f->drawn;
    p->center = 0;
    if (!p->begun || p->hidden)
        return;
    p->hidden = 1;
    p->taken = 0;
    if (page_is_apple(f->page))
        page_apple_covered(f);
    call(f, p->skin->canvas.covered);
}

static void uncovered(const struct context *ctx)
{
    struct frame *f = frame_of(ctx);
    struct rvx_page *p = f->drawn;
    forget_missing(f);
    if (!p->hidden)
        return;
    p->hidden = 0;
    if (page_is_apple(f->page))
        page_apple_uncovered(f);
    call(f, p->skin->canvas.uncovered);
}

/* The page is not started: it has no rows and no controller. */
static int transition_over(const struct context *ctx, const char *below,
                           struct rv_move *move)
{
    struct frame *f = frame_of(ctx);
    struct context own = {.self = f->drawer, .arg = &f->drawn->page, .row = -1};
    u32 outer = rvx_enter(f->drawer);
    int chosen = f->drawn->skin->transition_over(&own, below, move);
    rvx_leave(outer);
    return chosen;
}

static void tick(const struct context *ctx, u32 elapsed)
{
    struct frame *f = frame_of(ctx);
    if (f->drawn->dead)
        return;
    struct context own = interface_context(f);
    u32 outer = rvx_enter(f->drawer);
    f->drawn->skin->canvas.tick(&own, elapsed);
    rvx_leave(outer);
}

/* What the runtime calls. */

/* The canvas layouts drawn pages take in turn: a page and the one it slides
 * over never share one. Full-screen canvases have their own two. */
static const char *layout_name(int full)
{
    static const char *const names[2][2] = {{"~page0", "~page1"}, {"~full0", "~full1"}};
    const struct frame *f = rvx_top;
    while (f && !f->page)
        f = f->parent;
    return names[full][f && f->screen->id == names[full][0]];
}

static void wrap(struct frame *f)
{
    const struct screen *d = f->screen;
    if (!holder || f->stock_look || !(drawn_kinds >> d->kind & 1) || pages_busy())
        return;
    u32 rows = 0;
    if (d->kind == RV_SCREEN_KIND_LIST) {
        rows = d->list.count;
        for (const struct installed *i = rvx_installed; i; i = i->next)
            rows += i->host && i->host == f->ctx.self && i->host_screen == d;
    } else if (choices(d)) {
        rows = d->choice.count;
    }
    u32 bytes = sizeof(struct rvx_page) + rows * sizeof(struct page_row);
    struct rvx_page *p = osos_import_alloc(bytes);
    if (!p)
        return;
    rvx_count_alloc(holder, bytes);
    const char *own = f->ctx.self        ? f->ctx.self->id
                      : page_is_apple(d) ? "apple"
                                         : "reprise";
    int setting = choices(d) || d->kind == RV_SCREEN_KIND_SLIDER;
    p->page = (struct rv_page){
        .extension = own,
        .screen = d == &page_apple_text ? page_text_id(f->stock_controller) : d->id,
        .setting = setting ? d->choice.key : 0,
        .kind = d->kind};
    p->frame = f;
    p->skin = skin;
    p->rows = rows; /* the room, until `start` reads them */
    p->canvas = (struct screen){.id = layout_name(skin->canvas.full_screen),
                                .kind = RV_SCREEN_KIND_CANVAS,
                                .transition = skin->transition > RV_TRANSITION_REVEAL
                                                  ? skin->transition
                                                  : RV_TRANSITION_SLIDE,
                                .move = skin->move,
                                .transition_over = skin->transition_over ? transition_over : NULL,
                                .canvas = {.draw = draw,
                                           .input = input,
                                           .background = skin->canvas.background,
                                           .full_screen = skin->canvas.full_screen,
                                           .wheel_motion = skin->canvas.wheel_motion,
                                           .menu_long_press = skin->canvas.menu_long_press ||
                                                              page_is_apple(d),
                                           .fixed_top = skin->canvas.fixed_top,
                                           .fixed_bottom = skin->canvas.fixed_bottom,
                                           .tick_ms = skin->canvas.tick_ms,
                                           .covered = covered,
                                           .uncovered = uncovered,
                                           .tick = skin->canvas.tick ? tick : NULL}};
    f->room = bytes;
    f->page = d;
    f->drawn = p;
    f->drawer = holder;
    f->screen = &p->canvas;
    f->split = 0;
}

static void start(struct frame *f)
{
    const struct screen *d = f->page;
    page_read_rows(f);
    if (d->kind == RV_SCREEN_KIND_DIALOG)
        f->selected = d->dialog.initial;
    else if (d->kind == RV_SCREEN_KIND_DYNAMIC_LIST && d->dynamic.initial &&
             page_count(f))
        f->selected = d->dynamic.initial(&f->ctx);
    page_read_bar(f);
    page_build_glyphs(f);
}

void page_turn_into(struct frame *f, const struct screen *s)
{
    f->page = s;
    f->drawn->page.kind = s->kind;
    f->drawn->page.screen = s->id;
    page_build_glyphs(f);
}

/* The page's own `opened` may push a screen over it or close it: the interface
 * then gets `covered` after its `opened`, or only `released`. */
static void event(struct frame *f, enum rvx_page_event e)
{
    struct rvx_page *p = f->drawn;
    const struct screen *s = p->skin;
    void *controller = f->ctx.controller;
    if (e == RVX_PAGE_OPENED) {
        p->begun = 1;
        if (f->page->kind == RV_SCREEN_KIND_DYNAMIC_LIST)
            want_rows(f);
    } else if (e != RVX_PAGE_RELEASED && !p->begun)
        return;
    call(f, e == RVX_PAGE_OPENED    ? s->opened
            : e == RVX_PAGE_SETTLED ? s->settled
            : e == RVX_PAGE_CLOSED  ? s->closed
                                    : s->released);
    if (e == RVX_PAGE_OPENED && rvx_frame_of(controller) == f && f->covered)
        covered(&f->ctx);
}

static void refresh(struct frame *f)
{
    if (f->released || f->ctx.leaving || f->drawn->dead || !f->ctx.controller)
        return;
    forget_missing(f);
    page_read_rows(f);
    page_read_bar(f);
    /* The texts of Apple's page stay: they are read as it opens. */
    if (f->page->kind == RV_SCREEN_KIND_TEXT && f->page != &page_apple_text)
        page_build_glyphs(f);
    page_redraw(f);
}

/* The spinner of a progress page moves with every turn. */
static void progress(struct frame *f)
{
    if (!f->drawn->dead &&
        (page_read_bar(f) || f->page->kind == RV_SCREEN_KIND_PROGRESS))
        page_redraw(f);
}

static void take_layout(const struct frame *f)
{
    for (struct frame *c = rvx_closing; c; c = c->parent)
        if (c->page && c->native == f->native)
            c->native = NULL;
}

static int dead(const struct frame *f)
{
    return f->drawn->dead;
}

static int pages_open(const struct frame *without)
{
    const struct frame *const lists[] = {rvx_top, rvx_closing};
    for (unsigned l = 0; l < 2; l++)
        for (const struct frame *f = lists[l]; f; f = f->parent)
            if (f->page && f != without)
                return 1;
    return 0;
}

static void free_page(struct frame *f)
{
    if (!pages_open(f))
        rvx_clear_cached_bitmaps(&rvx_interface_bitmaps);
    page_text_free(f);
    rvx_count_free(f->drawer, f->room);
    osos_import_free(f->drawn);
}

static void forget_bitmaps(void)
{
    page_drawn_forget_bitmaps();
    rvx_clear_cached_bitmaps(&rvx_interface_bitmaps);
}

static int give_up(void)
{
    for (const struct frame *f = rvx_top; f; f = f->parent)
        if (f->page && !f->drawn->dead && !f->leaving && !f->ctx.leaving &&
            message(f->page))
            return RV_CONFLICT;
    holder = NULL;
    page_drawn_give_up();
    for (struct frame *f = rvx_top; f; f = f->parent)
        if (f->page && !f->drawn->dead) {
            f->drawn->dead = 1;
            rvx_pop_later(f);
        }
    return RV_OK;
}

const struct screen *page_canvas_of(const Pkg *p, const char *id)
{
    const struct rvx_descriptor *d = p->modules[0].desc;
    for (u32 i = 0; d && i < d->screen_count; i++) {
        const struct screen *s = (const struct screen *)d->screens + i;
        if (s->kind == RV_SCREEN_KIND_CANVAS && s->canvas.draw &&
            reprise_string_equal(s->id, id))
            return s;
    }
    return NULL;
}

int rv_interface_set(rv_extension_handle self, const char *screen, uint32_t kinds)
{
    Pkg *p = (Pkg *)self;
    if (!screen)
        return holder == p ? give_up() : RV_NOT_FOUND;
    if (!kinds || kinds & ~((u32)(RV_PAGES_ALL | RV_PAGES_STOCK)))
        return RV_BAD_ARGUMENT;
    if (holder && holder != p)
        return RV_ALREADY_BOUND;
    const struct screen *s = page_canvas_of(p, screen);
    if (!s)
        return RV_NOT_FOUND;
    int result = kinds & RV_PAGES_STOCK ? page_bind_hooks() : RV_OK;
    if (result == RV_OK)
        result = page_take_interface(p);
    if (result != RV_OK)
        return result;
    holder = p;
    skin = s;
    drawn_kinds = kinds;
    return RV_OK;
}

int page_draws_lists(void)
{
    enum {
        NEEDS = RV_PAGES_STOCK | 1 << RV_SCREEN_KIND_DYNAMIC_LIST |
        1 << RV_SCREEN_KIND_DIALOG
    };

    return holder && (drawn_kinds & NEEDS) == NEEDS;
}

int page_draws_text(void)
{
    return page_draws_lists() && drawn_kinds >> RV_SCREEN_KIND_TEXT & 1;
}

int page_draws_sliders(void)
{
    return page_draws_lists() && drawn_kinds >> RV_SCREEN_KIND_SLIDER & 1;
}

static void forget(Pkg *p, const struct rvx_module *m)
{
    if (m != p->modules)
        return;
    if (holder == p) {
        holder = NULL;
        page_drawn_give_up();
    }
    page_replace_forget(p);
}

static int idle(void)
{
    return !holder && !pages_open(NULL) && page_replace_idle() && rows_idle() &&
           page_notes_idle();
}

static int role(const Pkg *p)
{
    int main = page_main_role(p);
    return main ? main : holder == p ? RVX_INTERFACE_RUNS : RVX_INTERFACE_NONE;
}

static const struct rvx_pages_calls calls = {
    wrap,        start, event,     refresh,        page_count,   progress,
    take_layout, dead,  free_page, forget_bitmaps, rows_changed, page_stand_in_closed,
    role,        page_drawn_frame, page_drawn_pass, page_drawn_drawer,
    page_slideshow_ended, page_bind_places, page_view_input,
};

const struct rvx_library rvx_library __attribute__((used, section(".rvx.overlay"))) = {
    RVX_LIBRARY_MAGIC, rvx_library_exports, forget, idle, &calls};
