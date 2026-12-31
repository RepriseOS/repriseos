/* SPDX-License-Identifier: GPL-3.0-only */

/* One of Apple's screens as a page: its resources, and its controller, which stays
 * behind the page and never shows.
 *
 * A controller reads the row or button it answers from the selection model, and as it
 * opens it marks the current choice in the list or button bar of its screen. It gets
 * the page's row from here, and a view that is on no screen. */

#include "apple.h"

enum { NONE = UINT32_MAX };

const void *apple_resource(u32 type, u32 id)
{
    u32 bytes;
    return rvx_bank ? osos_resource_get(rvx_bank, type, id, &bytes) : NULL;
}

/* Calls `use` with each instance of `layout` and its views until it answers.
 * A question has no views. */
u32 apple_in_layout(u32 layout,
                    u32 (*use)(const void *views, const uint8_t *instance,
                               void *argument),
                    void *argument)
{
    const void *entries = apple_resource(Resource_SLyt, layout);
    struct core_block e, s;
    for (u32 i = 0; entries && i < core_blocks_count(entries); i++) {
        const void *instances =
            core_block_at(entries, i, &e)
                ? apple_resource(Resource_SSin, core_word_at(e.data, 0))
                : NULL;
        for (u32 j = 0; instances && j < core_blocks_count(instances); j++) {
            if (!core_block_at(instances, j, &s))
                continue;
            const void *views = apple_resource(
                Resource_VCvs, core_word_at(s.data, SsinInstance_view_bindings));
            u32 found = use(views, s.data, argument);
            if (found)
                return found;
        }
    }
    return 0;
}

int apple_is_status_bar(u32 template)
{
    return (template >= RES_StatusBarWhite_Template &&
            template <= RES_StatusBarWhite_Template_HalfWidth) ||
           template == RES_StatusBar_Template ||
           template == RES_NowPlaying_StatusBarWhite_Template;
}

/* The value of one option of a view, `none` without it. Not every block of a layout
 * holds options. */
static u32 option(const struct core_block *view, u32 wanted, u32 none)
{
    u32 at = 4, n = view->bytes >= 4 ? core_word_at(view->data, 0) : 0;
    while (n-- && at + 8 <= view->bytes) {
        u32 bytes = core_word_at(view->data, at),
            kind = core_word_at(view->data, at + 4);
        at += 8;
        if (bytes > view->bytes - at)
            return none;
        if (kind == wanted && bytes)
            return bytes >= 4 ? core_word_at(view->data, at) : view->data[at];
        at += (bytes + 3) & ~3u;
    }
    return none;
}

u32 apple_source_of(const struct core_block *view)
{
    return option(view, Resource_SORC, 0);
}

/* The options of the layout come before those of the screen, which win. */
int apple_view_text(const uint8_t *instance, const struct core_block *view, u32 *source)
{
    static const struct {
        u32 type, at;
    } options[] = {{Resource_VLyt, SsinInstance_layout_events_id},
                   {Resource_VCvs, SsinInstance_view_bindings}};

    if (view->kind != ViewType_Text || view->bytes < TextViewDescriptor_font + 4)
        return 0;
    u32 id = core_word_at(view->data, ViewDescriptor_id), visible = 1;
    *source = core_word_at(view->data, TextViewDescriptor_source);
    for (u32 i = 0; id && i < 2; i++) {
        const void *all =
            apple_resource(options[i].type, core_word_at(instance, options[i].at));
        struct core_block b;
        for (u32 j = 0; all && j < core_blocks_count(all); j++) {
            if (!core_block_at(all, j, &b) || b.kind != id)
                continue;
            *source = option(&b, Resource_SORC, *source);
            visible = option(&b, ViewOption_Visible, visible);
        }
    }
    return visible && *source;
}

/* The first source among a layout's views. */
static u32 text_in(const void *views)
{
    struct core_block view;
    u32 found = 0;
    for (u32 i = 0; views && !found && i < core_blocks_count(views); i++)
        if (core_block_at(views, i, &view))
            found = apple_source_of(&view);
    return found;
}

static u32 title_in(const void *views, const uint8_t *instance, void *argument)
{
    (void)argument;
    return apple_is_status_bar(core_word_at(instance, SsinInstance_template))
               ? text_in(views)
               : 0;
}

/* The definition inside a controller, whose place depends on the class. */
uint8_t *apple_definition(void *controller)
{
    u32 screen = rvx_screen_id(controller);
    for (u32 at = 0xb0; at < 0x100; at += 4)
        if (RV_FIELD(controller, at + ScreenDefinition_screen, u32) == screen)
            return (uint8_t *)controller + at;
    return NULL;
}

