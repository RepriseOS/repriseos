/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's plain lists as pages. A list is an ITEM table that a screen or one of its
 * layouts binds to a list view. Its rows are read from the table and from the services
 * that hold their texts, and choosing one runs its events. */

#include "apple.h"

enum { TEXT_BYTES = 256 };

/* One row as Apple's list counts them. */
struct place {
    const uint8_t *item; /* the row of the ITEM table */
    int32_t inner;       /* the row within it, -1 for a plain one */
};

static u32 bound_table(const void *views)
{
    struct core_block b;
    for (u32 i = 0; views && i < core_blocks_count(views); i++)
        if (core_block_at(views, i, &b) && b.kind == ViewBinding_ItemTable &&
            b.bytes >= 8)
            return core_word_at(b.data, 4);
    return 0;
}

static u32 table_in(const void *views, const uint8_t *instance, void *argument)
{
    (void)instance;
    (void)argument;
    return bound_table(views);
}

static u32 table_of(void *controller)
{
    u32 table = bound_table(apple_resource(Resource_VSlt, rvx_screen_id(controller)));
    u32 layout = apple_layout(controller);
    if (!table)
        table = bound_table(apple_resource(Resource_VSlt, layout));
    return table ? table : apple_in_layout(layout, table_in, NULL);
}

/* Rows. */

static int next_shown(const void *items, u32 *at, const uint8_t **row)
{
    struct core_block b;
    while (*at < core_blocks_count(items)) {
        if (!core_block_at(items, (*at)++, &b) || b.bytes != MenuRow_bytes ||
            !b.data[MenuRow_visible])
            continue;
        *row = b.data;
        return 1;
    }
    return 0;
}

const uint8_t *page_list_item(void *controller, u32 index)
{
    const void *items = apple_resource(Resource_ITEM, table_of(controller));
    const uint8_t *row = NULL;
    u32 at = 0;
    do {
        if (!items || !next_shown(items, &at, &row))
            return NULL;
    } while (index--);
    return row;
}

/* The rows the last shown row stands for: its service counts them. */
static u32 expanded(const uint8_t *row)
{
    struct source s;
    if (!row[MenuRow_title_from_model] ||
        !apple_first_source(core_word_at(row, MenuRow_title), &s) || !s.service ||
        s.service == Service_String)
        return 0;
    void *plain = apple_service(s.service, Interface_Model);
    return plain ? (u32)NATIVE_CALL(ResourceService_GetResource)(plain, Property_Count,
                                                                 s.property) +
                       1
                 : 1;
}

enum { NO_ROW = UINT32_MAX };

/* Finds row `index`, or counts all with NULL. */
static u32 walk(const struct frame *f, u32 index, struct place *out)
{
    void *c = f->stock_controller;
    const void *items = c ? apple_resource(Resource_ITEM, table_of(c)) : NULL;
    const uint8_t *row, *last = NULL;
    u32 at = 0, n = 0;
    while (items && next_shown(items, &at, &row)) {
        last = row;
        if (out && n == index)
            *out = (struct place){row, -1};
        n++;
    }
    u32 more = last ? expanded(last) : 0;
    if (more) {
        u32 plain = n - 1;
        n = plain + more - 1;
        if (out && index >= plain)
            *out = index < n ? (struct place){last, (int32_t)(index - plain)}
                             : (struct place){NULL, -1};
    }
    return n;
}

/* The first row the list's service counts, NO_ROW for a list of plain rows. */
static u32 first_counted(const struct frame *f)
{
    void *c = f->stock_controller;
    const void *items = c ? apple_resource(Resource_ITEM, table_of(c)) : NULL;
    const uint8_t *row, *last = NULL;
    u32 at = 0, n = 0;
    while (items && next_shown(items, &at, &row)) {
        last = row;
        n++;
    }
    return last && expanded(last) ? n - 1 : NO_ROW;
}

static u32 count(const struct context *ctx)
{
    return walk(apple_frame(ctx), 0, NULL);
}

