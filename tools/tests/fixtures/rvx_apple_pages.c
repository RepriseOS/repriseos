/* SPDX-License-Identifier: GPL-3.0-only */
/* Apple's lists, questions and pages of text as pages: which screens become one, their
 * rows, texts and buttons, the row they open on and the events of a choice. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
#include "../../../core/runtime/ui/native/native_ui.h"
#undef _Static_assert
#undef NATIVE_CALL
#define NATIVE_CALL(name) host_##name
#define rvx_saved_transition host_saved
#define rvx_load_events host_load_events

/* The resources and services of the test. */
enum { COUNTED = 0x8900, PLAIN = 0x6d00, SCREEN = 0x700, LAYOUT = 0x701 };

struct list {
    u32 count;

    struct {
        u32 kind, bytes;
        const void *data;
    } block[4];
};

#define osos_resource_get host_resource
static const void *host_resource(void *bank, u32 type, u32 id, u32 *bytes);
static void *host_ResourceService_FindResource(void *s, u32 type, u32 id,
                                               uint8_t *found);
static void *host_UI_FindServiceById(u32 id);
static void *host_Object_GetInterface(void *object, u32 interface);
static void *host_ResourceService_GetResource(void *s, u32 type, u32 property);
static const char *host_ResourceService_GetString(void *s, u32 property);
static void *host_ResourceService_GetIndexedResource(void *s, u32 type, u32 property,
                                                     u32 row);
static void *host_SettingsModel_GetInstance(void);
static void *host_ContactsModel_Get(void);
static const char *host_SettingsModel_FormatBytes(void *model, uint64_t bytes);
static void *host_UI_GetSelectionModel(void);
static void *host_Navigator_Get(void);
static void *host_AlarmsService_Get(void);
static uint16_t *host_saved(void);
static void host_load_events(void *controller, u32 definition, u32 layout);

/* The header of the runtime's screens calls the firmware in functions of these names. */
#undef rvx_saved_transition
#undef rvx_load_events
#define rvx_saved_transition unused_saved
#define rvx_load_events unused_load
static uint8_t app[App_disk_mode_state + 1] = {[App_disk_mode_state] = DiskModeState_Idle};
static void *app_pointer = app;
static uint8_t backlight = BacklightState_On;
#undef ADDR_Backlight_state
#define ADDR_Backlight_state (&backlight)
#undef ADDR_App
#define ADDR_App (&app_pointer)
static void *host_UI_GetLayoutManager(void);
static void *host_ScreenDefinition_GetOrInsertLayout(void *d, u32 layout);
static void host_Controller_AssignEventMap(void *c, void *events);
static void host_UI_ClearLayoutEventTables(void *layout);
#include "../../../core/runtime/ui/screens.h"
#undef rvx_saved_transition
#undef rvx_load_events
#define rvx_saved_transition host_saved
#define rvx_load_events host_load_events

#define osos_import_alloc malloc
#define osos_import_free free

static int microphone, memos;
static void *host_VoiceMemos_Get(void) { return &memos; }
static int host_VoiceMemos_HasMicrophone(void *m) { return m && microphone; }
static uint32_t host_VoiceMemos_GetRecordingCount(void *m)
{
    return *(const uint32_t *)m;
}

#include "../../../core/runtime/libraries/pages/apple.c"
#include "../../../core/runtime/libraries/pages/questions.c"
#include "../../../core/runtime/libraries/pages/lists.c"
/* text.c has names of its own that apple.c has too. */
#define NONE TEXT_NONE
#include "../../../core/runtime/libraries/pages/text.c"
#undef NONE
#define ANSWERS ALARM_ANSWERS
#undef ADDR_Lcd_powered_off
#define ADDR_Lcd_powered_off &lcd_off
static uint32_t lcd_off;
#include "../../../core/runtime/libraries/pages/alarm.c"
#undef ANSWERS

/* What the page of a note does is in rvx_note_pages.c. */
static int note_fits = 1, note_menus;

int page_note_ready(void *controller)
{
    assert(page_text_fits(controller));
    return note_fits;
}

int page_note_read(struct frame *f)
{
    return f->drawn->note != NULL;
}

void page_note_free(struct frame *f)
{
    f->drawn->note = NULL;
}

u32 page_note_count(const struct frame *f)
{
    (void)f;
    return 1;
}

void page_note_row(const struct frame *f, u32 index, struct rv_page_row *out)
{
    (void)f;
    assert(!index);
    out->label = "a note";
    out->value = "";
}

const char *page_note_title(const struct frame *f)
{
    return f->drawn->note ? "its title" : NULL;
}

void page_note_menu(struct frame *f)
{
    (void)f;
    note_menus++;
}

static void *host_UI_GetLayoutManager(void)
{
    return NULL;
}

static void *host_ScreenDefinition_GetOrInsertLayout(void *d, u32 l)
{
    (void)d, (void)l;
    return NULL;
}

static void host_Controller_AssignEventMap(void *c, void *e)
{
    (void)c, (void)e;
}

static void host_UI_ClearLayoutEventTables(void *l)
{
    (void)l;
}

void *rvx_bank = &rvx_bank;
struct frame *rvx_top;
struct page_wishes page_asked;
static uint16_t transition = 5;

static uint16_t *host_saved(void)
{
    return &transition;
}