u32 apple_layout(void *controller)
{
    const uint8_t *d = apple_definition(controller);
    return d ? RV_FIELD(d, ScreenDefinition_layout, u32) : 0;
}

/* Texts. */

static int source_for(u32 sorc, u32 destination, struct source *out)
{
    u32 bytes;
    const void *all = apple_resource(Resource_SORC, sorc);
    const uint8_t *s =
        all ? core_block_with_word(all, SourceBinding_destination, destination, &bytes)
            : NULL;
    if (!s)
        return 0;
    out->service = core_word_at(s, SourceBinding_service);
    out->property = core_word_at(s, SourceBinding_property);
    return 1;
}

int apple_first_source(u32 sorc, struct source *out)
{
    struct core_block b;
    const void *all = apple_resource(Resource_SORC, sorc);
    if (!all || !core_block_at(all, 0, &b) || b.bytes < 12)
        return 0;
    out->service = core_word_at(b.data, SourceBinding_service);
    out->property = core_word_at(b.data, SourceBinding_property);
    return 1;
}

void *apple_service(u32 id, u32 interface)
{
    void *s = NATIVE_CALL(UI_FindServiceById)(id);
    return s ? NATIVE_CALL(Object_GetInterface)(s, interface) : NULL;
}

const char *apple_text(u32 sorc, u32 destination, int32_t inner)
{
    struct source s;
    if (!source_for(sorc, destination, &s))
        return NULL;
    if (inner >= 0 && s.service != Service_String) {
        void *indexed = apple_service(s.service, Interface_ResourceService);
        return indexed ? NATIVE_CALL(ResourceService_GetIndexedResource)(
                             indexed, Property_String, s.property, (u32)inner)
                       : NULL;
    }
    void *plain = apple_service(s.service, Interface_Model);
    return plain ? NATIVE_CALL(ResourceService_GetString)(plain, s.property) : NULL;
}

struct frame *apple_frame(const struct context *ctx)
{
    return (struct frame *)((uintptr_t)ctx - __builtin_offsetof(struct frame, ctx));
}

const char *apple_title(const struct context *ctx)
{
    return apple_title_of(apple_frame(ctx)->stock_controller);
}

const char *apple_title_of(void *c)
{
    u32 sorc = c ? apple_in_layout(apple_layout(c), title_in, NULL) : 0;
    return sorc ? apple_text(sorc, SourceDestination_Title, -1) : NULL;
}

/* The stand-in. While Apple's controller runs, the selection model answers for the page:
 * the highlighted row, and for every view one that is on no screen. The controller marks
 * the current choice in that view, and the page takes the mark. A pop shows other
 * screens before the controller returns, and those get the model's own answers. */

struct stand_in {
    int32_t row, inner;

    struct {
        const uintptr_t *methods;
        u32 rest[OptionBarView_selected / 4];
    } view;

    u32 marked;
    uint8_t in_pop; /* began while a pop ran */
    uint8_t note;   /* the notes service reads the text a view has: none here */
    struct stand_in *outer;
};

static struct stand_in *now;

static int popping(void)
{
    return RV_FIELD(NATIVE_CALL(Navigator_Get)(), Navigator_popping, uint8_t) != 0;
}

enum { ROW, INNER, VIEW, VIEW_BELOW, FOCUSED, ANSWERS };

static uintptr_t own_answers[ANSWERS]; /* the selection model's */

static uintptr_t answer(u32 which, void *selection, uintptr_t a, uintptr_t b,
                        uintptr_t given)
{
    if (now->in_pop || !popping())
        return given;
    return ((uintptr_t (*)(void *, uintptr_t, uintptr_t))own_answers[which])(selection,
                                                                             a, b);
}

static PATCH_ARM uintptr_t given_row(void *selection)
{
    return answer(ROW, selection, 0, 0, (uintptr_t)now->row);
}

static PATCH_ARM uintptr_t given_inner(void *selection)
{
    return answer(INNER, selection, 0, 0, (uintptr_t)now->inner);
}

static PATCH_ARM uintptr_t given_view(void *selection, u32 id)
{
    return answer(VIEW, selection, id, 0, (uintptr_t)&now->view);
}

static PATCH_ARM uintptr_t given_view_below(void *selection, uintptr_t view, u32 id)
{
    return answer(VIEW_BELOW, selection, view, id, (uintptr_t)&now->view);
}

static PATCH_ARM uintptr_t given_focused(void *selection)
{
    return answer(FOCUSED, selection, 0, 0, (uintptr_t)&now->view);
}