static const char *row(const struct context *ctx, u32 index, const char **value)
{
    static char kept[TEXT_BYTES];
    struct place p = {NULL, -1};
    walk(apple_frame(ctx), index, &p);
    if (!p.item)
        return NULL;
    u32 sorc = core_word_at(p.item, MenuRow_title);
    const char *label = apple_text(sorc, SourceDestination_Title, p.inner);
    rvx_copy_text(kept, sizeof kept, label ? label : "");
    *value = apple_text(sorc, SourceDestination_InlineValue, p.inner);
    return kept;
}

void page_list_row(struct frame *f, u32 index, struct rv_page_row *out)
{
    struct place p = {NULL, -1};
    walk(f, index, &p);
    if (!p.item)
        return;
    u32 style = core_word_at(p.item, MenuRow_style);
    struct source s;
    if (style == MenuRowStyle_ModelLayout && p.inner >= 0 &&
        apple_first_source(core_word_at(p.item, MenuRow_title), &s)) {
        void *indexed = apple_service(s.service, Interface_ResourceService);
        style = indexed ? (u32)NATIVE_CALL(ResourceService_GetIndexedResource)(
                              indexed, Property_Layout, s.property, (u32)p.inner)
                        : 0;
    }
    out->opens = style == MenuRowStyle_Submenu ||
                 style == MenuRowStyle_TwoLineSubmenu ||
                 style == MenuRowStyle_ArtworkSubmenu;
    /* A row of these styles has a source for a value it does not show. */
    int plain = style == MenuRowStyle_Text || style == MenuRowStyle_Submenu ||
                style == MenuRowStyle_Check || style == MenuRowStyle_CheckIndented;
    if (plain)
        out->value = NULL;
    out->detail = plain || style == MenuRowStyle_InlineValue ? RV_DETAIL_BESIDE
                  : out->opens                               ? RV_DETAIL_BELOW_SUBMENU
                                                             : RV_DETAIL_BELOW;
}

/* Choosing. */

static int run_row_event(void *controller, u32 item, const char *event)
{
    char name[72];
    core_row_event_name(name, sizeof name, item, event);
    return page_run_event(controller, name, 1);
}

/* What the wheel stopping on the row and then Select do in Apple's list. The second
 * event stores a pending choice, or goes to a layout for the row, and what the row
 * opens can be bound only there. */
static int choose_row(struct frame *f, void *argument)
{
    const struct place *p = argument;
    void *c = f->stock_controller;
    u32 item = core_word_at(p->item, MenuRow_id);
    int result = RV_NOT_FOUND;
    if (item) {
        run_row_event(c, item, ".selected");
        run_row_event(c, item, ".delayedselected");
        apple_load_layout(c, page_asked.layout);
        page_asked.layout = 0;
        result = run_row_event(c, item, ".chosen");
    }
    if (result != RV_OK)
        result = page_run_event(c, "list.chosen", 1);
    return result == RV_OK;
}

int32_t page_list_inner(struct frame *f)
{
    if (f->page != &page_apple_list)
        return 0;
    u32 first = first_counted(f);
    return first != NO_ROW ? (int32_t)(f->selected - first) : -1;
}

static int play_row(struct frame *f, void *name)
{
    return page_run_event(f->stock_controller, name, 1) == RV_OK;
}

int page_list_plays(struct frame *f, int now)
{
    char name[72];
    struct place p = {NULL, -1};
    walk(f, f->selected, &p);
    u32 item = p.item ? core_word_at(p.item, MenuRow_id) : 0;
    if (!item)
        return 0;
    core_row_event_name(name, sizeof name, item, ".playpause");
    if (!page_event_bound(f->stock_controller, name))
        return 0;
    if (now)
        apple_answer(f, play_row, name);
    return 1;
}