static struct {
    u32 type, id;
    const struct list *list;
} resources[64];

static unsigned resource_count;

static void put(u32 type, u32 id, const struct list *list)
{
    assert(resource_count < sizeof resources / sizeof *resources);
    resources[resource_count].type = type;
    resources[resource_count].id = id;
    resources[resource_count++].list = list;
}

static const void *host_resource(void *bank, u32 type, u32 id, u32 *bytes)
{
    (void)bank;
    *bytes = 0;
    for (unsigned i = 0; i < resource_count; i++)
        if (resources[i].type == type && resources[i].id == id)
            return resources[i].list;
    return NULL;
}

uint32_t core_blocks_count(const void *list)
{
    return ((const struct list *)list)->count;
}

int core_block_at(const void *list, uint32_t i, struct core_block *out)
{
    const struct list *l = list;
    if (i >= l->count)
        return 0;
    *out = (struct core_block){l->block[i].data, l->block[i].bytes, l->block[i].kind};
    return 1;
}

uint32_t core_word_at(const void *data, uint32_t offset)
{
    uint32_t v;
    memcpy(&v, (const uint8_t *)data + offset, sizeof v);
    return v;
}

const uint8_t *core_block_with_word(const void *list, uint32_t offset, uint32_t id,
                                    uint32_t *bytes)
{
    struct core_block b;
    for (u32 i = 0; core_block_at(list, i, &b); i++)
        if (core_word_at(b.data, offset) == id) {
            *bytes = b.bytes;
            return b.data;
        }
    return NULL;
}

void core_row_event_name(char *name, unsigned bytes, uint32_t item, const char *suffix)
{
    snprintf(name, bytes, "%u%s", item, suffix);
}

static int services[3];
static u32 counted = 3;
#define osos_resource_get host_resource
static const void *host_resource(void *bank, u32 type, u32 id, u32 *bytes);
static void *host_ResourceService_FindResource(void *s, u32 type, u32 id,
                                               uint8_t *found);

static void *host_UI_FindServiceById(u32 id)
{
    return id == COUNTED          ? &services[0]
           : id == PLAIN          ? &services[1]
           : id == Service_String ? &services[2]
                                  : NULL;
}

static void *host_Object_GetInterface(void *object, u32 interface)
{
    assert(interface == Interface_Model || interface == Interface_ResourceService);
    return object;
}

static void *host_ResourceService_GetResource(void *s, u32 type, u32 property)
{
    (void)property;
    assert(s == &services[0] && type == Property_Count);
    return (void *)(uintptr_t)counted;
}

static const char *host_ResourceService_GetString(void *s, u32 property)
{
    static char text[16];
    snprintf(text, sizeof text, "%s%u", s == &services[2] ? "s" : "m", property);
    return text;
}

static void *host_ResourceService_GetIndexedResource(void *s, u32 type, u32 property,
                                                     u32 row)
{
    static char text[16];
    assert(s == &services[0]);
    if (type == Property_Layout)
        return (void *)(uintptr_t)(row ? MenuRowStyle_TwoLineSubmenu
                                       : MenuRowStyle_Text);
    snprintf(text, sizeof text, "c%u.%u", property, row);
    return text;
}

static int32_t current = -1;

static void *host_ResourceService_FindResource(void *s, u32 type, u32 id,
                                               uint8_t *found)
{
    assert(s == &services[0] && type == Property_CurrentIndex && id == 7);
    *found = current >= 0;
    return (void *)(intptr_t)current;
}

/* A controller with its screen definition at 0xb4, and what it is asked. */
static struct {
    const uintptr_t *methods;
    uint8_t rest[0x140];
} apple;

static uintptr_t model_methods[0x180 / 4];

static struct {
    uintptr_t *methods;
} model = {model_methods};

static void *host_UI_GetSelectionModel(void)
{
    return &model;
}

static u32 opens = 1, closes_itself, asks_to_close;
static char events[256];
static u32 loaded[4], loads, goes_to, turned, marks_with, returned;

static uint8_t navigator[0x40];

static void *host_Navigator_Get(void)
{
    return navigator;
}

static int32_t stock_row(void *m)
{
    (void)m;
    return -1;
}

static void *stock_find(void *m, u32 id)
{
    (void)m, (void)id;
    return NULL;
}

static void *stock_below(void *m, void *v, u32 id)
{
    (void)m, (void)v, (void)id;
    return NULL;
}

static void host_load_events(void *controller, u32 definition, u32 layout)
{
    assert(controller == &apple && definition == 0xb4);
    loaded[loads++ % 4] = layout;
}

static u32 activated(void *controller, u32 entering)
{
    assert(controller == &apple && entering == opens);
    assert(RV_FIELD(controller, ScreenController_pass_through, uint8_t) == 1);
    transition = 9;
    page_asked.close = !entering && closes_itself;
    if (marks_with == Interface_OptionBar) {
        uintptr_t *slot = *(uintptr_t **)host_UI_GetSelectionModel();
        void *bar = ((void *(*)(void *, void *,
                                u32))slot[SelectionModel_find_view_below_method / 4])(
            &model, NULL, 1);
        void *(*interface)(void *, u32) =
            (void *(*)(void *, u32))osos_method(bar, Object_interface_method);
        assert(!interface(bar, Interface_Model));
        RV_FIELD(interface(bar, Interface_OptionBar), OptionBarView_selected, u32) = 1;
    } else if (marks_with == Interface_TextView) {
        uintptr_t *slot = *(uintptr_t **)host_UI_GetSelectionModel();
        void *text = ((void *(*)(void *, void *,
                                 u32))slot[SelectionModel_find_view_below_method / 4])(
            &model, NULL, 1);
        assert(((void *(*)(void *, u32))osos_method(text, Object_interface_method))(
            text, Interface_TextView));
    }
    return 1;
}