static PATCH_ARM void *view_interface(void *object, u32 interface)
{
    /* Next and Previous scroll a text back that is scrolled. This one never is. */
    return interface == Interface_OptionBar || interface == Interface_List ||
                   interface == Interface_TextView
               ? object
               : NULL;
}

static PATCH_ARM void mark_row(void *list, u32 row)
{
    (void)list;
    now->marked = row;
}

static const struct {
    u32 offset;
    uintptr_t method;
} answers[ANSWERS] = {
    [ROW] = {SelectionModel_current_index_method, (uintptr_t)given_row},
    [INNER] = {SelectionModel_current_item_index_method, (uintptr_t)given_inner},
    [VIEW] = {SelectionModel_find_view_method, (uintptr_t)given_view},
    [VIEW_BELOW] = {SelectionModel_find_view_below_method, (uintptr_t)given_view_below},
    [FOCUSED] = {SelectionModel_focused_view_method, (uintptr_t)given_focused},
};

/* NULL gives the selection model back to the screen. */
static void answer_with(struct stand_in *next)
{
    uintptr_t *slots = RV_FIELD(NATIVE_CALL(UI_GetSelectionModel)(), 0, uintptr_t *);
    for (u32 i = 0; i < ANSWERS; i++) {
        uintptr_t *slot = slots + answers[i].offset / 4;
        if (!now && next)
            own_answers[i] = *slot;
        if (!now != !next)
            *slot = next ? answers[i].method : own_answers[i];
    }
    now = next;
}

int page_apple_runs(void)
{
    return now != NULL;
}

void *page_stand_in_aside(void)
{
    struct stand_in *kept = now;
    answer_with(NULL);
    return kept;
}

void page_stand_in_back(void *kept)
{
    answer_with(kept);
}

/* The page's row is the highlighted one until stand_in_ends. */
static void stand_in_begins(struct stand_in *s, struct frame *f)
{
    static const uintptr_t methods[ListInterface_select_method / 4 + 1] = {
        [Object_interface_method / 4] = (uintptr_t)view_interface,
        [ListInterface_select_method / 4] = (uintptr_t)mark_row,
    };
    /* The notes service takes a row for one of the list of notes. */
    *s = (struct stand_in){.row = f->drawn->note_open ? -1 : (int32_t)f->selected,
                           .inner = page_list_inner(f),
                           .view.methods = methods,
                           .marked = NONE,
                           .in_pop = popping(),
                           .note = f->drawn->note_open,
                           .outer = now};
    /* The alarm reads the button here, the questions get the row. */
    RV_FIELD(&s->view, OptionBarView_selected, u32) =
        f->page == &page_apple_alarm ? f->selected : NONE;
    answer_with(s);
}

/* The row or button the controller marked, NONE for none. */
static u32 stand_in_ends(struct stand_in *s)
{
    answer_with(s->outer);
    return s->marked != NONE ? s->marked
                             : RV_FIELD(&s->view, OptionBarView_selected, u32);
}

void apple_load_layout(void *controller, u32 layout)
{
    const uint8_t *d = apple_definition(controller);
    if (d && layout)
        rvx_load_events(controller, (u32)(d - (const uint8_t *)controller), layout);
}

static PATCH_ARM void no_name(void *event, void *name)
{
    (void)event;
    (void)name;
}

/* What the controller hears once its layout is on screen. */
static void layout_shown(void *controller, u32 reason)
{
    uint8_t *d = apple_definition(controller);
    if (!d)
        return;
    RV_FIELD(d, ScreenDefinition_show_reason, uint8_t) = (uint8_t)reason;
    static const uintptr_t methods[Event_build_name_method / 4 + 1] = {
        [Event_build_name_method / 4] = (uintptr_t)no_name};
    u32 notice[2] = {0, Notification_LayoutShown};
    u32 event[8] = {(u32)(uintptr_t)methods, Event_Notification,
                    (u32)(uintptr_t)notice};
    ((int (*)(void *, void *))osos_method(controller, ScreenController_event_method))(
        controller, event);
}

struct activation {
    unsigned method;
    u32 for_good; /* opens or closes, else only covered by another screen */
};

static int run_activation(void *controller, const void *argument)
{
    const struct activation *a = argument;
    ((u32 (*)(void *, u32))osos_method(controller, a->method))(controller, a->for_good);
    if (a->method == ScreenController_activate_method)
        layout_shown(controller, a->for_good ? ShowReason_Push : ShowReason_Return);
    return 1;
}

/* Apple's controller takes its model as it becomes active. With the flag it shows
 * no layout. A screen of text without a model stays as it is: the class of the Genius
 * ones would go on to the screen a menu asked for. */
