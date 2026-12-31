/* SPDX-License-Identifier: GPL-3.0-only */
/* Opens, shows and closes the screens of extensions and of the core. */

#include "screens.h"
#include "prepare.h"
#include "menus.h"
#include "pages.h"
#include "runtime/services/ui_timer.h"
#include "resident/string_equal.h"
#include "osos.h"

struct frame *rvx_top;
struct frame *rvx_closing;
struct rvx_stand_in rvx_stand_in;
struct frame *rvx_drawing;
const struct context *rvx_origin;

/* The top frame, not counting one being popped. */
struct frame *rvx_shown(void)
{
    struct frame *f = rvx_top;
    while (f && f->leaving)
        f = f->parent;
    return f;
}

/* Runs the screen's `closed`, once and only after its `opened`. */
static void screen_closed(struct frame *f)
{
    f->ctx.leaving = 1;
    if (!f->opened)
        return;
    f->opened = 0;
    if (rvx_page_of(f)->closed)
        rvx_page_of(f)->closed(&f->ctx);
    if (f->page)
        rvx_pages_library()->event(f, RVX_PAGE_CLOSED);
}

/* Runs the screen's `released`, its last callback, once. */
static void screen_released(struct frame *f)
{
    if (f->released)
        return;
    screen_closed(f);
    f->released = 1;
    if (rvx_page_of(f)->released)
        rvx_page_of(f)->released(&f->ctx);
    if (f->page)
        rvx_pages_library()->event(f, RVX_PAGE_RELEASED);
}

/* The transition that opens slider or canvas `f` on `screen` over the layout
 * on screen now; *layout is changed when `f` opens on another of its layouts.
 * - It slides in as Settings > About does, through its template's styles;
 *   from a split list it may instead start at the pane, as Extras >
 *   Stopwatch opens, with Stopwatch's enter style. It leaves by the
 *   template's style, as Settings > About does.
 * - One that reveals itself opens and closes as Music > Cover Flow over the
 *   Main, Music and Videos menus, with or without covers, by the kind and
 *   styles of its layouts (native_clones.c). It opens on its layout without
 *   the status bar. Over other screens it slides in as Settings > About
 *   does: their panes would show and hide in place. A Main row's own copy of
 *   a pane counts as another screen.
 * - Over another canvas moves.c moves the two. The styles of the layouts are
 *   those for other screens.
 * - Over another full screen or Cover Flow's kind the whole screen slides.
 * - A full-screen canvas has no status bar. The whole screen slides, as
 *   Extras > Games opens a game, unless it reveals itself.
 * - A canvas over Now Playing, `player`: the whole screen slides. For the full-screen
 *   kind UI_TransitionToLayout moves Now Playing to the right instead, for the clock's
 *   it does as asked. A canvas over such a canvas has the kind too: the two can close
 *   together. */
static int slide_in(struct frame *f, u32 screen, u32 *layout,
                    enum core_template template, uint8_t from, int player)
{
    int full =
        f->screen->kind == RV_SCREEN_KIND_CANVAS && f->screen->canvas.full_screen;
    u32 t = core_template(template);
    uint8_t transition = f->transition;
    u32 shown = RV_FIELD(NATIVE_CALL(UI_GetLayoutManager)(), LayoutManager_layout, u32);
    int slot = template == CORE_TEMPLATE_CANVAS ? core_canvas_slot(shown) : -1;
    const struct frame *under = slot >= 0 ? rvx_canvases.in[slot] : NULL;
    int reveal = transition == RV_TRANSITION_REVEAL && slot < 0 &&
                 (from == LayoutKind_Menu ||
                  (from == LayoutKind_SplitList && core_templates_coverless(shown)));
    player |= slot >= 0 && from == LayoutKind_Clock;
    /* The layouts keep what an earlier opening set. A copy of this screen that is
     * on screen still leaves by it. */
    if (!under || !under->native || under->native->id != screen) {
        if (f->screen->transition == RV_TRANSITION_REVEAL)
            core_clone_reveal(screen, t, reveal);
        if (template == CORE_TEMPLATE_CANVAS && !reveal)
            core_clone_canvas_kind(screen,
                                   player ? LayoutKind_Clock : LayoutKind_FullScreen);
        if (!reveal)
            core_clone_set_style(screen + 1, t,
                                 transition == RV_TRANSITION_FROM_PANE && slot < 0 &&
                                         from == LayoutKind_SplitList
                                     ? core_templates_enter_style(RES_Stopwatch_Template,
                                                                  LayoutKind_SplitList)
                                     : -1,
                                 -1);
    }
    if (transition == RV_TRANSITION_INSTANT) {
        /* The slide of rvx_slide_begin would win over it. */
        rvx_slide_end(1);
        return Transition_Instant;
    }
    if (slot >= 0 || player)
        return Transition_ScreenPush;
    if ((full && !reveal) || from == LayoutKind_FullScreen ||
        from == LayoutKind_CoverFlow || from == LayoutKind_Clock)
        return Transition_ScreenPush;
    if (reveal && !full)
        *layout = screen + CORE_REVEAL_LAYOUT;
    return Transition_Standard;
}