static u32 deactivated(void *controller, u32 leaving)
{
    (void)controller, (void)leaving;
    return 1;
}

static int heard(void *controller, void *event)
{
    assert(RV_FIELD(event, InputEvent_kind, u32) == Event_Notification);
    returned = RV_FIELD(controller, 0xb4 + ScreenDefinition_show_reason, uint8_t);
    if (marks_with == Interface_List) {
        uintptr_t *slot = *(uintptr_t **)host_UI_GetSelectionModel();
        void *list =
            ((void *(*)(void *, u32))slot[SelectionModel_find_view_method / 4])(&model,
                                                                                1);
        ((void (*)(void *, u32))osos_method(list, ListInterface_select_method))(list,
                                                                                2);
    }
    return 0;
}

static uintptr_t apple_methods[0x140 / 4];

int page_run_as(void *controller, int stand_in, int (*job)(void *, const void *),
                const void *argument)
{
    assert(controller == &apple && stand_in);
    return job(controller, argument) ? RV_OK : RV_NOT_FOUND;
}

static const char *taken;
static u32 button_read; /* the one an event found in the button bar */

int page_event_bound(void *controller, const char *name)
{
    assert(controller == &apple);
    return taken && !strcmp(taken, name);
}

static u32 shared_row, chosen_stock;

int page_opens_row(u32 item)
{
    return item == shared_row;
}

int page_choose_stock(u32 item)
{
    chosen_stock = item;
    return RV_OK;
}

int page_run_event(void *controller, const char *name, int stand_in)
{
    char line[64];
    uintptr_t *slot = *(uintptr_t **)host_UI_GetSelectionModel();
    int32_t row =
        ((int32_t (*)(void *))slot[SelectionModel_current_index_method / 4])(&model);
    int32_t inner = ((
        int32_t (*)(void *))slot[SelectionModel_current_item_index_method / 4])(&model);
    assert(controller == &apple && stand_in);
    snprintf(line, sizeof line, "%s(%d,%d) ", name ? name : "select", row, inner);
    strcat(events, line);
    void *bar = ((void *(*)(void *, void *, u32))
                     slot[SelectionModel_find_view_below_method / 4])(&model, NULL, 1);
    button_read = RV_FIELD(bar, OptionBarView_selected, u32);
    if (goes_to && (!name || strstr(name, "delayed")))
        page_asked.layout = goes_to;
    page_asked.close |= (uint8_t)asks_to_close;
    /* Another screen opens: the model answers for that one, and then for this again. */
    void *kept = page_stand_in_aside();
    assert(slot[SelectionModel_current_index_method / 4] == (uintptr_t)stock_row);
    assert(slot[SelectionModel_focused_view_method / 4] == (uintptr_t)stock_row);
    page_stand_in_back(kept);
    /* A pop shows other screens, which ask the model for their own views. */
    navigator[Navigator_popping] = 1;
    assert(((int32_t (*)(void *))slot[SelectionModel_current_index_method / 4])(
               &model) == -1);
    assert(!((void *(*)(void *, u32))slot[SelectionModel_find_view_method / 4])(&model,
                                                                                1));
    navigator[Navigator_popping] = 0;
    assert(((int32_t (*)(void *))slot[SelectionModel_current_index_method / 4])(
               &model) == row);
    return !name || strcmp(name, "20.chosen") ? RV_OK : RV_NOT_FOUND;
}

static struct frame page;
static struct rvx_page drawn;
static u32 closed, closes_later;

void rvx_pop_frame(struct frame *f)
{
    assert(f == &page && !page_asked.close);
    closed++;
}

void rvx_pop_later(struct frame *f)
{
    assert(f == &page && !page_asked.close);
    closes_later++;
}

u32 page_count(struct frame *f)
{
    return page_is_question(f->page) ? page_question_count(f)
                                     : page_apple_list.dynamic.count(&f->ctx);
}

static int own_frame;

struct frame *rvx_frame_of(void *c)
{
    return c == &page || (own_frame && c == &apple) ? &page : NULL;
}

u32 rvx_screen_id(void *c)
{
    return RV_FIELD(c, 0xb4 + ScreenDefinition_screen, u32);
}

void *rvx_top_controller(void)
{
    return &page;
}

void rvx_guard_previews(void)
{
}

u32 rvx_slide_begin(int leaving)
{
    return (u32)leaving;
}

void rvx_slide_end(u32 slides)
{
    assert(slides == 1);
}

static u32 redraws;

void page_redraw(struct frame *f)
{
    assert(f == &page);
    redraws++;
}

void page_turn_into(struct frame *f, const struct screen *s)
{
    assert(f == &page);
    turned = s->kind;
    f->page = s;
}

