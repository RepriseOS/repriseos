/* SPDX-License-Identifier: GPL-3.0-only */
/* Opens, shows and closes the screens of extensions and of the core. */

#include "screens.h"
#include "runtime/services/ui_timer.h"
#include "resident/string_equal.h"
#include "osos.h"

struct frame *rvx_top;
struct frame *rvx_closing;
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

/* Runs the screen's `closed`. Callbacks after it get a NULL arg, item and
 * list, and row -1. Destroy clears the controller. */
void rvx_screen_closed(struct frame *f)
{
    if (f->screen->closed)
        f->screen->closed(&f->ctx);
    f->ctx.arg = f->ctx.list = NULL;
    f->ctx.item = NULL;
    f->ctx.row = -1;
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
 * - Over another full screen or Cover Flow's kind the two share the
 *   template, which then would not move, so the whole screen slides.
 * - A full-screen canvas has no status bar. The whole screen slides, as
 *   Extras > Games opens a game, unless it reveals itself. */
static int slide_in(struct frame *f, u32 screen, u32 *layout,
                    enum core_template template, uint8_t from)
{
    int full =
        f->screen->kind == RV_SCREEN_KIND_CANVAS && f->screen->canvas.full_screen;
    u32 t = core_template(template);
    uint8_t transition = f->screen->transition;
    u32 shown = RV_FIELD(NATIVE_CALL(UI_GetLayoutManager)(), LayoutManager_layout, u32);
    int reveal = transition == RV_TRANSITION_REVEAL &&
                 (from == LayoutKind_Menu ||
                  (from == LayoutKind_SplitList && core_templates_coverless(shown)));
    if (transition == RV_TRANSITION_REVEAL)
        core_clone_reveal(screen, t, reveal);
    else
        core_clone_set_style(screen + 1, t,
                             transition == RV_TRANSITION_FROM_PANE &&
                                     from == LayoutKind_SplitList
                                 ? core_templates_enter_style(RES_Stopwatch_Template,
                                                              LayoutKind_SplitList)
                                 : -1,
                             -1);
    if ((full && !reveal) || from == LayoutKind_FullScreen ||
        from == LayoutKind_CoverFlow)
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
    if (f->screen->settled)
        f->screen->settled(&f->ctx);
    if (canvas && rvx_frame_of(controller) == f && !f->leaving && !f->covered)
        rvx_canvas_start_tick(f);
}

static void push_ended(struct frame *f, void *controller, void *e)
{
    if (!(f->push_wait & PUSH_LAYOUT_CHANGED) ||
        RV_FIELD(e, Event_kind, u32) != Event_Notification)
        return;
    void *notification = RV_FIELD(e, Event_notification, void *);
    if (notification &&
        RV_FIELD(notification, Notification_code, u32) == Notification_LayoutChanged) {
        rvx_advance_push(f, controller, PUSH_LAYOUT_CHANGED);
    }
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

/* Apple ends a game when a screen covers it, which clears the selected game.
 * Back on the game's screen it starts the selected game again, reads list
 * entry -1 and faults. The game's screen closes before another one opens. The
 * list the game was started from is below it. */
static int leave_game(void)
{
    void *top = rvx_top_controller();
    if (!top || ((u32 (*)(void *))osos_method(top, ScreenController_screen_id_method))(
                    top) != RES_Game_Screen)
        return 0;
    uint16_t *saved = &RV_FIELD(NATIVE_CALL(UI_GetLayoutManager)(),
                                LayoutManager_saved_transition, uint16_t);
    *saved = Transition_Instant;
    ((int (*)(void *, u32))ADDR_ScreenController_PopSelf)(top, 0);
    if (*saved == Transition_Instant)
        *saved = Transition_Standard;
    return 1;
}

static int present(struct frame *f, void *parent)
{
    rvx_canvas_drop();
    if (leave_game())
        parent = NULL;
    if (!parent) {
        void *nav = ((void *(*)(void))ADDR_Navigator_Get)();
        parent = nav ? *(void **)((uint8_t *)nav + 4) : NULL;
    }
    if (!parent) {
        osos_import_free(f);
        return NOT_FOUND;
    }
    f->parent = rvx_top;
    uint8_t from =
        RV_FIELD(NATIVE_CALL(UI_GetLayoutManager)(), LayoutManager_kind, uint8_t);
    f->split = core_lists_kind(f->screen->kind) && split_from(f->screen, parent);
    int native = f->screen->kind != RV_SCREEN_KIND_CANVAS &&
                 f->screen->kind != RV_SCREEN_KIND_STOCK;
    int dialog = f->screen->kind == RV_SCREEN_KIND_DIALOG;
    int status = f->screen->kind == RV_SCREEN_KIND_STATUS;
    int progress = status || f->screen->kind == RV_SCREEN_KIND_PROGRESS;
    if ((dialog && !rvx_dialog_valid(f->screen)) ||
        (progress && !f->screen->progress.message && !f->screen->progress.message_text)) {
        osos_import_free(f);
        return BAD_ARGUMENT;
    }
    if (f->screen->kind == RV_SCREEN_KIND_CHOICE) {
        int32_t row =
            rvx_row_of_choice(f, rvx_shown_value(f->ctx.self, f->screen->choice.key));
        f->selected = row >= 0 && (u32)row < rvx_row_count(f) ? (u32)row : 0;
    } else if (f->screen->kind == RV_SCREEN_KIND_SLIDER) {
        u32 value = rvx_shown_value(f->ctx.self, f->screen->choice.key);
        f->selected = value < f->screen->choice.count ? value : 0;
    }
    rvx_input_reset();
    void *c = NULL;
    if (native || f->screen->kind == RV_SCREEN_KIND_STOCK) {
        if (!native && f->screen->stock.screen != RV_STOCK_SCREEN_GAMES) {
            osos_import_free(f);
            return NOT_FOUND;
        }
        f->stock_methods = osos_import_alloc(12 + 0x200);
        if (f->stock_methods) {
            u32 screen, layout;
            if (!rvx_prepare_native(f, &screen, &layout)) {
                osos_import_free(f->stock_methods);
                osos_import_free(f);
                return NO_MEMORY;
            }
            rvx_top = f;
            /* A dialog comes up over the screen as the stock EU Volume Limit
             * question does. */
            int transition = dialog     ? Transition_ForegroundPush
                             : f->split ? Transition_Standard
                                        : Transition_ScreenPush;
            u32 opens_on = layout;
            if (f->screen->kind == RV_SCREEN_KIND_SLIDER)
                transition = slide_in(f, screen, &opens_on, CORE_TEMPLATE_SLIDER, from);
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
            u32 opens_on = layout;
            u32 transition = slide_in(f, screen, &opens_on, CORE_TEMPLATE_CANVAS, from);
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
        rvx_clear_bitmaps(f);
        osos_import_free(f);
        return NO_MEMORY;
    }
    f->ctx.controller = c;
    rvx_top = f;
    /* Settings > Language makes every text view read its string again, also
     * while its screen is closed. A closed screen answers with nothing. Its
     * views then lay out at zero height and skip their draw. The views of a
     * text page, a dialog, a progress or a status screen read their strings
     * again each time it opens. */
    if (f->screen->kind == RV_SCREEN_KIND_TEXT || dialog || progress)
        rvx_native_refresh(f);
    int initial =
        f->screen->kind == RV_SCREEN_KIND_DYNAMIC_LIST && f->screen->dynamic.initial;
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
    if (f->screen->opened)
        f->screen->opened(&f->ctx);
    if (track_push && rvx_frame_of(c) == f)
        rvx_advance_push(f, c, PUSH_OPENED);
    return OK;
}

static struct frame *frame(Pkg *p, void *arg)
{
    struct frame *f = osos_import_alloc(sizeof *f);
    if (f) {
        if (rvx_origin)
            f->ctx = *rvx_origin;
        else if (rvx_top)
            f->ctx = rvx_top->ctx;
        else
            f->ctx.row = -1;
        if (f->ctx.item) {
            for (unsigned i = 0; i < 6; i++)
                f->media_item[i] = ((const u32 *)f->ctx.item)[i];
            f->ctx.item = f->media_item;
        }
        f->ctx.self = p;
        f->ctx.arg = arg;
    }
    return f;
}

int rvx_open_core(const struct screen *s, void *arg, void *controller)
{
    struct frame *f = frame(NULL, arg);
    if (!f)
        return NO_MEMORY;
    f->module = 0;
    f->screen = s;
    return present(f, controller);
}

static int open_id(Pkg *p, const char *id, void *arg, void *controller)
{
    if (!id)
        return BAD_ARGUMENT;
    if (!p) {
        const struct screen *s = rvx_overlay_screen(id);
        int result = s ? rvx_open_core(s, arg, controller) : NOT_FOUND;
        if (result != OK)
            rvx_overlay_retire();
        return result;
    }
    /* A screen waiting to close stays instead of opening a second copy. */
    for (struct frame *f = rvx_top; f; f = f->parent)
        if (f->ctx.self == p && f->pop_pending && !f->leaving &&
            reprise_string_equal(f->screen->id, id)) {
            f->pop_pending = 0;
            f->ctx.arg = arg;
            rvx_native_refresh(f);
            return OK;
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
                struct frame *f = frame(p, arg);
                if (!f)
                    return NO_MEMORY;
                f->module = i;
                f->screen = screens + j;
                return present(f, controller);
            }
    }
    return NOT_FOUND;
}

int rvx_push(Pkg *p, const char *id, void *arg)
{
    return open_id(p, id, arg, rvx_origin ? rvx_origin->controller : NULL);
}

/* A covered screen pops from a timer once it is on top again. Apple defers a
 * covered controller's PopSelf to its next ScreenController_Enter, and a
 * Navigator_PopControllers pass that enters it, as on backlight on, then pops
 * twice and faults. */
enum { POP_POLL_MS = 250 };

static void pop_tick(struct rvx_ui_timer *timer)
{
    int waiting = 0;
    for (struct frame *f = rvx_top; f; f = f->parent)
        waiting |= f->pop_pending && !f->leaving;
    struct frame *f = rvx_shown();
    if (f && f->pop_pending && f->ctx.controller == rvx_top_controller()) {
        f->pop_pending = 0;
        ((int (*)(void *, u32))ADDR_ScreenController_PopSelf)(f->ctx.controller, 0);
    }
    if (waiting)
        rvx_ui_timer_arm(timer, POP_POLL_MS);
}

static struct rvx_ui_timer pop_timer = {.fired = pop_tick};

/* Closes `f`: at once when it is the shown screen, else once it is on top
 * again. */
void rvx_pop_frame(struct frame *f)
{
    if (!f || f->leaving)
        return;
    if (f->ctx.controller == rvx_top_controller() && f == rvx_shown()) {
        ((int (*)(void *, u32))ADDR_ScreenController_PopSelf)(f->ctx.controller, 0);
        return;
    }
    f->pop_pending = 1;
    rvx_ui_timer_arm(&pop_timer, POP_POLL_MS);
}

void rvx_pop(Pkg *p)
{
    struct frame *f = rvx_shown();
    while (f && f->ctx.self != p)
        f = f->parent;
    rvx_pop_frame(f);
}

/* ui_close: `p`'s newest open screen `id`. */
int rvx_close(Pkg *p, const char *id)
{
    for (struct frame *f = rvx_top; id && f; f = f->parent)
        if (f->ctx.self == p && !f->leaving &&
            reprise_string_equal(f->screen->id, id)) {
            rvx_pop_frame(f);
            return OK;
        }
    return NOT_FOUND;
}

/* ui_select: a dynamic list's row, clamped to its count; on a covered list it
 * is applied when the list shows again. */
void rvx_select(Pkg *p, const char *id, u32 row)
{
    for (struct frame *f = rvx_top; f; f = f->parent)
        if (f->ctx.self == p && id && f->screen->kind == RV_SCREEN_KIND_DYNAMIC_LIST &&
            reprise_string_equal(f->screen->id, id)) {
            if (f->ctx.controller == rvx_top_controller()) {
                rvx_highlight(f, row);
            } else {
                f->selected = row;
                f->select_pending = 1;
            }
            break;
        }
}

static int screen_open(u32 screen)
{
    void *c = rvx_top_controller();
    while (c && ((u32 (*)(void *))osos_method(c, ScreenController_screen_id_method))(c) !=
                    screen)
        c = RV_FIELD(c, ScreenController_below, void *);
    return c != NULL;
}

/* Some of Apple's screens leave with a pop to the menu their row is in: Volume
 * Limit and the lock screens to Settings, the dialog after a new lock code to
 * Extras. A Settings row may have moved to an extension's list, and the pop ends
 * there. A menu that is not open would take every screen with it and stop the
 * firmware: that pop ends on the Main menu. */
u32 rvx_pop_to_screen(u32 screen, u32 push_history, u32 skip_history, const void *next)
{
    for (struct frame *f = rvx_top; screen == RES_SettingsMenu_Main_Screen && f;
         f = f->parent)
        if (f->native && f->screen->kind == RV_SCREEN_KIND_LIST &&
            core_lists_stock_count(f->screen)) {
            screen = core_lists_screen_id(f->native, f->split);
            break;
        }
    if ((screen == RES_SettingsMenu_Main_Screen || screen == RES_ExtrasMenu_Screen) &&
        !screen_open(screen))
        screen = RES_MainMenus_Main_Screen;
    return rvx_next(next, screen, push_history, skip_history, 0, 0, 0);
}

/* A declared choice, multi-choice or slider screen for the setting, with its
 * own title and icon, instead of the one the core would make from the setting. */
static const struct screen *declared_setting_screen(Pkg *p, uint16_t key,
                                                    unsigned *module)
{
    for (unsigned i = 0; i < p->manifest->modules; i++) {
        const struct rvx_module *m = p->modules + i;
        if (!m->desc)
            continue;
        const struct screen *screens = m->desc->screens;
        for (u32 j = 0; j < m->desc->screen_count; j++) {
            const struct screen *s = screens + j;
            if ((s->kind == RV_SCREEN_KIND_CHOICE ||
                 s->kind == RV_SCREEN_KIND_MULTI_CHOICE ||
                 s->kind == RV_SCREEN_KIND_SLIDER) &&
                s->choice.key == key) {
                *module = i;
                return s;
            }
        }
    }
    return NULL;
}

/* Runs a row's selection; for a row that opens a screen, whether it did. */
int rvx_act(const struct context *ctx, const struct row *r, const struct pane *pane)
{
    Pkg *p = ctx->self;
    switch (r->kind) {
    case 0:
        return open_id(p, r->screen, NULL, ctx->controller);
    case 1:
        if (r->action)
            r->action(ctx);
        break;
    case 2: {
        /* A choice, multi-choice or slider screen of the setting opens: a
         * declared one, else the one a labelled int with a screen kind makes.
         * Otherwise Select steps a labelled int from the label the row shows
         * to the next shown one, as stock Shuffle and Repeat do, and flips
         * anything else. */
        const struct rvx_setting *s = rvx_declaration(p, r->key);
        unsigned module = 0;
        const struct screen *declared = declared_setting_screen(p, r->key, &module);
        int generated =
            s && s->type == RV_SETTING_TYPE_INT && s->labels && s->label_count &&
            (s->screen == RV_SCREEN_KIND_CHOICE || s->screen == RV_SCREEN_KIND_SLIDER ||
             s->screen == RV_SCREEN_KIND_MULTI_CHOICE);
        if (!declared && !generated) {
            int32_t v = rvx_shown_value(p, r->key);
            if (s && s->labels && s->label_count) {
                for (u32 n = 0; n < s->label_count; n++) {
                    v = (u32)v + 1 >= s->label_count ? 0 : v + 1;
                    if (rvx_value_shown(p, s, (u32)v))
                        break;
                }
            } else {
                v = !v;
            }
            /* A declared int without labels stays in its range. */
            if (s && s->type == RV_SETTING_TYPE_INT && !s->labels)
                rvx_set_int(p, r->key, v);
            else
                rvx_write_setting(p, r->key, RV_SETTING_TYPE_INT, &v, sizeof v);
        } else {
            struct frame *f = frame(p, NULL);
            if (!f)
                break;
            if (declared) {
                f->module = module;
                f->screen = declared;
            } else {
                f->screen = &f->setting_screen;
                f->setting_screen.title = s->label;
                f->setting_screen.kind = s->screen;
                f->setting_screen.choice.key = r->key;
                f->setting_screen.choice.labels = s->labels;
                f->setting_screen.choice.count = s->label_count;
                /* The opener's picture; a computed one gives none. */
                f->setting_screen.bitmap = pane && !pane->image ? pane->bitmap : NULL;
            }
            present(f, ctx->controller);
        }
        osos_ui_invalidate();
        break;
    }
    }
    return OK;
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
    /* A popped canvas draws once more: its `closed` waits for that draw or
     * the second grace tick. */
    int popped = f && f->screen->kind == RV_SCREEN_KIND_CANVAS;
    if (f && !popped)
        rvx_screen_closed(f);
    u32 result = orig(controller, mode);
    if (popped)
        rvx_canvas_popped(f);
    if (f) {
        struct frame **link = &rvx_top;
        while (*link && *link != f)
            link = &(*link)->parent;
        if (*link)
            *link = f->parent;
        rvx_input_forget(f);
        rvx_canvas_stop_tick(f);
        /* The pop destroys the controller before the transition draws the
         * screen once more, so the frame answers its properties for two more
         * grace ticks. */
        f->ctx.controller = NULL;
        f->retiring = 2;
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

static void retire(struct frame *f)
{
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
    rvx_clear_bitmaps(f);
    osos_import_free(f);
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
    /* A popped canvas that retires this tick runs `closed` while its frame
     * keeps its module loaded, and is forgotten before it is freed. */
    rvx_canvas_retiring();
    /* Before a list's canvas goes. */
    const struct rvx_media_list_calls *media = rvx_media_list_library();
    if (media && media->tick())
        waiting = 1;
    for (struct frame **link = &rvx_closing; *link;) {
        struct frame *f = *link;
        if (--f->retiring == 0) {
            *link = f->parent;
            retire(f);
            continue;
        }
        waiting = 1;
        link = &f->parent;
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
    if (f && leaving)
        f->leaving = 1;
    /* Without `leaving` another screen came over this one. */
    if (f && !leaving && f->screen->kind == RV_SCREEN_KIND_CANVAS && !f->covered &&
        f->ctx.controller) {
        f->covered = 1;
        if (f->screen->canvas.covered)
            f->screen->canvas.covered(&f->ctx);
    }
    return result;
}