void *rvx_top_controller(void)
{
    void *nav = ((void *(*)(void))ADDR_Navigator_Get)();
    return nav ? RV_FIELD(nav, Navigator_top_controller, void *) : NULL;
}

/* LayoutChanged can arrive inside the native push or opened itself. Both
 * must return before we change layouts or deliver settled. Consume each
 * milestone once; switching the layout can synchronously notify us again. */
void rvx_advance_push(struct frame *f, void *controller, enum push_milestone milestone)
{
    int canvas = f->screen->kind == RV_SCREEN_KIND_CANVAS;
    if (f->leaving)
        return;
    int active = !f->covered && rvx_top_controller() == controller;
    if (!push_ready(&f->push_wait, milestone, canvas && !active) || !active)
        return;
    if (f->reveal_layout) {
        u32 layout = f->reveal_layout;
        f->reveal_layout = 0;
        RV_METHOD(controller, ScreenController_switch_layout_method,
                  void (*)(void *, u32, u32, u32))(controller, layout, 0, 0);
        if (rvx_frame_of(controller) != f || f->leaving)
            return;
        if (f->covered || rvx_top_controller() != controller) {
            if (canvas)
                f->push_wait = PUSH_RESUME;
            return;
        }
    }
    if (canvas)
        f->settled = 1;
    const struct screen *d = rvx_page_of(f);
    if (d->settled && (!f->page || d->kind == RV_SCREEN_KIND_SLIDER))
        d->settled(&f->ctx);
    if (f->page && rvx_frame_of(controller) == f && !f->leaving)
        rvx_pages_library()->event(f, RVX_PAGE_SETTLED);
    if (canvas && rvx_frame_of(controller) == f && !f->leaving && !f->covered)
        rvx_canvas_start_tick(f);
}

/* Whether layout `layout` is one of `f`'s. */
static int shows(const struct frame *f, u32 layout)
{
    if (f->screen->kind == RV_SCREEN_KIND_CANVAS)
        return rvx_canvas_shows(f, layout);
    return f->native && layout - f->native->id < core_clone_ids(f->screen);
}

/* A push first ends the animations that still run, and the layout before it then
 * reports a change too. */
static void push_ended(struct frame *f, void *controller, void *e)
{
    if (!(f->push_wait & PUSH_LAYOUT_CHANGED) ||
        RV_FIELD(e, Event_kind, u32) != Event_Notification)
        return;
    void *notification = RV_FIELD(e, Event_notification, void *);
    if (notification &&
        RV_FIELD(notification, Notification_code, u32) == Notification_LayoutChanged &&
        shows(f, RV_FIELD(NATIVE_CALL(UI_GetLayoutManager)(), LayoutManager_layout, u32)))
        rvx_advance_push(f, controller, PUSH_LAYOUT_CHANGED);
}

/* The layout a list screen opens in from `controller`'s screen: what it
 * declares, else its parent's: a split list of the runtime or one of Apple's
 * Settings lists (the Settings menu and its submenus share one class) gives
 * split, anything else full width. */
static int split_from(const struct screen *s, void *controller)
{
    if (s->layout != RV_LAYOUT_AUTO)
        return s->layout == RV_LAYOUT_SPLIT;
    const struct frame *parent = rvx_frame_of(controller);
    if (parent)
        return core_lists_kind(parent->screen->kind) && parent->split;
    return RV_FIELD(controller, 0, const void *) ==
           (const void *)ADDR_SettingsMenuListScreenController_vtable;
}

void rvx_highlight(struct frame *f, u32 row)
{
    u32 rows = rvx_row_count(f);
    if (!rows)
        return;
    f->selected = row < rows ? row : rows - 1;
    if (f->page)
        rvx_native_refresh(f);
    else
        osos_ui_list_select(f->selected);
}

/* The highlighted row of `f`, or -1 on a covered screen: Apple saves and
 * restores that one's. */
int32_t rvx_highlighted(const struct frame *f)
{
    return f->ctx.controller == rvx_top_controller()
               ? (int32_t)osos_selection_index(osos_ui_selection())
               : -1;
}

/* A list that shows again takes the row ui_select asked for while it was
 * covered; the stock activation restores its saved row first. */