/* Tables. */
static uint8_t rows[4][MenuRow_bytes];

static void menu_row(unsigned i, u32 id, u32 title, u32 style, int visible, int counts)
{
    memset(rows[i], 0, sizeof rows[i]);
    memcpy(rows[i] + MenuRow_id, &id, 4);
    memcpy(rows[i] + MenuRow_title, &title, 4);
    memcpy(rows[i] + MenuRow_style, &style, 4);
    rows[i][MenuRow_visible] = (uint8_t)visible;
    rows[i][MenuRow_title_from_model] = (uint8_t)counts;
}

#define SOURCE(name, destination, service, property)                                   \
    static u32 name[3];                                                                \
    name[SourceBinding_destination / 4] = (destination);                               \
    name[SourceBinding_service / 4] = (service);                                       \
    name[SourceBinding_property / 4] = (property)

static void screen(u32 id, u32 layout)
{
    RV_FIELD(&apple, 0xb4 + ScreenDefinition_screen, u32) = id;
    RV_FIELD(&apple, 0xb4 + ScreenDefinition_layout, u32) = layout;
}

static void test_list(void)
{
    static u32 binding[2] = {0, 0x50};
    static struct list bound = {1, {{ViewBinding_ItemTable, 8, binding}}};
    static struct list items = {4,
                                {{0, MenuRow_bytes, rows[0]},
                                 {0, MenuRow_bytes, rows[1]},
                                 {0, MenuRow_bytes, rows[2]},
                                 {0, MenuRow_bytes, rows[3]}}};
    SOURCE(first, SourceDestination_Title, Service_String, 1);
    SOURCE(first_value, SourceDestination_InlineValue, PLAIN, 2);
    SOURCE(last, SourceDestination_Title, COUNTED, 7);
    static struct list one, more;
    one = (struct list){2, {{0, 12, first}, {0, 12, first_value}}};
    more = (struct list){1, {{0, 12, last}}};
    put(Resource_VSlt, SCREEN, &bound);
    put(Resource_ITEM, 0x50, &items);
    put(Resource_SORC, 0x60, &one);
    put(Resource_SORC, 0x61, &more);
    menu_row(0, 10, 0x60, MenuRowStyle_InlineValue, 1, 0);
    menu_row(1, 11, 0x60, MenuRowStyle_Submenu, 0, 0);
    menu_row(2, 12, 0x60, MenuRowStyle_Submenu, 1, 0);
    menu_row(3, 20, 0x61, MenuRowStyle_ModelLayout, 1, 1);
    screen(SCREEN, LAYOUT);
    assert(page_apple_screen(&apple) == &page_apple_list);
    own_frame = 1;
    assert(!page_apple_screen(&apple));
    own_frame = 0;

    const struct context *ctx = &page.ctx;
    const char *value = NULL;
    assert(page_apple_list.dynamic.count(ctx) == 5);
    assert(!strcmp(page_apple_list.dynamic.row(ctx, 0, &value), "s1") &&
           !strcmp(value, "m2"));
    struct rv_page_row row = {.value = value};
    page_list_row(&page, 0, &row);
    assert(row.value == value && row.detail == RV_DETAIL_BESIDE && !row.opens);
    page_list_row(&page, 1, &row); /* the hidden row does not count */
    assert(!row.value && row.opens);
    assert(!strcmp(page_apple_list.dynamic.row(ctx, 3, &value), "c7.1") && !value);
    page_list_row(&page, 3, &row);
    assert(row.opens && row.detail == RV_DETAIL_BELOW_SUBMENU);
    page_list_row(&page, 2, &row);
    assert(!row.opens);
    assert(!page_apple_list.dynamic.row(ctx, 5, &value));

    /* The events in Apple's order, with the page's row; the layout of a row counts. */
    goes_to = 0x99;
    page_apple_list.dynamic.select(ctx, 1);
    assert(
        !strcmp(events, "12.selected(1,-1) 12.delayedselected(1,-1) 12.chosen(1,-1) "));
    assert(loads == 2 && loaded[0] == LAYOUT && loaded[1] == 0x99 && !turned);
    loads = 0;
    assert(RV_FIELD(&apple, 0xb4 + ScreenDefinition_layout, u32) == LAYOUT);
    goes_to = loads = 0;
    *events = 0;
    page_apple_list.dynamic.select(ctx, 4);
    assert(strstr(events, "20.chosen(4,2) list.chosen(4,2)"));
    assert(model_methods[SelectionModel_current_index_method / 4] ==
           (uintptr_t)stock_row);
    *events = 0;
    page_apple_list.dynamic.select(ctx, 5);
    assert(!*events);

    counted = 0;
    assert(page_apple_list.dynamic.count(ctx) == 2);
    counted = 3;

    /* The controller marks the current row as its layout shows. */
    rows[3][MenuRow_visible] = 0;
    rows[1][MenuRow_visible] = 1;
    marks_with = Interface_List;
    RV_FIELD(&apple, 0xb4 + ScreenDefinition_show_reason, uint8_t) = 0x50;
    transition = 5;
    page_apple_list.opened(ctx);
    assert(page.selected == 2 && !returned && transition == 5);
    assert(model_methods[SelectionModel_find_view_method / 4] == (uintptr_t)stock_find);
    marks_with = 0;
    page_apple_list.opened(ctx);
    assert(page.selected == 0);

    /* Closing is up to the page. A closed one is not touched again. */
    *events = 0;
    asks_to_close = 1;
    page_apple_list.dynamic.select(ctx, 1);
    assert(closed == 1 && !page_asked.close && !page_asked.layout);
    asks_to_close = 0;

    /* The page shows again: the controller hears of it and may close itself. */
    opens = 0;
    page.selected = 1;
    marks_with = 0;
    page_apple_covered(&page);
    page.selected = 0; /* the list was shorter while the page was covered */
    page_apple_uncovered(&page);
    assert(page.selected == 1 && !closes_later && returned == ShowReason_Return);
    navigator[Navigator_popping] = 1; /* the page shows again within a pop */
    marks_with = Interface_List;
    page_apple_uncovered(&page);
    assert(page.selected == 2);
    marks_with = navigator[Navigator_popping] = 0;
    closes_itself = 1;
    page_apple_uncovered(&page);
    assert(closes_later == 1);
    closes_itself = 0;
    opens = 1;

    /* The buttons its layout binds, and Play on a row. */
    *events = 0;
    struct input in = {.kind = RV_INPUT_KIND_PRESS, .button = RV_BUTTON_NEXT};
    assert(!page_apple_button(&page, &in));
    taken = "button.next.up";
    assert(page_apple_button(&page, &in) && !*events);
    in.kind = RV_INPUT_KIND_RELEASE;
    assert(page_apple_button(&page, &in) && !strcmp(events, "button.next.up(1,-1) "));
    assert(!page_apple_button(&page, &in)); /* no press came before */
    in.kind = RV_INPUT_KIND_LONG_PRESS;
    assert(!page_apple_button(&page, &in));
    *events = 0;
    in.button = RV_BUTTON_MENU;
    taken = "button.menu.pressandhold";
    assert(page_apple_button(&page, &in) && strstr(events, "pressandhold(1,-1)"));
    assert(page.menu_kept);
    *events = 0;
    in = (struct input){.kind = RV_INPUT_KIND_PRESS, .button = RV_BUTTON_PLAY};
    taken = "11.playpause";
    assert(page_apple_button(&page, &in) && !*events && !page.menu_kept);
    in.kind = RV_INPUT_KIND_RELEASE;
    assert(page_apple_button(&page, &in) && !strcmp(events, "11.playpause(1,-1) "));
    in.button = RV_BUTTON_VOLUME_UP;
    assert(!page_apple_button(&page, &in));
    taken = NULL;

    /* A row the Main menu has too opens as it does from there. */
    *events = 0;
    shared_row = 11;
    page_apple_list.dynamic.select(ctx, 1);
    assert(chosen_stock == 11 && !*events);
    shared_row = 0;

    /* A service that knows the current choice names the row of the list. */
    current = 3;
    rows[3][MenuRow_visible] = 1;
    rows[1][MenuRow_visible] = 0;
    page_apple_list.opened(ctx);
    assert(page.selected == 3);
    current = -1;

    /* Lists of media have calls of their own. */
    last[SourceBinding_service / 4] = Service_MediaListSelection;
    assert(!page_apple_screen(&apple));
    last[SourceBinding_service / 4] = COUNTED;
}