static int select(const struct context *ctx, u32 index)
{
    struct frame *f = apple_frame(ctx);
    struct place p = {NULL, -1};
    void *c = f->stock_controller;
    walk(f, index, &p);
    if (!p.item || !c)
        return 0;
    u32 item = core_word_at(p.item, MenuRow_id);
    if (page_opens_row(item)) {
        page_choose_stock(item);
        return 0;
    }
    f->selected = index;
    apple_answer(f, choose_row, &p);
    return 0;
}

/* The row Apple's list highlights as it opens: its service knows the current choice. */
u32 page_list_initial(const struct context *ctx)
{
    void *c = apple_frame(ctx)->stock_controller;
    const void *items = c ? apple_resource(Resource_ITEM, table_of(c)) : NULL;
    const uint8_t *shown, *last = NULL;
    struct source s;
    u32 at = 0;
    uint8_t found = 0;
    while (items && next_shown(items, &at, &shown))
        last = shown;
    if (!last || !expanded(last) ||
        !apple_first_source(core_word_at(last, MenuRow_title), &s))
        return 0;
    void *service = apple_service(s.service, Interface_Model);
    u32 index = service ? (u32)(uintptr_t)NATIVE_CALL(ResourceService_FindResource)(
                              service, Property_CurrentIndex, s.property, &found)
                        : 0;
    return found && index < count(ctx) ? index : 0;
}

const struct screen page_apple_list = {
    .id = "list",
    .title_text = apple_title,
    .kind = RV_SCREEN_KIND_DYNAMIC_LIST,
    .opened = apple_opened,
    .closed = apple_closed,
    .dynamic = {.count = count,
                .row = row,
                .select = select,
                .initial = page_list_initial,
                .detail = RV_DETAIL_BELOW},
};

int page_list_fits(void *controller)
{
    u32 screen = rvx_screen_id(controller);
    /* The handler of the eight City lists reads the focused view. In the paused menu of
     * Voice Memos the Menu button resumes the recording. The first start takes the
     * language from an event of the list itself. */
    if ((screen >= RES_Clock_Africa_City_Screen &&
         screen <= RES_Clock_SouthAmerica_City_Screen) ||
        screen == RES_VoiceMemos_Context_Menu_Screen ||
        screen == RES_MainMenus_Main_Screen || screen == RES_MainMenus_Music_Screen ||
        screen == RES_SettingsMenu_Main_Screen || screen == RES_ContextMenu_Screen ||
        screen == RES_Search_Main_Screen || screen == RES_Settings_MainMenu_Screen ||
        screen == RES_Settings_MusicMenu_Screen || screen == RES_FirstBoot_Screen)
        return 0;
    const void *items = apple_resource(Resource_ITEM, table_of(controller));
    struct core_block b;
    struct source s;
    if (!items)
        return 0;
    for (u32 i = 0; i < core_blocks_count(items); i++)
        if (core_block_at(items, i, &b) && b.bytes == MenuRow_bytes &&
            apple_first_source(core_word_at(b.data, MenuRow_title), &s) &&
            s.service == Service_MediaListSelection)
            return 0;
    return 1;
}

int page_memos_available(void)
{
    void *memos = NATIVE_CALL(VoiceMemos_Get)();
    return memos && (NATIVE_CALL(VoiceMemos_HasMicrophone)(memos) ||
                     NATIVE_CALL(VoiceMemos_GetRecordingCount)(memos));
}

void page_list_pass(void)
{
    struct frame *f = rvx_shown();
    if (!f || f->page != &page_apple_list || f->covered || f->leaving || f->ctx.leaving ||
        f->drawn->dead || !f->drawn->begun || f->drawn->menu_count || pages_busy() ||
        !f->stock_controller || f->pop_pending)
        return;
    /* Apple closes this list while it is on screen, which it is not behind a page. */
    if (rvx_screen_id(f->stock_controller) == RES_VoiceMemos_Main_Menu_Screen &&
        !page_memos_available())
        rvx_pop_later(f);
    else if (*(const volatile uint8_t *)ADDR_Backlight_state != BacklightState_Off &&
             page_count(f) != f->drawn->page.count)
        page_redraw(f);
}