static PATCH_ARM u32 activate(void *controller, u32 entering)
{
    struct frame *f = rvx_frame_of(controller);
    typedef u32 (*Activate)(void *, u32);
    Activate stock =
        f ? (Activate)f->native_methods[ScreenController_activate_method / 4] : NULL;
    u32 result = stock ? stock(controller, entering) : 0;
    f = f ? rvx_frame_of(controller) : NULL;
    if (f && f->select_pending) {
        f->select_pending = 0;
        rvx_highlight(f, f->selected);
    }
    return result;
}

/* A released screen that a pop still waits for shows nothing and takes no
 * input; the notifications of its transitions go to Apple's class. */
static PATCH_ARM int released_event(void *controller, void *e)
{
    struct frame *f = rvx_frame_of(controller);
    u32 kind = RV_FIELD(e, InputEvent_kind, u32);
    if (!f || kind == InputEvent_Wheel ||
        (kind >= InputEvent_ButtonDown && kind <= InputEvent_ButtonUp))
        return 1;
    typedef int (*Event)(void *, void *);
    return ((Event)f->native_methods[ScreenController_event_method / 4])(controller, e);
}

static PATCH_ARM int released_action(void *controller, const char *name, u32 argument)
{
    (void)controller, (void)name, (void)argument;
    return 1;
}

/* A screen may keep its state in the extension's own variables. An instance
 * that waits to close, or slides out, gives them up before the next opens. */
static void release_older(const struct frame *next)
{
    struct frame *const lists[] = {rvx_top, rvx_closing};
    for (unsigned l = 0; l < 2; l++)
        for (struct frame *f = lists[l]; f; f = f->parent)
            if (f->ctx.self == next->ctx.self && rvx_page_of(f) == next->screen &&
                (l || f->pop_pending || f->leaving)) {
                screen_released(f);
                if (l || !f->native_methods)
                    continue;
                uintptr_t *methods = f->stock_methods + 3;
                methods[ScreenController_event_method / 4] = (uintptr_t)released_event;
                methods[ScreenController_action_method / 4] =
                    (uintptr_t)released_action;
                methods[ScreenController_activate_method / 4] =
                    f->native_methods[ScreenController_activate_method / 4];
            }
}

static void discard(struct frame *f)
{
    rvx_canvas_forget(f);
    rvx_clear_bitmaps(f);
    if (f->page)
        rvx_pages_library()->free(f);
    osos_import_free(f);
}

/* There was no memory for the page's canvas: the screen is stock again. */
static void unwrap(struct frame *f)
{
    rvx_pages_library()->free(f);
    f->screen = f->page;
    f->page = NULL;
    f->drawn = NULL;
    f->drawer = NULL;
    f->native = NULL;
    f->room = 0;
    f->stock_look = 1;
}

/* How canvas `f` opens over `parent`'s screen: what its interface answers now, or
 * what it declares. `f` is on top of the frames already. */
static void choose_move(struct frame *f, void *parent)
{
    const struct frame *below = f->parent;
    if (below && below->ctx.controller != parent)
        below = NULL;
    if (rvx_power_screen(f->stock_screen)) {
        f->transition = RV_TRANSITION_INSTANT;
        return;
    }
    int chosen = f->screen->transition;
    if (f->screen->move)
        f->move = *f->screen->move;
    if (f->screen->transition_over) {
        int own = below && below->ctx.self == rvx_drawer(f) && !below->page;
        chosen = f->screen->transition_over(&f->ctx, own ? below->screen->id : NULL,
                                            &f->move);
    }
    /* Only a screen that declares RV_TRANSITION_REVEAL has the layout for it. */
    if (chosen < 0 || chosen > RV_TRANSITION_DRAWN ||
        (chosen == RV_TRANSITION_REVEAL && f->screen->transition != chosen) ||
        (chosen == RV_TRANSITION_DRAWN && !f->move.draw))
        chosen = RV_TRANSITION_SLIDE;
    f->transition = (uint8_t)chosen;
}

/* Apple's lists, questions, sliders and texts are read by the pages library and show only
 * as pages. */
static int apple_page(const struct frame *f)
{
    return f->stock_controller && !f->ctx.self &&
           f->screen->kind != RV_SCREEN_KIND_CANVAS;
}

/* What is wrong with the declaration of `f`'s screen, OK for nothing. */
static int refusal(const struct frame *f)
{
    const struct screen *s = f->screen;
    if (s->kind == RV_SCREEN_KIND_DIALOG && !apple_page(f) && !rvx_dialog_valid(s))
        return BAD_ARGUMENT;
    if ((s->kind == RV_SCREEN_KIND_STATUS || s->kind == RV_SCREEN_KIND_PROGRESS) &&
        !s->progress.message && !s->progress.message_text)
        return BAD_ARGUMENT;
    if (s->kind == RV_SCREEN_KIND_STOCK && s->stock.screen != RV_STOCK_SCREEN_GAMES)
        return NOT_FOUND;
    return OK;
}