/* What follows is for the alarm (rvx_alarm_page.c). */
static u32 alarms[AlarmsService_triggered_count / 4 + 1];

static void *host_AlarmsService_Get(void)
{
    return alarms;
}

static u32 starts, glyphs_built;
static const Pkg *drawer;
static int waits;

void rvx_ui_timer_start(struct rvx_ui_timer *t, uint32_t ms)
{
    assert(t == &timer && ms);
    starts++;
}

void page_build_glyphs(struct frame *f)
{
    assert(f == &page);
    glyphs_built++;
}

struct frame *rvx_shown(void)
{
    return &page;
}

const Pkg *page_interface(void)
{
    return drawer;
}

int(rv_ui_popup_should_wait)(void)
{
    return waits;
}

static int tried = 1;

static int host_on_trial(const Pkg *p)
{
    assert(p == drawer);
    return tried;
}

const struct rvx_trial_calls *rvx_trial_library(int load)
{
    static const struct rvx_trial_calls calls = {.on_trial = host_on_trial};
    assert(!load);
    return &calls;
}

/* What follows is for the pages of text. */
static int texts_drawn = 1;

int page_draws_text(void)
{
    return texts_drawn;
}

struct frame *rvx_drawing;

static char wanted[512];

void page_want(const char *text)
{
    strcat(wanted, text);
}

int rvx_build_wanted_glyphs(void)
{
    return 0;
}

/* The two slider pages have a test of their own. */
const struct screen page_apple_brightness = {.id = "brightness"},
                    page_apple_limit = {.id = "volume-limit"};
static int sliders_drawn;

int page_draws_sliders(void)
{
    return sliders_drawn;
}


static void *host_SettingsModel_GetInstance(void)
{
    return &services[0];
}

static void *host_ContactsModel_Get(void)
{
    return NULL;
}

static const char *host_SettingsModel_FormatBytes(void *m, uint64_t bytes)
{
    static char text[16];
    assert(m == &services[0]);
    snprintf(text, sizeof text, "%u MB", (unsigned)bytes);
    return text;
}