static void activate(void *c, unsigned method, u32 for_good)
{
    if (page_text_fits(c) && !page_text_runs(c))
        return;
    const struct activation a = {method, for_good};
    uint16_t *saved = rvx_saved_transition();
    uint16_t before = *saved;
    RV_FIELD(c, ScreenController_pass_through, uint8_t) = 1;
    page_run_as(c, 1, run_activation, &a);
    *saved = before;
}

/* The controller moved to another of its layouts, which the page shows next. */
static void follow(struct frame *f, void *controller, u32 layout)
{
    uint8_t *d = apple_definition(controller);
    if (!d)
        return;
    RV_FIELD(d, ScreenDefinition_layout, u32) = layout;
    apple_load_layout(controller, layout);
    int question = page_question_fits(controller);
    page_turn_into(f, question ? &page_apple_question : &page_apple_list);
    f->selected = question ? 0 : page_list_initial(&f->ctx);
    page_redraw(f);
}

/* One controller can open the page of another while it runs. */
static struct page_wishes swap_wishes(struct page_wishes next)
{
    struct page_wishes w = page_asked;
    page_asked = next;
    return w;
}

/* Makes the controller active as its screen shows, and does what it asks for. The row
 * or button it marks, NONE for none. */
static u32 show(struct frame *f, u32 for_good)
{
    void *c = f->stock_controller;
    struct stand_in s;
    if (!c)
        return NONE;
    rvx_guard_previews();
    struct page_wishes outer = swap_wishes((struct page_wishes){0});
    stand_in_begins(&s, f);
    activate(c, ScreenController_activate_method, for_good);
    u32 marked = stand_in_ends(&s);
    struct page_wishes asked = swap_wishes(outer);
    if (asked.close)
        rvx_pop_later(f);
    else if (asked.layout)
        follow(f, c, asked.layout);
    return marked;
}

static void select_row(struct frame *f, u32 row)
{
    u32 rows = page_count(f);
    f->selected = row < rows ? row : rows ? rows - 1 : 0;
    page_redraw(f);
}

void apple_opened(const struct context *ctx)
{
    struct frame *f = apple_frame(ctx);
    u32 marked = show(f, 1);
    select_row(f, marked != NONE                ? marked
                  : f->page == &page_apple_list ? page_list_initial(ctx)
                                                : f->selected);
}

void apple_closed(const struct context *ctx)
{
    void *c = apple_frame(ctx)->stock_controller;
    if (c)
        activate(c, ScreenController_deactivate_method, 1);
}

void page_apple_covered(struct frame *f)
{
    f->drawn->covered_row = f->selected;
    if (f->stock_controller && !page_is_slider(f->page))
        activate(f->stock_controller, ScreenController_deactivate_method, 0);
}

/* A controller that has nothing more to ask closes itself here. Others read again
 * what the screen above may have changed. */
void page_apple_uncovered(struct frame *f)
{
    const struct screen *before = f->page;
    if (page_is_slider(before)) {
        page_redraw(f);
        return;
    }
    u32 marked = show(f, 0);
    if (before == &page_apple_text && f->page == before)
        page_text_read(f);
    select_row(f, marked != NONE      ? marked
                  : f->page == before ? f->drawn->covered_row
                                      : f->selected);
    if (f->page == &page_apple_alarm)
        page_alarm_shows();
}

/* Runs `events` of Apple's controller with the highlighted row chosen. */
int apple_answer(struct frame *f, int (*events)(struct frame *f, void *argument),
                 void *argument)
{
    void *top = rvx_top_controller(), *c = f->stock_controller;
    struct stand_in s;
    if (f->page == &page_apple_alarm && page_alarm_changed(f))
        return 1;
    u32 slides = rvx_slide_begin(1);
    apple_load_layout(c, apple_layout(c));
    struct page_wishes outer = swap_wishes((struct page_wishes){0});
    stand_in_begins(&s, f);
    int handled = events(f, argument);
    u32 marked = stand_in_ends(&s);
    struct page_wishes asked = swap_wishes(outer);
    rvx_slide_end(slides);
    if (rvx_frame_of(top) != f)
        return 1;
    if (asked.close) {
        rvx_pop_frame(f);
        return 1;
    }
    if (asked.layout && rvx_top_controller() == top)
        follow(f, c, asked.layout);
    else if (marked != NONE)
        select_row(f, marked);
    return handled;
}

/* Buttons. Apple's layout can bind them, and then the page leaves them to it. */

static int run_named(struct frame *f, void *name)
{
    return page_run_event(f->stock_controller, name, 1) == RV_OK;
}