/* Opens `f`. After a failure the caller frees it. */
static int present(struct frame *f, void *parent)
{
    if (rvx_leave_game())
        parent = NULL;
    if (!parent) {
        void *nav = ((void *(*)(void))ADDR_Navigator_Get)();
        parent = nav ? *(void **)((uint8_t *)nav + 4) : NULL;
    }
    if (!parent)
        return NOT_FOUND;
    f->parent = rvx_top;
    uint8_t from =
        RV_FIELD(NATIVE_CALL(UI_GetLayoutManager)(), LayoutManager_kind, uint8_t);
    f->split = core_lists_kind(f->screen->kind) && split_from(f->screen, parent);
    int dialog = f->screen->kind == RV_SCREEN_KIND_DIALOG;
    int status = f->screen->kind == RV_SCREEN_KIND_STATUS;
    int progress = status || f->screen->kind == RV_SCREEN_KIND_PROGRESS;
    int apple = apple_page(f);
    if (f->screen->kind == RV_SCREEN_KIND_CHOICE) {
        int32_t row =
            rvx_row_of_choice(f, rvx_shown_value(f->ctx.self, f->screen->choice.key));
        f->selected = row >= 0 && (u32)row < rvx_row_count(f) ? (u32)row : 0;
    } else if (f->screen->kind == RV_SCREEN_KIND_SLIDER && !apple) {
        f->selected = rvx_shown_position(
            f->ctx.self, rvx_declaration(f->ctx.self, f->screen->choice.key));
    }
    if (rvx_pages_library())
        rvx_pages_library()->wrap(f);
    if (apple && !f->page)
        return NO_MEMORY;
    if (f->page)
        dialog = status = progress = 0;
    if (f->screen->kind == RV_SCREEN_KIND_CANVAS)
        f->tick_ms = f->screen->canvas.tick_ms;
    int native = f->screen->kind != RV_SCREEN_KIND_CANVAS &&
                 f->screen->kind != RV_SCREEN_KIND_STOCK;
    rvx_input_reset();
    void *c = NULL;
    if (native || f->screen->kind == RV_SCREEN_KIND_STOCK) {
        f->stock_methods = osos_import_alloc(12 + 0x200);
        if (f->stock_methods) {
            u32 screen, layout;
            if (!rvx_prepare_native(f, &screen, &layout)) {
                osos_import_free(f->stock_methods);
                return NO_MEMORY;
            }
            rvx_top = f;
            /* A dialog comes up over the screen as the stock EU Volume Limit
             * question does. */
            int transition = dialog     ? Transition_ForegroundPush
                             : f->split ? Transition_Standard
                                        : Transition_ScreenPush;
            u32 opens_on = layout;
            f->transition = f->screen->transition;
            if (f->screen->kind == RV_SCREEN_KIND_SLIDER)
                transition = slide_in(f, screen, &opens_on, CORE_TEMPLATE_SLIDER, from, 0);
            c = osos_create_screen_controller(osos_controller_registry(), screen,
                                              opens_on, transition);
            if (c && f->screen->kind == RV_SCREEN_KIND_SLIDER) {
                f->push_wait = PUSH_OPENED | PUSH_LAYOUT_CHANGED;
                f->reveal_layout = opens_on != layout ? layout : 0;
            }
            if (c) {
                f->native_methods = *(const uintptr_t **)c;
                for (unsigned i = 0; i < (12 + 0x200) / 4; i++)
                    f->stock_methods[i] = (f->native_methods - 3)[i];
                f->stock_methods[3 + ScreenController_destroy_method / 4] =
                    (uintptr_t)rvx_screen_destroy;
                f->stock_methods[3 + ScreenController_deactivate_method / 4] =
                    (uintptr_t)rvx_screen_deactivate;
                if (native && f->screen->kind != RV_SCREEN_KIND_TEXT &&
                    f->screen->kind != RV_SCREEN_KIND_SLIDER && !dialog && !progress)
                    f->stock_methods[3 + ScreenController_action_method / 4] =
                        (uintptr_t)rvx_native_action;
                if (status || f->screen->kind == RV_SCREEN_KIND_SLIDER)
                    f->stock_methods[3 + ScreenController_event_method / 4] =
                        (uintptr_t)rvx_screen_event;
                if (core_lists_kind(f->screen->kind))
                    f->stock_methods[3 + ScreenController_activate_method / 4] =
                        (uintptr_t)activate;
                if (dialog)
                    rvx_dialog_attach(f);
                if (rvx_progress_ticks(f->screen))
                    rvx_progress_attach(f);
                *(uintptr_t **)c = f->stock_methods + 3;
            } else {
                rvx_top = f->parent;
                osos_import_free(f->stock_methods);
            }
        }
    } else {
        u32 screen, layout;
        rvx_top = f;
        if (rvx_prepare_native(f, &screen, &layout)) {
            if (f->page)
                rvx_pages_library()->take_layout(f);
            u32 opens_on = layout;
            choose_move(f, parent);
            u32 transition = slide_in(f, screen, &opens_on, CORE_TEMPLATE_CANVAS, from,
                                      rvx_screen_id(parent) == RES_NowPlaying_Screen);
            c = osos_create_screen_controller(osos_controller_registry(), screen,
                                              opens_on, transition);
            if (c) {
                f->push_wait = PUSH_OPENED | PUSH_LAYOUT_CHANGED;
                f->reveal_layout = opens_on != layout ? layout : 0;
            }
        }
    }
    if (!c) {
        rvx_top = f->parent;
        if (f->page) {
            unwrap(f);
            return present(f, parent);
        }
        return NO_MEMORY;
    }
    f->ctx.controller = c;
    rvx_top = f;
    rvx_cost(RVX_COST_SCREEN, f->ctx.self, (uintptr_t)f, rvx_page_of(f)->kind);
    /* Settings > Language makes every text view read its string again, also
     * while its screen is closed. A closed screen answers with nothing. Its
     * views then lay out at zero height and skip their draw. The views of a
     * text page, a dialog, a progress or a status screen read their strings
     * again each time it opens. */
    if (f->screen->kind == RV_SCREEN_KIND_TEXT || dialog || progress)
        rvx_native_refresh(f);
    if (f->page) {
        rvx_pages_library()->start(f);
    }
    if ((f->page || f->screen->kind == RV_SCREEN_KIND_CANVAS) &&
        rvx_progress_ticks(rvx_page_of(f)))
        rvx_progress_attach(f);
    int initial = f->screen->kind == RV_SCREEN_KIND_DYNAMIC_LIST &&
                  f->screen->dynamic.initial && rvx_row_count(f);
    if (initial)
        f->selected = f->screen->dynamic.initial(&f->ctx);
    /* The list restores this row as it opens, before it slides in. */
    if ((initial || f->screen->kind == RV_SCREEN_KIND_CHOICE) &&
        f->selected < rvx_row_count(f))
        NATIVE_CALL(UI_SetScreenState)(NATIVE_CALL(UI_GetLayoutManager)(),
                                       core_lists_screen_id(f->native, f->split), 0, 0,
                                       f->selected, UINT32_MAX);
    if (f->screen->kind == RV_SCREEN_KIND_TEXT) {
        rvx_native_build_glyphs(f);
        /* The page opens at its top. */
        core_text_template_home(f->native);
    }
    osos_controller_push(parent, c);
    if (rvx_frame_of(c) != f || f->leaving)
        return OK;
    int track_push = f->push_wait & PUSH_OPENED;
    f->opened = 1;
    if (rvx_page_of(f)->opened)
        rvx_page_of(f)->opened(&f->ctx);
    if (f->page && f->opened && rvx_frame_of(c) == f)
        rvx_pages_library()->event(f, RVX_PAGE_OPENED);
    if (track_push && rvx_frame_of(c) == f)
        rvx_advance_push(f, c, PUSH_OPENED);
    return OK;
}