int(rv_disk_usage_get)(struct rv_disk_usage *usage)
{
    usage->audio = 1, usage->video = 2, usage->photos = 3, usage->other = 4;
    return RV_OK;
}

enum { VIEW_BYTES = 0x80 };

static uint8_t *text_view(uint8_t *v, u32 id, u32 font, u32 source, u32 top)
{
    memset(v, 0, VIEW_BYTES);
    memcpy(v + ViewDescriptor_id, &id, 4);
    memcpy(v + TextViewDescriptor_font, &font, 4);
    memcpy(v + TextViewDescriptor_source, &source, 4);
    memcpy(v + ViewDescriptor_top_offset, &top, 4);
    return v;
}

static void source_of(u32 id, u32 service, u32 property)
{
    static u32 bindings[24][3];
    static struct list lists[24];
    static unsigned n;
    assert(n < 24);
    bindings[n][SourceBinding_destination / 4] = SourceDestination_Title;
    bindings[n][SourceBinding_service / 4] = service;
    bindings[n][SourceBinding_property / 4] = property;
    lists[n] = (struct list){1, {{0, 12, bindings[n]}}};
    put(Resource_SORC, id, &lists[n++]);
}

static const char *row_at(u32 index)
{
    static char line[96];
    struct rv_page_row row = {.size = sizeof row};
    page_text_row(&page, index, &row);
    snprintf(line, sizeof line, "%s|%s%s%s", row.label, row.value,
             row.heading ? " heading" : "", row.section ? " section" : "");
    return line;
}