static int run_select(struct frame *f, void *unused)
{
    (void)unused;
    return page_run_event(f->stock_controller, NULL, 1) == RV_OK;
}

void page_apple_select(struct frame *f)
{
    if (f->drawn->note)
        page_note_menu(f);
    else if (f->stock_controller && !page_text_joined(f->stock_controller))
        apple_answer(f, run_select, NULL);
}

int page_apple_button(struct frame *f, const struct input *in)
{
    static const char *const released[] = {
        [RV_BUTTON_MENU] = "button.menu.up",
        [RV_BUTTON_PLAY] = "button.playpause.up",
        [RV_BUTTON_NEXT] = "button.next.up",
        [RV_BUTTON_PREVIOUS] = "button.prev.up",
    };
    void *c = f->stock_controller, *controller = f->ctx.controller;
    uint8_t *taken = &f->drawn->taken, bit = (uint8_t)(1u << in->button);
    const char *name =
        in->button < sizeof released / sizeof *released ? released[in->button] : NULL;
    if (!c || !name || page_text_joined(c))
        return 0;
    int press = in->kind == RV_INPUT_KIND_PRESS;
    if (in->kind == RV_INPUT_KIND_LONG_PRESS && in->button == RV_BUTTON_MENU)
        name = "button.menu.pressandhold";
    else if (!press && in->kind != RV_INPUT_KIND_RELEASE)
        return 0;
    int release = in->kind == RV_INPUT_KIND_RELEASE;
    if (press)
        f->menu_kept = 0;
    if (release && !(*taken & bit))
        return 0;
    *taken &= (uint8_t)~bit;
    apple_load_layout(c, apple_layout(c));
    u32 contact = page_text_contact(c);
    int row = in->button == RV_BUTTON_PLAY && f->page == &page_apple_list;
    int bound = row && page_list_plays(f, release);
    if (!bound && page_event_bound(c, name)) {
        bound = 1;
        if (!press)
            apple_answer(f, run_named, (void *)name);
    }
    if (bound && press)
        *taken |= bit;
    if (rvx_frame_of(controller) != f)
        return 1;
    if (bound && !press && f->page == &page_apple_text &&
        (contact == NONE || page_text_contact(c) != contact)) {
        f->drawn->page.scroll = 0;
        f->drawn->page.scroll_max = 0; /* until the next draw measures the text */
        page_text_read(f);
    }
    if (bound && !press)
        page_redraw(f);
    if (bound && !press && !release)
        f->menu_kept = 1;
    return bound || release;
}

struct nth {
    u32 left; /* the texts to pass over */
    const char *text;
};

static u32 nth_text(const void *views, const uint8_t *instance, void *argument)
{
    (void)views;
    struct nth *n = argument;
    u32 template = core_word_at(instance, SsinInstance_template), sorc;
    const void *described =
        apple_is_status_bar(template) ? NULL : apple_resource(Resource_View, template);
    struct core_block b;
    for (u32 i = 0; described && i < core_blocks_count(described); i++) {
        if (!core_block_at(described, i, &b) || !apple_view_text(instance, &b, &sorc))
            continue;
        const char *text = apple_text(sorc, SourceDestination_Title, -1);
        if (!text || !*text || n->left--)
            continue;
        n->text = text;
        return 1;
    }
    return 0;
}

/* The texts of a layout without rows, such as "No Events". */
const char *page_apple_empty(struct frame *f, u32 index)
{
    void *c = f->stock_controller;
    struct nth n = {index, NULL};
    if (c)
        apple_in_layout(apple_layout(c), nth_text, &n);
    return n.text;
}

const struct screen *page_apple_screen(void *controller)
{
    if (rvx_frame_of(controller))
        return NULL;
    u32 screen = rvx_screen_id(controller);
    if (screen == RES_Alarms_Alarm_Clock_Triggered_Screen)
        return page_alarm_opens(controller) ? &page_apple_alarm : NULL;
    if (screen == RES_Settings_Brightness_Screen ||
        screen == RES_Settings_VolumeLimit_Screen)
        return !page_draws_sliders()                      ? NULL
               : screen == RES_Settings_Brightness_Screen ? &page_apple_brightness
                                                          : &page_apple_limit;
    if (page_text_fits(controller))
        return page_draws_text() && page_note_ready(controller) ? &page_apple_text
                                                                : NULL;
    /* Locks and the film player hold questions among other layouts. */
    if (page_question_fits(controller))
        return screen == RES_NowPlaying_Screen_Video_TVOut ? NULL
                                                           : &page_apple_question;
    return page_list_fits(controller) ? &page_apple_list : NULL;
}