uint8_t rvx_push_released;

/* A screen of `module` did not open: a module loaded for its screens unloads soon.
 * Its own code can be the caller. */
static void drop_module(Pkg *p, unsigned module)
{
    if (module && p->records[module].trigger == 1 && p->records[module].preload != 0) {
        p->modules[module].pending_unload = 1;
        rvx_retire_later();
    }
}

int rvx_present(struct frame *f, void *parent)
{
    release_older(f);
    uint8_t released = 0;
    int result = refusal(f);
    if (result == OK)
        result = open_prepared(f, parent, present, &released);
    if (result != OK) {
        Pkg *p = f->ctx.self;
        unsigned module = f->module;
        if (f->ctx.selection)
            rvx_selection_unopened(f->ctx.selection);
        discard(f);
        drop_module(p, module);
    }
    /* `released` can push a screen itself. */
    rvx_push_released = released;
    return result;
}

struct frame *rvx_new_frame(Pkg *p, void *arg)
{
    struct frame *f = osos_import_alloc(sizeof *f);
    if (f) {
        if (rvx_origin)
            f->ctx = *rvx_origin;
        else if (rvx_top)
            f->ctx = rvx_top->ctx;
        else
            f->ctx.row = -1;
        if (f->ctx.selection) {
            f->selection = *f->ctx.selection;
            f->ctx.selection = &f->selection;
            rvx_selection_keep(&f->selection);
            const u32 *item = (const u32 *)f->selection.item;
            for (unsigned i = 0; item && i < 6; i++)
                f->media_item[i] = item[i];
            if (item)
                f->selection.item = (const struct rv_media_item *)f->media_item;
        }
        f->ctx.self = p;
        f->ctx.arg = arg;
        f->ctx.leaving = 0;
        f->ctx.data = NULL;
        f->stock_controller = rvx_stand_in.controller;
        f->stock_screen = rvx_stand_in.screen;
        f->root = rvx_stand_in.screen == RES_MainMenus_Main_Screen;
        rvx_stand_in.controller = NULL;
        rvx_stand_in.screen = 0;
    }
    return f;
}