static void test_text(void)
{
    static uint8_t v[16][VIEW_BYTES];
    static struct list top, sizes, count, all[2], entries[2], hides;
    static u32 instance[4][SsinInstance_flags / 4 + 1], entry[2] = {0xa0, 0xa1};

    enum { BOLD = RES_Settings_SmallFontBold, TOP = RES_About_Top_Template };

    enum { FIRST = RES_SettingsMenu_About_Screen_Capacity_Layout };

#define T(at, id, font, source, y)                                                     \
    {ViewType_Text, VIEW_BYTES, text_view(v[at], id, font, source, y)}
    top = (struct list){2, {T(0, 1, 5, 0x201, 61), T(1, 2, 5, 0x202, 61)}};
    sizes = (struct list){4,
                          {T(2, 3, BOLD, 0x203, 176), T(3, 4, 5, 0x204, 194),
                           T(4, 5, BOLD, 0x205, 176), T(5, 6, 5, 0x204, 194)}};
    /* The names come first and then the values, on the same lines. */
    count = (struct list){4,
                          {T(6, 7, BOLD, 0x206, 135), T(7, 8, BOLD, 0x207, 153),
                           T(8, 9, 5, 0x208, 135), T(9, 10, 5, 0x209, 153)}};
    source_of(0x201, PLAIN, 11);
    source_of(0x202, PLAIN, 12);
    source_of(0x203, Service_String, 13);
    source_of(0x204, Service_String, 99);
    source_of(0x205, Service_String, 14);
    source_of(0x206, Service_String, 15);
    source_of(0x207, Service_String, 16);
    source_of(0x208, PLAIN, 17);
    source_of(0x209, PLAIN, 18);
    source_of(0x20a, PLAIN, 19);
    put(Resource_View, TOP, &top);
    put(Resource_View, RES_About_Capacity_Template, &sizes);
    put(Resource_View, RES_About_Count_Template, &count);
    static const u32 templates[4] = {TOP, RES_About_Capacity_Template, TOP,
                                     RES_About_Count_Template};
    for (u32 i = 0; i < 4; i++) {
        instance[i][SsinInstance_template / 4] = templates[i];
        all[i / 2].count = 2;
        all[i / 2].block[i % 2].bytes = sizeof instance[i];
        all[i / 2].block[i % 2].data = instance[i];
    }
    for (u32 i = 0; i < 2; i++) {
        entries[i] = (struct list){1, {{0, 4, &entry[i]}}};
        put(Resource_SLyt, FIRST + i, &entries[i]);
        put(Resource_SSin, entry[i], &all[i]);
    }

    screen(RES_About_Screen, FIRST);
    texts_drawn = 0;
    assert(!page_apple_screen(&apple)); /* without the kind it stays Apple's */
    texts_drawn = 1;
    assert(page_apple_screen(&apple) == &page_apple_text);
    assert(!strcmp(page_text_id(&apple), "about"));

    /* One page: the space once, a value beside each name, and the sizes. */
    page.page = &page_apple_text;
    page_text_read(&page);
    assert(page_text_joined(&apple));
    assert(page_text_count(&page) == 6);
    assert(!strcmp(row_at(0), "m11|") && !strcmp(row_at(1), "m12|"));
    assert(!strcmp(row_at(2), "s13|1 MB section") && !strcmp(row_at(3), "s14|2 MB"));
    assert(!strcmp(row_at(4), "s15|m17 section") && !strcmp(row_at(5), "s16|m18"));
    assert(strstr(wanted, "s13") && strstr(wanted, "m17"));
    struct input next = {.kind = RV_INPUT_KIND_PRESS, .button = RV_BUTTON_NEXT};
    taken = "button.next.up";
    *events = 0;
    assert(!page_apple_button(&page, &next));
    page_apple_select(&page);
    assert(!*events);
    taken = NULL;

    /* The option of the screen wins over the one of the layout and the template. A view
     * can be hidden, and a name without a value is a heading. */
    static u32 hide[] = {1, 1, ViewOption_Visible, 0},
               other[] = {1, 4, Resource_SORC, 0x209},
               another[] = {1, 4, Resource_SORC, 0x20a};
    static struct list screens_own;
    hides = (struct list){2, {{9, 16, hide}, {10, 16, other}}};
    screens_own = (struct list){1, {{10, 16, another}}};
    put(Resource_VLyt, 0x91, &hides);
    put(Resource_VCvs, 0x92, &screens_own);
    for (u32 i = 2; i < 4; i++) {
        instance[i][SsinInstance_layout_events_id / 4] = 0x91;
        instance[i][SsinInstance_view_bindings / 4] = 0x92;
    }
    page_text_read(&page);
    assert(!strcmp(row_at(4), "s15| heading section") && !strcmp(row_at(5), "s16|m19"));

    /* Apple's controller does not become active. */
    apple_methods[ScreenController_activate_method / 4] = 0;
    page_apple_text.opened(&page.ctx);
    page_apple_uncovered(&page);
    page_apple_text.closed(&page.ctx);
    apple_methods[ScreenController_activate_method / 4] = (uintptr_t)activated;

    /* The one of an event does. Next changes the event: the texts are read again, from
     * the top. */
    screen(RES_Calendar_Event_Screen, FIRST);
    assert(page_apple_screen(&apple) == &page_apple_text);
    assert(!strcmp(page_text_id(&apple), "event") && !page_text_joined(&apple));
    returned = 0;
    marks_with = Interface_TextView;
    page_apple_text.opened(&page.ctx);
    assert(returned == ShowReason_Push);
    marks_with = 0;
    page_text_read(&page);
    taken = "button.next.up";
    drawn.page.scroll = 40;
    page_text_free(&page);
    assert(page_apple_button(&page, &next) && !drawn.texts && drawn.page.scroll == 40);
    next.kind = RV_INPUT_KIND_RELEASE;
    assert(page_apple_button(&page, &next));
    assert(drawn.texts && !drawn.page.scroll);
    taken = NULL;
    page_apple_text.closed(&page.ctx);
    page_text_free(&page);
    assert(!drawn.texts && !page_text_count(&page));

    /* The two sliders, whose controllers stay inactive. */
    static const struct screen *const sliders[] = {&page_apple_brightness,
                                                   &page_apple_limit};
    static const u32 bars[] = {RES_Settings_Brightness_Screen,
                               RES_Settings_VolumeLimit_Screen};
    for (unsigned i = 0; i < 2; i++) {
        RV_FIELD(&apple, 0xb4 + ScreenDefinition_screen, u32) = bars[i];
        sliders_drawn = 0;
        assert(!page_apple_screen(&apple));
        sliders_drawn = 1;
        assert(page_apple_screen(&apple) == sliders[i]);
        page.page = sliders[i];
        *events = 0;
        page_apple_covered(&page);
        page_apple_uncovered(&page);
        assert(!*events);
    }

    /* A note. The service gets a text view without a text and no row. */
    static int some_note;
    RV_FIELD(&apple, 0xb4 + ScreenDefinition_screen, u32) =
        RES_Notes_Contents_Screen_Alt;
    assert(page_apple_screen(&apple) == &page_apple_text);
    assert(!strcmp(page_text_id(&apple), "note"));
    note_fits = 0;
    assert(!page_apple_screen(&apple));
    drawn.note = (struct page_note *)&some_note;
    *wanted = 0;
    page_text_read(&page);
    assert(page_text_count(&page) == 1 && !strcmp(row_at(0), "a note|"));
    assert(!strcmp(wanted, "its titlea note"));
    assert(!strcmp(page_apple_text.title_text(&page.ctx), "its title"));
    *events = 0;
    page_apple_select(&page);
    assert(note_menus == 1 && !*events);
    struct stand_in s;
    page.page = &page_apple_text;
    for (int note = 0; note < 2; note++) {
        drawn.note_open = (uint8_t)note;
        stand_in_begins(&s, &page);
        uint8_t *view = view_interface(&s.view, Interface_TextView);
        assert(view);
        assert(note ? now->row == -1 : now->row == (int32_t)page.selected);
        stand_in_ends(&s);
    }
    drawn.note_open = 0;
    page_text_free(&page);
}