int rvx_open_core(const struct screen *s, void *arg, void *controller, int stock_look)
{
    struct frame *f = rvx_new_frame(NULL, arg);
    if (!f)
        return NO_MEMORY;
    f->module = 0;
    f->screen = s;
    f->stock_look = (uint8_t)stock_look;
    return rvx_present(f, controller);
}

int rvx_open(Pkg *p, const char *id, void *arg, void *controller)
{
    if (!id)
        return BAD_ARGUMENT;
    if (!p) {
        const struct screen *s = rvx_overlay_screen(id);
        int result = s ? rvx_open_core(s, arg, controller, 0) : NOT_FOUND;
        if (result != OK)
            rvx_overlay_retire();
        return result;
    }
    for (unsigned i = 0; i < p->manifest->modules; i++) {
        struct rvx_module *m = p->modules + i;
        if (!m->image && p->records[i].trigger == 1) {
            const char *s = p->strings + p->records[i].first_screen;
            for (unsigned j = 0; j < p->records[i].screens; j++) {
                if (reprise_string_equal(s, id)) {
                    if (rvx_load_module(p, i) != OK)
                        return NOT_FOUND;
                    break;
                }
                while (*s++) {
                }
            }
        }
        if (!m->desc)
            continue;
        const struct screen *screens = m->desc->screens;
        for (u32 j = 0; j < m->desc->screen_count; j++)
            if (reprise_string_equal(screens[j].id, id)) {
                struct frame *f = rvx_new_frame(p, arg);
                if (!f) {
                    drop_module(p, i);
                    return NO_MEMORY;
                }
                f->module = i;
                f->screen = screens + j;
                return rvx_present(f, controller);
            }
    }
    return NOT_FOUND;
}

int rvx_push(Pkg *p, const char *id, void *arg)
{
    if (rvx_drawing || rvx_layers_painting())
        return RV_BAD_CONTEXT;
    if (!rvx_top_controller() || rvx_locked())
        return RV_NOT_READY;
    return rvx_open(p, id, arg, rvx_origin ? rvx_origin->controller : NULL);
}

/* A covered screen pops from a timer once it is on top again. Apple defers a
 * covered controller's PopSelf to its next ScreenController_Enter, and a
 * Navigator_PopControllers pass that enters it, as on backlight on, then pops
 * twice and faults. */
enum { POP_POLL_MS = 250 };

/* A page whose interface gave the pages up has nothing to slide out with, nor has a
 * screen after its `released`. */
static int dead(const struct frame *f)
{
    return f->released || (f->page && rvx_pages_library()->dead(f));
}

static void pop_top(struct frame *f)
{
    uint16_t *saved = rvx_saved_transition();
    int instant = dead(f) && *saved == Transition_Standard;
    if (instant)
        *saved = Transition_Instant;
    ((int (*)(void *, u32))ADDR_ScreenController_PopSelf)(f->ctx.controller, 0);
    if (instant && *saved == Transition_Instant)
        *saved = Transition_Standard;
}

static void pop_tick(struct rvx_ui_timer *timer)
{
    int waiting = 0;
    for (struct frame *f = rvx_top; f; f = f->parent)
        waiting |= f->pop_pending && !f->leaving;
    struct frame *f = rvx_shown();
    if (f && f->pop_pending && f->ctx.controller == rvx_top_controller()) {
        f->pop_pending = 0;
        pop_top(f);
    }
    f = rvx_shown();
    if (waiting)
        rvx_ui_timer_arm(timer, f && f->pop_pending && dead(f) &&
                                        f->ctx.controller == rvx_top_controller()
                                    ? 1
                                    : POP_POLL_MS);
}

static struct rvx_ui_timer pop_timer = {.fired = pop_tick};

/* Closes `f`: at once when it is the shown screen, else once it is on top
 * again. */
void rvx_pop_frame(struct frame *f)
{
    if (!f || f->leaving || f->root)
        return;
    if (f->ctx.controller == rvx_top_controller() && f == rvx_shown() &&
        !rvx_stand_in.opening && !rvx_layers_painting()) {
        ((int (*)(void *, u32))ADDR_ScreenController_PopSelf)(f->ctx.controller, 0);
        return;
    }
    f->pop_pending = 1;
    rvx_ui_timer_arm(&pop_timer, POP_POLL_MS);
}

void rvx_pop_later(struct frame *f)
{
    if (f->leaving)
        return;
    f->pop_pending = 1;
    rvx_ui_timer_start(&pop_timer, 1);
}

void rvx_pop(Pkg *p)
{
    struct frame *f = rvx_shown();
    while (f && (f->ctx.self != p || f->ctx.leaving))
        f = f->parent;
    rvx_pop_frame(f);
}

/* ui_close: `p`'s newest open screen `id`. */
int rvx_close(Pkg *p, const char *id)
{
    for (struct frame *f = rvx_top; id && f; f = f->parent)
        if (f->ctx.self == p && !f->leaving && !f->ctx.leaving &&
            reprise_string_equal(rvx_page_of(f)->id, id)) {
            rvx_pop_frame(f);
            return OK;
        }
    return NOT_FOUND;
}

int rvx_is_top(const Pkg *p, const char *id)
{
    const struct frame *f = rvx_shown();
    return f && f->ctx.self == p && !f->ctx.leaving &&
           f->ctx.controller == rvx_top_controller() &&
           (!id || reprise_string_equal(rvx_page_of(f)->id, id));
}

/* ui_select: a dynamic list's row, clamped to its count; on a covered list it
 * is applied when the list shows again. */
void rvx_select(Pkg *p, const char *id, u32 row)
{
    for (struct frame *f = rvx_top; f; f = f->parent)
        if (f->ctx.self == p && id && !f->ctx.leaving &&
            rvx_page_of(f)->kind == RV_SCREEN_KIND_DYNAMIC_LIST &&
            reprise_string_equal(rvx_page_of(f)->id, id)) {
            if (f->page || f->ctx.controller == rvx_top_controller()) {
                rvx_highlight(f, row);
            } else {
                f->selected = row;
                f->select_pending = 1;
            }
            break;
        }
}

struct frame *rvx_frame_of(void *controller)
{
    for (struct frame *f = rvx_top; f; f = f->parent)
        if (f->ctx.controller == controller)
            return f;
    return NULL;
}

PATCH_ARM int rvx_screen_event(void *controller, void *e)
{
    struct frame *f = rvx_frame_of(controller);
    if (f && f->released)
        return f->native_methods ? released_event(controller, e)
                                 : osos_controller_handle_event(controller, e);
    if (f) {
        push_ended(f, controller, e);
        if (rvx_frame_of(controller) != f)
            return 1; /* settled closed the screen */
    }
    if (f && rvx_media_list.frame == f && rvx_media_list.controller &&
        rvx_media_list_library()->chosen(f, e))
        return 1;
    if (f && rvx_screen_input(f, RV_FIELD(e, InputEvent_kind, u32), e))
        return 1; /* also when the callback closed the screen */
    if (f && f->native_methods) {
        typedef int (*Event)(void *, void *);
        return ((Event)f->native_methods[ScreenController_event_method / 4])(controller,
                                                                             e);
    }
    return osos_controller_handle_event(controller, e);
}

PATCH_ARM u32 rvx_screen_destroy(void *controller, u32 mode)
{
    struct frame *f = rvx_frame_of(controller);
    typedef u32 (*Destroy)(void *, u32);
    Destroy orig =
        ((const Destroy *)
             ADDR_ResourceScreenController_vtable)[ScreenController_destroy_method / 4];
    if (f && f->stock_methods)
        orig = (Destroy)f->native_methods[ScreenController_destroy_method / 4];
    if (f)
        f->push_wait = 0;
    if (f)
        screen_closed(f);
    u32 result = orig(controller, mode);
    if (f) {
        struct frame **link = &rvx_top;
        while (*link && *link != f)
            link = &(*link)->parent;
        if (*link)
            *link = f->parent;
        rvx_input_forget(f);
        rvx_canvas_stop_tick(f);
        if (f->stock_screen)
            rvx_pages_library()->stand_in_closed(f);
        /* The pop destroys the controller before the transition draws the
         * screen once more, so the frame answers and draws for two more grace
         * ticks. `released` ends that. */
        f->ctx.controller = NULL;
        f->retiring = 2;
        f->pass = rvx_ui_pass;
        f->parent = rvx_closing;
        rvx_closing = f;
        rvx_retire_later();
    }
    return result;
}