static void test_question(void)
{
    static u32 entry[1] = {0x80}, instance[3];
    /* As in the resources: a count, then the size, kind and data of each option. */
    static u32 view[3][4];
    static struct list layout = {1, {{0, 4, entry}}},
                       instances = {1, {{0, 12, instance}}};
    static struct list texts;
    instance[SsinInstance_template / 4] = RES_SettingsMenus_DialogNotice_Template;
    instance[SsinInstance_layout_events_id / 4] = 0x90;
    static const u32 kinds[3] = {RES_DialogNotice_View, RES_DialogNotice_DetailView,
                                 RES_DialogNotice_SettingsOptions};
    texts.count = 3;
    for (int i = 0; i < 3; i++) {
        const u32 options[] = {1, 4, Resource_SORC, 0x70 + (u32)i};
        memcpy(view[i], options, sizeof options);
        texts.block[i].kind = kinds[i];
        texts.block[i].bytes = 16;
        texts.block[i].data = view[i];
    }
    SOURCE(message, SourceDestination_Title, Service_String, 30);
    SOURCE(detail, SourceDestination_Title, PLAIN, 31);
    SOURCE(yes, SourceDestination_Title, Service_String, 32);
    SOURCE(no, SourceDestination_Title, Service_String, 33);
    static struct list s[3];
    s[0] = (struct list){1, {{0, 12, message}}};
    s[1] = (struct list){1, {{0, 12, detail}}};
    s[2] = (struct list){2, {{0, 12, yes}, {0, 12, no}}};
    put(Resource_SLyt, 0x702, &layout);
    put(Resource_SSin, 0x80, &instances);
    put(Resource_VLyt, 0x90, &texts);
    for (u32 i = 0; i < 3; i++)
        put(Resource_SORC, 0x70 + i, &s[i]);

    screen(0x710, 0x702);
    assert(page_apple_screen(&apple) == &page_apple_question);
    screen(RES_NowPlaying_Screen_Video_TVOut, 0x702);
    assert(!page_apple_screen(&apple));
    screen(0x710, 0x702);
    const struct context *ctx = &page.ctx;
    assert(!strcmp(page_apple_question.dialog.message_text(ctx), "s30"));
    assert(!strcmp(page_apple_question.dialog.detail_text(ctx), "m31"));
    assert(page_question_count(&page) == 2);
    assert(!strcmp(page_question_button(&page, 1), "s33") &&
           !page_question_button(&page, 2));

    static const u32 cut[] = {90, 0x7fffffff, 1, 0};
    const struct core_block bad = {(const uint8_t *)cut, sizeof cut, 0},
                            odd = {(const uint8_t *)cut, 2, 0};
    assert(!apple_source_of(&bad) && !apple_source_of(&odd));

    marks_with = Interface_OptionBar;
    page.page = &page_apple_question;
    page_apple_question.opened(ctx);
    assert(page.selected == 1);
    assert(model_methods[SelectionModel_find_view_below_method / 4] ==
           (uintptr_t)stock_below);

    /* The answer moves the controller to another layout: a list. */
    *events = 0;
    goes_to = LAYOUT;
    loads = 0;
    assert(!page_apple_question.dialog.chosen(ctx, 0));
    assert(!strcmp(events, "select(0,0) ") && turned == RV_SCREEN_KIND_DYNAMIC_LIST);
    assert(loads == 2 && loaded[1] == LAYOUT);
    assert(RV_FIELD(&apple, 0xb4 + ScreenDefinition_layout, u32) == LAYOUT);
}

static void set_up(void)
{
    apple.methods = apple_methods;
    apple_methods[ScreenController_activate_method / 4] = (uintptr_t)activated;
    apple_methods[ScreenController_deactivate_method / 4] = (uintptr_t)deactivated;
    apple_methods[ScreenController_event_method / 4] = (uintptr_t)heard;
    model_methods[SelectionModel_current_index_method / 4] = (uintptr_t)stock_row;
    model_methods[SelectionModel_current_item_index_method / 4] = (uintptr_t)stock_row;
    model_methods[SelectionModel_focused_view_method / 4] = (uintptr_t)stock_row;
    model_methods[SelectionModel_find_view_method / 4] = (uintptr_t)stock_find;
    model_methods[SelectionModel_find_view_below_method / 4] = (uintptr_t)stock_below;
    page.stock_controller = &apple;
    page.page = &page_apple_list;
    page.drawn = &drawn;
    page.ctx.controller = &page;
}

/* Rows of an open list come and go. */
static void test_list_pass(void)
{
    screen(SCREEN, LAYOUT);
    page.page = &page_apple_list;
    page.stock_controller = &apple;
    page.drawn = &drawn;
    drawn = (struct rvx_page){.begun = 1, .page.count = page_count(&page)};
    u32 before = redraws, closing = closes_later;
    page_list_pass();
    assert(redraws == before);
    drawn.page.count++;
    drawn.menu_count = 2; /* the rows of its menu are on screen */
    page_list_pass();
    assert(redraws == before);
    drawn.menu_count = 0;
    backlight = BacklightState_Off;
    page_list_pass();
    assert(redraws == before);
    backlight = BacklightState_On;
    page_list_pass();
    assert(redraws == before + 1);

    /* The list of voice memos closes with its microphone, unless it has memos. */
    screen(RES_VoiceMemos_Main_Menu_Screen, LAYOUT);
    drawn.page.count = page_count(&page) + 1;
    memos = 1;
    page_list_pass();
    assert(redraws == before + 2 && closes_later == closing);
    memos = 0;
    microphone = 1;
    page_list_pass();
    assert(redraws == before + 3 && closes_later == closing);
    microphone = 0;
    drawn.page.count = page_count(&page); /* another draw came first */
    page_list_pass();
    assert(redraws == before + 3 && closes_later == closing + 1);
}

int main(void)
{
    set_up();
    test_list();
    test_list_pass();
    test_question();
    test_text();
    puts("apple pages passed");
    return 0;
}