int rvx_module_open(const Pkg *p, u32 module)
{
    for (struct frame *f = rvx_top; f; f = f->parent)
        if (f->ctx.self == p && f->module == module)
            return 1;
    for (struct frame *f = rvx_closing; f; f = f->parent)
        if (f->ctx.self == p && f->module == module)
            return 1;
    return 0;
}

/* Apple's controller behind `f` ends with the last frame whose selection reads
 * its library view: a screen above `f` can close after it. */
static void free_stock(struct frame *f)
{
    void *c = f->stock_controller;
    if (!c)
        return;
    const void *model = (const uint8_t *)c + MediaListController_model;
    struct frame *const lists[] = {rvx_top, rvx_closing};
    for (unsigned l = 0; l < 2; l++)
        for (struct frame *g = lists[l]; g; g = g->parent)
            if (!g->stock_controller && g->ctx.selection &&
                g->ctx.selection->owner == model) {
                g->stock_controller = c;
                return;
            }
    RV_METHOD(c, ScreenController_destroy_method, void (*)(void *, u32))(c, 1);
}

static void retire(struct frame *f)
{
    rvx_cost(RVX_COST_SCREEN_GONE, f->ctx.self, (uintptr_t)f, rvx_page_of(f)->kind);
    free_stock(f);
    if (f->stock_methods)
        osos_import_free(f->stock_methods);
    Pkg *p = f->ctx.self;
    unsigned module = f->module;
    if (f->context_actions)
        osos_import_free(f->context_actions);
    /* The disk-mode icon view keeps the bitmap it drew from this screen until
     * a notification drops it; reopening this screen binds the same source,
     * which drops nothing. */
    if (f->screen->kind == RV_SCREEN_KIND_STATUS && f->native)
        rvx_native_notify(f->native->id + CORE_STATUS_ICON);
    if (f->ctx.selection)
        rvx_selection_left(f->ctx.selection);
    discard(f);
    if (!p)
        rvx_overlay_retire();
    if (module &&
        (p->records[module].trigger == 1 || p->modules[module].pending_unload) &&
        p->records[module].preload != 0 && !rvx_module_open(p, module))
        rvx_release_screen(p, module);
}

int rvx_retire_frames(void)
{
    int waiting = 0;
    /* Before a list's canvas goes. */
    const struct rvx_media_list_calls *media = rvx_media_list_library();
    if (media && media->tick())
        waiting = 1;
    /* The canvas that closed and its module stay until its move is over. */
    int moves = rvx_layers_run();
    for (struct frame *f = rvx_closing; f; f = f->parent)
        if (f->retiring && (moves || --f->retiring))
            waiting = 1;
    /* `released` can open and close screens, so each search starts again. The
     * frame keeps its module loaded until the callback returned. */
    for (struct frame *f = rvx_closing; f;) {
        if (f->retiring) {
            f = f->parent;
            continue;
        }
        screen_released(f);
        struct frame **link = &rvx_closing;
        while (*link != f)
            link = &(*link)->parent;
        *link = f->parent;
        retire(f);
        f = rvx_closing;
    }
    return waiting;
}

/* A pop deactivates and destroys the controller before the transition draws
 * the screens once more. Canvases and the frames' copies of a stock class
 * both pass here. */
PATCH_ARM u32 rvx_screen_deactivate(void *controller, u32 leaving)
{
    typedef u32 (*Deactivate)(void *, u32);
    const Deactivate *canvas = (const Deactivate *)ADDR_ResourceScreenController_vtable;
    struct frame *f = rvx_frame_of(controller);
    Deactivate stock =
        f && f->native_methods
            ? (Deactivate)f->native_methods[ScreenController_deactivate_method / 4]
            : canvas[ScreenController_deactivate_method / 4];
    if (f && leaving)
        f->push_wait = 0;
    u32 result = stock(controller, leaving);
    if (f && f->screen->kind == RV_SCREEN_KIND_CANVAS && !f->covered)
        rvx_canvas_leaves();
    if (f && leaving && f->stock_above == STOCK_SLIDESHOW)
        rvx_pages_library()->slideshow_ended(f, 1);
    if (f && leaving)
        f->leaving = 1;
    /* Without `leaving` another screen came over this one. */
    if (f && !leaving && !f->ctx.leaving && f->screen->kind == RV_SCREEN_KIND_CANVAS &&
        !f->covered && f->ctx.controller) {
        f->covered = 1;
        rvx_input_covered(f);
        if (f->page)
            rvx_pages_library()->take_layout(f);
        if (f->screen->canvas.covered)
            f->screen->canvas.covered(&f->ctx);
    }
    rvx_covers_rest();
    return result;
}
