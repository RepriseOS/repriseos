/* SPDX-License-Identifier: GPL-3.0-only */
#include "menus.h"
#include "pages.h"

void *rvx_bank;

struct installed *rvx_installed;

static const u32 tables[] = {RES_MainMenu_Items,   RES_MusicMenu_Items,
                             RES_ExtrasMenu_Items, RES_SettingsMenu_Items,
                             RES_VideosMenu_Items, RES_PhotosMenu_Items};
/* The stock row an entry without `after` follows in each menu. In Photos it is
 * the only one: the album row repeats after it. */
static const u32 anchors[] = {
    RES_MainMenu_Sleep_Item,       RES_MusicMenu_Search_Item,
    RES_ExtrasMenu_Stopwatch_Item, RES_SettingsMenu_Legal_Item,
    RES_VideosMenu_Settings_Item,  RES_PhotosMenu_Settings_Item};
static u32 menu_mask;
const u32 rvx_clear_bitmap[] = {BMapFormat_BGRA8888, 0x00200004, 0, 0, 1, 1, 4, 0};

/* An entry's row text: what `text` returns, else its label. */
const char *rvx_entry_label(const struct menu_entry *e, Pkg *p)
{
    struct context ctx = {.self = p, .row = -1, .data = e->row.data};
    const char *text = e->row.text ? e->row.text(&ctx) : NULL;
    return text ? text : rvx_text(p, e->row.label);
}

static int value_row(const struct menu_entry *e)
{
    return e->row.kind == RV_ROW_KIND_SETTING || e->row.kind == RV_ROW_KIND_INFO;
}

/* The String resource that keeps the row's label for context menus and
 * toggles. */
static void set_label(Pkg *p, const struct menu_entry *e, u32 id)
{
    const char *label = rvx_text(p, e->row.label);
    unsigned len = 0;
    while (label[len])
        len++;
    osos_resource_set(rvx_bank, Resource_String, id + 2, label, len + 1);
}

int rvx_menus_used(u32 menus)
{
    return (menu_mask & menus) != 0;
}

RVX_BOOT void rvx_bind_menu_hooks(const struct menu_hook *hooks, u32 count)
{
    for (u32 i = 0; i < count; i++)
        if (rvx_menus_used(hooks[i].menus))
            rvx_bind_core(&hooks[i].hook);
}

u32 rvx_menu_anchor(unsigned slot)
{
    return anchors[slot];
}

u32 rvx_menu_table(unsigned slot)
{
    return tables[slot];
}

/* What MenuItem_SetVisible does after writing a row's visibility: an open
 * list holding the item rebuilds, a closed one reads the row when next built. */
void rvx_notify_item(u32 item)
{
    void *service = osos_ui_resources();
    osos_model_notify(service, Property_ItemChanged, item);
    osos_model_notify(service, OSOS_NOTIFY_NONE, item);
}

void rvx_menus_relabel(void)
{
    for (struct installed *i = rvx_installed; i; i = i->next)
        set_label(i->pkg, i->entry, i->item);
}

RVX_BOOT static void install(Pkg *p, const struct menu_entry *e, u32 id)
{
    struct installed *i = osos_import_alloc(sizeof *i);
    if (!i)
        return;
    rvx_count_alloc(p, sizeof *i);
    menu_mask |= e->menus;
    i->pkg = p;
    i->entry = e;
    i->item = id;
    i->source_id = id + 1;
    /* The item id is the title property, the source id the value's; the
     * String resource keeps the label for context menus and toggles. */
    u32 source[] = {1,
                    12,
                    Resource_SORC,
                    Service_Settings,
                    id,
                    SourceDestination_Title,
                    12,
                    Resource_SORC,
                    Service_Settings,
                    i->source_id,
                    SourceDestination_InlineValue};
    if ((e->host || (e->menus & MENU_SETTINGS)) && value_row(e))
        source[0] = 2;
    set_label(p, e, id);
    osos_resource_set(rvx_bank, Resource_SORC, i->source_id, source,
                      (1 + 5 * source[0]) * sizeof(u32));
    i->action[0] = 'R';
    i->action[1] = 'V';
    i->action[2] = 'X';
    core_put_number(i->action + 3, i->action + sizeof i->action, id);
    i->host = NULL;
    i->host_row = NULL;
    i->next = NULL;
    struct installed **tail = &rvx_installed;
    while (*tail)
        tail = &(*tail)->next;
    *tail = i; /* rows keep their declaration order */
}

static unsigned menu_events(const struct installed *i, unsigned slot, uint8_t *buffer)
{
    char name[48];
    struct core_writer w = {buffer, 0};
    /* The Photos menu keeps Apple's artwork pane for every row. */
    core_write_word(&w, slot == PHOTOS_SLOT ? 1 : 2);
    core_row_event_name(name, sizeof name, i->item, ".chosen");
    core_write_event(&w, name, i->action, NULL, NULL, 0);
    if (slot == PHOTOS_SLOT)
        return w.at;
    core_row_event_name(name, sizeof name, i->item, ".delayedselected");
    const struct menu_entry *entry = i->entry;
    if (!entry->pane && !entry->extra &&
        (slot == MENU_SLOT(RV_MENU_MUSIC) || slot == MENU_SLOT(RV_MENU_VIDEOS) ||
         (slot == MENU_SLOT(RV_MENU_MAIN) && entry->preview))) {
        const char *handler =
            slot == MENU_SLOT(RV_MENU_VIDEOS) || (slot == MENU_SLOT(RV_MENU_MAIN) &&
                                                  entry->preview == RV_PREVIEW_VIDEOS)
                ? "HandleVideosHilited"
                : "HandleMusicHilited";
        core_write_event(&w, name, handler, NULL, NULL, 0);
    } else {
        char handler[16] = "PR";
        core_put_number(handler + 2, handler + sizeof handler, i->item);
        const char *layout = core_panes_name(slot);
        core_write_event(&w, name, handler, "navigator.SwitchLayout", &layout, 1);
    }
    return w.at;
}

/* Whether `i` is hosted by the list screen `s`. */
static int guest_of(const struct installed *i, const struct core_screen *s)
{
    return i->host && i->host == s->owner &&
           reprise_string_equal(s->name, i->host_screen->id);
}

/* The events of a guest row on a layout of its host: chosen, and on the split
 * layout of a list with a pane per row the delayed selection that names the
 * pane's caption handler and switches to the list's layout with or without
 * the box, as the host's own rows do (native_lists.c). */
static unsigned host_events(const struct installed *i, const struct core_screen *host,
                            u32 screen, int split, uint8_t *buffer)
{
    char name[48], handler[11], layout[11];
    const char *const arguments[] = {layout};
    struct core_writer w = {buffer, 0};
    int pane = split && core_lists_per_row_pane(i->host_screen);
    core_write_word(&w, pane ? 2 : 1);
    core_row_event_name(name, sizeof name, i->item, ".chosen");
    core_write_event(&w, name, i->action, NULL, NULL, 0);
    if (pane) {
        core_row_event_name(name, sizeof name, i->item, ".delayedselected");
        core_screens_handler_name(handler, CORE_LIST_PANE_CAPTION(screen));
        core_screens_handler_name(
            layout, core_lists_pane_layout(host, i->host_screen,
                                           core_lists_plain_pane(i->entry->pane)));
        core_write_event(&w, name, handler, "navigator.SwitchLayout", arguments, 1);
    }
    return w.at;
}

/* The id a row appended after row `index` of a host list follows: the host
 * row's item id, or a claimed stock row's own, which its copy keeps. */
static u32 host_anchor(const struct core_screen *s, const struct screen *d, u32 index)
{
    const struct row *row = d->list.rows + index;
    return row->kind == RV_ROW_KIND_STOCK ? row->stock
                                          : CORE_SCREEN_ROWS(s) + 2 * index;
}

/* Gives a hosted row its place when the extension its entry names started
 * and its main module declares the list screen and the row: after the row
 * with the id named, or the last. Without, the row stays in its stock menu.
 * Extensions start at boot and stay, so this is decided once. */
RVX_BOOT static void attach(struct installed *i)
{
    const struct menu_entry *e = i->entry;
    Pkg *h = rvx_packages;
    while (h && (h->state != 2 || !reprise_string_equal(h->id, e->host)))
        h = h->next;
    const struct rvx_descriptor *d = h ? h->modules[0].desc : NULL;
    for (u32 n = 0; d && n < d->screen_count; n++) {
        const struct screen *s = (const struct screen *)d->screens + n;
        if (s->kind != RV_SCREEN_KIND_LIST || !s->id || !s->list.count ||
            !reprise_string_equal(s->id, e->host_screen))
            continue;
        u32 count = s->list.count, index = e->host_after ? count : count - 1;
        for (u32 k = 0; e->host_after && k < count && index == count; k++)
            if (s->list.rows[k].id &&
                reprise_string_equal(s->list.rows[k].id, e->host_after))
                index = k;
        if (index < count) {
            i->host = h;
            i->host_screen = s;
            i->host_index = index;
        }
        return;
    }
}

int rvx_entries_valid(const Pkg *p, const struct menu_entry *e, u32 count)
{
    for (u32 n = 0; n < count; n++, e++)
        if (e->host ? !e->host_screen || reprise_string_equal(e->host, p->id) ||
                          (e->menus & (e->menus - 1))
                    : e->host_screen || e->host_after || !e->menus ||
                          ((e->menus & MENU_PHOTOS) && e->after &&
                           e->after != RES_PhotosMenu_Settings_Item))
            return 0;
    return 1;
}

const struct installed *rvx_guest_at(const struct core_screen *s,
                                     const struct screen *d, u32 position, u32 *index)
{
    for (*index = 0; *index < d->list.count; (*index)++) {
        if (core_lists_row_shown(s, d, *index) && position-- == 0)
            return NULL;
        /* The guests appended after this row, in load order; one without a
         * row is not in the table yet. */
        for (const struct installed *i = rvx_installed; i; i = i->next)
            if (guest_of(i, s) && i->host_index == *index && i->host_row &&
                rvx_entry_on(i) && position-- == 0)
                return i;
    }
    return NULL;
}

u32 rvx_guest_count(const struct core_screen *s)
{
    u32 n = 0;
    for (const struct installed *i = rvx_installed; i; i = i->next)
        n += guest_of(i, s) && i->host_row && rvx_entry_on(i);
    return n;
}

int rvx_guest_plain(const struct installed *i)
{
    return core_lists_plain_pane(i->entry->pane);
}

int rvx_guest_other_needed(const struct core_screen *s, int main_plain)
{
    for (const struct installed *i = rvx_installed; i; i = i->next)
        if (guest_of(i, s) && core_lists_plain_pane(i->entry->pane) != main_plain)
            return 1;
    return 0;
}

int rvx_guest_pane_property(const struct installed *i, void *controller, u32 field,
                            u32 type, uintptr_t *out)
{
    const struct menu_entry *e = i->entry;
    struct context ctx = {.self = i->pkg, .controller = controller, .row = -1};
    const struct pane *pane = e->pane;
    if (field == 2 && type == Property_Bitmap) {
        /* The box view is shared by every Settings pane and keeps the last
         * bitmap bound to it: the layout shows or hides it, the bitmap stays. */
        *out = osos_ui_bitmap(RES_SettingsPreview_Background_Image);
        return 1;
    }
    if (field == 1 && type == Property_Bitmap) {
        const struct bitmap *b =
            pane ? (pane->image ? pane->image(&ctx) : pane->bitmap) : NULL;
        u32 bytes = 0;
        void *image = b ? rvx_bitmap_load(i->pkg, b->name, &bytes) : NULL;
        const void *icon = rvx_native_icon(image, bytes);
        if (image)
            rvx_free(i->pkg, image);
        *out = icon ? (uintptr_t)icon : (uintptr_t)rvx_clear_bitmap;
        return 1;
    }
    if (type != Property_String || (field != 0 && field != 3))
        return 0;
    const char *text = NULL;
    if (field == 0) {
        text = pane ? rvx_pane_caption(pane, i->pkg, &ctx) : NULL;
    }
    *out = (uintptr_t)(text ? text : rvx_entry_label(e, i->pkg));
    return 1;
}

const struct menu_entry *rvx_menu_row(u32 item, Pkg **pkg)
{
    for (const struct installed *i = rvx_installed; i; i = i->next)
        if (i->item == item) {
            *pkg = i->pkg;
            return i->entry;
        }
    return NULL;
}

void rvx_refresh_pane(Pkg *p)
{
    if (rvx_top && rvx_top->ctx.self == p)
        osos_ui_invalidate();
    core_panes_refresh(p, 0);
}

void rvx_theme_changed(void)
{
    /* A canvas copies pixels while it draws, so its decoded bitmaps can go:
     * the next draw asks the new provider. Apple's views of a list or choice
     * screen keep pointing at theirs, so those are decoded again in place. */
    for (struct frame *f = rvx_top; f; f = f->parent) {
        if (f->screen->kind == RV_SCREEN_KIND_CANVAS)
            rvx_clear_bitmaps(f);
        else
            rvx_renew_bitmaps(f);
        rvx_native_refresh(f);
    }
    if (rvx_pages_library())
        rvx_pages_library()->forget_bitmaps();
    core_panes_refresh(NULL, 0);
    rvx_indicators_refresh(NULL);
    osos_ui_invalidate();
}

int rvx_property(u32 type, u32 property, uintptr_t *out)
{
    for (struct installed *i = rvx_installed; property >= 0x72500000 && i;
         i = i->next) {
        const struct menu_entry *e = i->entry;
        /* A model-backed title sets its list's row count: one row per title. */
        if (property == i->item && type == Property_Count) {
            *out = 1;
            return 1;
        }
        if (property == i->item && type == OSOS_PROPERTY_STRING) {
            *out = (uintptr_t)rvx_entry_label(e, i->pkg);
            return 1;
        }
        if (property != i->source_id || type != OSOS_PROPERTY_STRING || !value_row(e))
            continue;
        /* An info row has the value row's look, for its lack of a chevron,
         * and no value. */
        const char *label = e->row.kind == RV_ROW_KIND_INFO
                                ? ""
                                : rvx_setting_label(i->pkg, e->row.key);
        *out = (uintptr_t)(label ? label : "");
        return 1;
    }
    if (rvx_native_property(type, property, out))
        return 1;
    return core_panes_property(type, property, out);
}

static u32 action(void *controller, const char *action, u32 arg, const void *next)
{
    if (action && action[0] == 'P' && action[1] == 'R')
        for (struct installed *i = rvx_installed; i; i = i->next)
            if (reprise_string_equal(i->action + 3, action + 2)) {
                if (arg != ActionSupportQuery)
                    core_panes_show(i->item, controller);
                return 1;
            }
    if (rvx_menu_action(controller, action, arg, 1))
        return 1;
    return rvx_next(next, (u32)controller, (u32)action, arg, 0, 0, 0);
}

int rvx_menu_action(void *controller, const char *action, u32 arg, int stock)
{
    if (!action || action[0] != 'R' || action[1] != 'V' || action[2] != 'X')
        return 0;
    for (struct installed *i = rvx_installed; i; i = i->next)
        if (reprise_string_equal(i->action, action)) {
            if (arg != ActionSupportQuery) {
                struct context ctx = {
                    .self = i->pkg, .controller = controller, .row = -1};
                if (stock && i->entry->menus & MENU_CONTEXT)
                    rvx_context_row(&ctx, controller);
                const struct context *prior = rvx_origin;
                rvx_origin = &ctx;
                int result = rvx_act(&ctx, &i->entry->row, i->entry->pane);
                rvx_origin = prior;
                if (stock && i->entry->menus & MENU_CONTEXT) {
                    rvx_selection_done();
                    rvx_context_done(controller, result == OK);
                }
            }
            return 1;
        }
    return 0;
}

/* SelectionModel_GetCurrentIndex for the Photos menu's album handlers, which
 * work by position: All Photos, Settings, then album row - 1. The extension
 * rows after Settings answer Settings' index, which the handlers ignore, and
 * the album rows their stock index. */
static u32 photos_index(void *model, const void *next)
{
    int32_t index = (int32_t)rvx_next(next, (u32)model, 0, 0, 0, 0, 0);
    int32_t rows = 0;
    /* The rows Apple lists: built, and visible by their own data. */
    for (struct installed *i = rvx_installed; i; i = i->next) {
        const u32 *row = i->row[PHOTOS_SLOT];
        rows += !i->host && row && row[MenuRow_visible / 4];
    }
    if (index < 2)
        return (u32)index;
    return (u32)(index < 2 + rows ? 1 : index - rows);
}

RVX_BOOT_DATA static const struct menu_hook actions[] = {
    MENU_HOOK(SETTINGS, RV_SITE_Settings_Action_slot, action),
    MENU_HOOK(MAIN, RV_SITE_Main_Action_slot, action),
    MENU_HOOK(MUSIC, RV_SITE_Music_Action_slot, action),
    MENU_HOOK(MAIN, RV_SITE_Main_SecondaryAction_slot, action),
    MENU_HOOK(MUSIC, RV_SITE_Music_SecondaryAction_slot, action),
    MENU_HOOK(VIDEOS, RV_SITE_Videos_Action_slot, action),
    MENU_HOOK(VIDEOS, RV_SITE_Videos_SecondaryAction_slot, action),
    MENU_HOOK(PHOTOS, RV_SITE_Photos_Action_slot, action),
    MENU_HOOK(PHOTOS, RV_SITE_PhotosMenu_HiliteAlbum_Index_call, photos_index),
    MENU_HOOK(PHOTOS, RV_SITE_PhotosMenu_BrowseAlbum_Index_call, photos_index),
    MENU_HOOK(PHOTOS, RV_SITE_PhotosMenu_PlayPause_Index_call, photos_index),
    MENU_HOOK(EXTRAS, RV_SITE_Extras_Action_slot, action),
    MENU_HOOK(PLAYING, RV_SITE_NowPlaying_SecondaryAction_slot, action),
    MENU_HOOK(PLAYING, RV_SITE_NowPlaying_Action_slot, action),
    MENU_HOOK(ARTIST, RV_SITE_Artists_Action_slot, action),
    MENU_HOOK(ALBUM, RV_SITE_Albums_Action_slot, action),
    MENU_HOOK(SONG, RV_SITE_SongList_DispatchAction_entry, action),
    MENU_HOOK(SONG, RV_SITE_NestedPlaylists_DispatchAction_entry, action),
    MENU_HOOK(SONG, RV_SITE_Genius_DispatchAction_entry, action),
    MENU_HOOK(PODCAST, RV_SITE_PodcastEpisodes_Action_slot, action),
    MENU_HOOK(UNIVERSITY, RV_SITE_ITunesUEpisodes_Action_slot, action),
    MENU_HOOK(BOOK, RV_SITE_Audiobooks_Action_slot, action),
    MENU_HOOK(MOVIE, RV_SITE_Movies_Action_slot, action),
    MENU_HOOK(TV, RV_SITE_TVEpisodes_Action_slot, action),
    MENU_HOOK(VIDEO_PLAYLIST, RV_SITE_NestedVideoPlaylists_Action_slot, action),
};

RVX_BOOT void rvx_install_menus(void)
{
    if (!rvx_bank)
        return;
    u32 id = 0x72500000, claimed = 0;
    /* The runtime's own rows come first after their anchor. */
    for (u32 i = 0; i < rvx_core_entry_count; i++)
        install(NULL, rvx_core_entries + i, id += 3);
    for (Pkg *p = rvx_packages; p; p = p->next) {
        if (p->state != 2)
            continue;
        const struct rvx_descriptor *d = p->modules[0].desc;
        if (!d)
            continue;
        for (u32 i = 0; i < d->entry_count; i++)
            install(p, (const struct menu_entry *)d->entries + i, id += 3);
        claimed += rvx_stock_rows_claim(p, d);
    }
    if (claimed)
        rvx_stock_rows_bind();
    rvx_pops_bind();
    if (!rvx_installed)
        return;
    for (struct installed *i = rvx_installed; i; i = i->next)
        if (i->entry->host)
            attach(i);
    rvx_bind_menu_hooks(actions, sizeof actions / sizeof actions[0]);
    rvx_context_menus_bind();
}

void rvx_register_ui(void *bank)
{
    rvx_bank = bank;
    rvx_register_controller();
    core_templates_register();
    rvx_reload_register();
}

/* Appends the guests that follow `item`, a declared row of an extension's list
 * whose table Apple is building. A guest's row is made on the first build: a
 * copy of the Legal row, or of Sound Check's for a row with a value. */
static void host_rows(void *list, u32 table, u32 item, u32 metadata)
{
    const struct core_screen *s = rvx_native_table_screen(table);
    if (!s)
        return;
    for (struct installed *i = rvx_installed; i; i = i->next) {
        const struct menu_entry *e = i->entry;
        if (!guest_of(i, s) || item != host_anchor(s, i->host_screen, i->host_index))
            continue;
        if (!i->host_row) {
            const uint8_t *prototype = core_lists_prototype(value_row(e));
            uint8_t *copy = prototype ? osos_import_alloc(ROW_BYTES) : NULL;
            if (!copy)
                continue;
            rvx_count_alloc(i->pkg, ROW_BYTES);
            for (unsigned j = 0; j < ROW_BYTES; j++)
                copy[j] = prototype[j];
            u32 *words = (void *)copy;
            words[MenuRow_id / 4] = i->item;
            words[MenuRow_title / 4] = i->source_id;
            words[MenuRow_visible / 4] = rvx_entry_on(i);
            copy[MenuRow_title_from_model] = 1;
            i->host_row = copy;
        }
        osos_resource_block_append(list, i->host_row, ROW_BYTES, metadata);
    }
}

void rvx_append_menu_row(void *list, u32 table, u32 item, const void *row, u32 bytes,
                         u32 metadata)
{
    if (!rvx_installed || bytes != ROW_BYTES)
        return;
    unsigned slot = 0;
    while (slot < MENU_SLOTS && tables[slot] != table)
        slot++;
    if (slot == MENU_SLOTS) {
        host_rows(list, table, item, metadata);
        return;
    }
    for (struct installed *i = rvx_installed; i; i = i->next) {
        const struct menu_entry *e = i->entry;
        /* A hosted row is in its host's list; its stock row is the fallback. */
        if (i->host || !(e->menus & SLOT_BIT(slot)) ||
            (e->after ? e->after : anchors[slot]) != item)
            continue;
        /* Under Settings a copy of the Legal row, or of Sound Check's for a
         * row with a value, whatever row it follows; elsewhere a copy of the
         * row it follows. */
        const void *prototype = row;
        if (slot == MENU_SLOT(RV_MENU_SETTINGS) && core_lists_prototype(value_row(e)))
            prototype = core_lists_prototype(value_row(e));
        u32 size = bytes;
        if (!i->row[slot]) {
            uint8_t *copy = osos_import_alloc(size);
            if (!copy)
                continue;
            rvx_count_alloc(i->pkg, size);
            for (unsigned j = 0; j < size; j++)
                copy[j] = ((const uint8_t *)prototype)[j];
            u32 *words = (void *)copy;
            words[MenuRow_id / 4] = i->item;
            words[MenuRow_title / 4] = i->source_id;
            words[MenuRow_visible / 4] = rvx_entry_on(i);
            copy[MenuRow_title_from_model] = 1;
            i->row[slot] = copy;
        }
        osos_resource_block_append(list, i->row[slot], size, metadata);
    }
}

/* A context menu row's chosen action reaches the list controller as the screen
 * event contextualMenu.<action>; Apple's own rows bind theirs in the screen's
 * CEVT, so a screen that opens one of the context menus gets a binding per
 * extension row. */
static unsigned context_events(const struct installed *i, uint8_t *buffer)
{
    char name[48];
    struct core_writer w = {buffer, 0};
    core_write_word(&w, 1);
    core_put_text(core_put_text(name, name + sizeof name, "contextualMenu."),
                  name + sizeof name, i->action);
    core_write_event(&w, name, i->action, NULL, NULL, 0);
    return w.at;
}

/* Reads an event stream into a layout's event map. */
static void read_events(void *map, const void *event, unsigned size)
{
    struct osos_string bytes;
    u32 allocator = 0, stream[31];
    osos_string_init_bytes(&bytes, event, size, &allocator);
    osos_string_stream_init(stream, &bytes, 0xc);
    osos_string_destroy(&bytes);
    osos_ui_event_map_read(stream, map);
    osos_string_stream_destroy(stream, 2, 0);
}

/* The media list layouts that bind no long press of Select while the other
 * layouts of their screens do: movies, TV episodes, video playlist tracks and
 * the songs of a one-album artist. They get the binding every other media list
 * has; its handler opens the stock context menu, or for the first two the one
 * media_menus.c builds from the extensions' rows. */
static void unbound_long_press(void *map, u32 layout)
{
    static const u32 layouts[] = {
        RES_MediaLists_Movies_WithTime_Layout,
        RES_MediaLists_TVEpisodes_Plain_Layout,
        RES_MediaLists_MixedVideoTracks_WithSubInfo_Layout,
        RES_MediaLists_Songs_WithArtistAndArtwork_Layout,
    };
    unsigned i = 0;
    while (i < sizeof layouts / sizeof layouts[0] && layouts[i] != layout)
        i++;
    if (i == sizeof layouts / sizeof layouts[0])
        return;
    uint8_t event[128]; /* 67 bytes: a count, the name, '1', the handler, no action */
    struct core_writer w = {event, 0};
    core_write_word(&w, 1);
    core_write_event(&w, "button.select.pressandhold", "HandleShowContextualMenu", NULL,
                     NULL, 0);
    read_events(map, event, w.at);
}

void rvx_menu_events(void *map, u32 screen, u32 layout)
{
    static const u32 screens[] = {
        RES_MainMenus_Main_Screen, RES_MainMenus_Music_Screen,
        RES_ExtrasMenu_Screen,     RES_SettingsMenu_Main_Screen,
        RES_VideosMenu_Screen,     RES_PhotosMenu_Screen};

    static const struct {
        u32 screen;
        uint8_t kind;
    } context_screens[] = {
        {RES_NowPlaying_Screen, RV_MENU_NOW_PLAYING_CONTEXT},
        {RES_MediaLists_Songs_Screen, RV_MENU_SONG_CONTEXT},
        {RES_MediaLists_NestedPlaylists_Screen, RV_MENU_SONG_CONTEXT},
        {RES_MediaLists_Genius_Screen, RV_MENU_SONG_CONTEXT},
        {RES_MediaLists_GeniusPlaylist_Screen, RV_MENU_SONG_CONTEXT},
        {RES_MediaLists_Albums_Screen, RV_MENU_ALBUM_CONTEXT},
        {RES_MediaLists_Artists_Screen, RV_MENU_ARTIST_CONTEXT},
        {RES_MediaLists_PodcastEpisodes_Screen, RV_MENU_PODCAST_EPISODE_CONTEXT},
        {RES_MediaLists_iTunesUEpisodes_Screen, RV_MENU_ITUNES_U_EPISODE_CONTEXT},
        {RES_MediaLists_Audiobooks_Screen, RV_MENU_AUDIOBOOK_CONTEXT},
        {RES_MediaLists_Movies_Screen, RV_MENU_MOVIE_CONTEXT},
        {RES_MediaLists_TVEpisodes_Screen, RV_MENU_TV_EPISODE_CONTEXT},
        {RES_MediaLists_MixedVideoTracks_Screen, RV_MENU_VIDEO_PLAYLIST_CONTEXT},
    };

    /* A menu's slot, or MENU_SLOTS and the context menu's kind. */
    unsigned slot = 0, found = 0, bit = 0;
    unbound_long_press(map, layout);
    while (slot < MENU_SLOTS && screens[slot] != screen)
        slot++;
    if (slot < MENU_SLOTS) {
        found = 1;
        bit = SLOT_BIT(slot);
    }
    for (unsigned j = 0;
         !found && j < sizeof context_screens / sizeof context_screens[0]; j++)
        if (context_screens[j].screen == screen) {
            bit = 1u << context_screens[j].kind;
            found = 1;
        }
    int split = 0;
    const struct core_screen *host =
        found ? NULL : rvx_native_screen_of(screen, &split);
    if (!found && !host)
        return;
    for (struct installed *i = rvx_installed; i; i = i->next) {
        if (host ? !guest_of(i, host) : !(i->entry->menus & bit))
            continue;
        uint8_t event[256];
        unsigned size = host                ? host_events(i, host, screen, split, event)
                        : slot < MENU_SLOTS ? menu_events(i, slot, event)
                                            : context_events(i, event);
        read_events(map, event, size);
    }
}

/* Whether the pane of the list on top shows a guest row of `p`. */
static int guest_highlighted(Pkg *p)
{
    struct frame *f = rvx_top;
    u32 index;
    if (!f || !f->native || !f->split || f->screen->kind != RV_SCREEN_KIND_LIST)
        return 0;
    const struct installed *i = rvx_guest_at(f->native, f->screen, f->selected, &index);
    return i && i->pkg == p;
}

/* Apple's menu registry was built before the row existed, so MenuItem_SetVisible
 * cannot reach it: the row's own data carries the visibility on every table menu, and
 * an open list rebuilds on the item notification. */
static void show_row(const struct installed *i)
{
    u32 visible = rvx_entry_on(i) != 0;
    int built = 0;
    for (unsigned slot = 0; slot < MENU_SLOTS; slot++)
        if (i->row[slot]) {
            ((u32 *)i->row[slot])[MenuRow_visible / 4] = visible;
            built = 1;
        }
    if (i->host_row) {
        ((u32 *)i->host_row)[MenuRow_visible / 4] = visible;
        built = 1;
    }
    if (built)
        rvx_notify_item(i->item);
}

void rvx_menus_ask(Pkg *p)
{
    static uint8_t started;
    int changed = 0;
    if (!p)
        started = 1;
    for (struct installed *i = rvx_installed; started && i; i = i->next) {
        const struct menu_entry *e = i->entry;
        if (!e->available || (p && i->pkg != p) || !(e->host || (e->menus & MENU_TABLES)))
            continue;
        struct context ctx = {.self = i->pkg, .row = -1, .data = e->row.data};
        u32 outer = rvx_enter(i->pkg);
        uint8_t off = !e->available(&ctx);
        rvx_leave(outer);
        if (off == i->off)
            continue;
        i->off = off;
        show_row(i);
        changed = 1;
    }
    if (!changed)
        return;
    for (struct frame *f = rvx_top; f; f = f->parent)
        if (f->page || f == rvx_top) /* the pane of a list with a hosted row */
            rvx_native_refresh(f);
    if (rvx_pages_library())
        rvx_pages_library()->rows_changed();
}

void rvx_setting_updated(Pkg *p, uint16_t key)
{
    /* Every open screen of the extension shows the value; a screen under
     * another reads it when it shows again. */
    for (struct frame *f = rvx_top; f; f = f->parent)
        if (f->ctx.self == p || f->page || (f == rvx_top && guest_highlighted(p)))
            rvx_native_refresh(f);
    int row = 0;
    for (struct installed *i = rvx_installed; i; i = i->next)
        if (i->pkg == p) {
            row |=
                key == i->entry->shown ||
                (i->entry->row.kind == RV_ROW_KIND_SETTING && i->entry->row.key == key);
            if (key == i->entry->shown)
                show_row(i);
            if (i->entry->row.kind == RV_ROW_KIND_SETTING && i->entry->row.key == key &&
                (i->host || (i->entry->menus & MENU_SETTINGS))) {
                void *model = ((void *(*)(void))ADDR_SettingsModel_GetInstance)();
                if (model)
                    osos_model_notify(model, OSOS_NOTIFY_ALL, i->source_id);
            }
        }
    core_panes_setting_changed(p, key);
    if (row && rvx_pages_library())
        rvx_pages_library()->rows_changed();
}

/* After Reset All Settings: the rows a setting shows and the values rows
 * show follow the fallbacks. */
void rvx_menus_settings_reset(void)
{
    for (struct installed *i = rvx_installed; i; i = i->next) {
        if (i->entry->shown)
            rvx_setting_updated(i->pkg, i->entry->shown);
        if (i->entry->row.kind == RV_ROW_KIND_SETTING)
            rvx_setting_updated(i->pkg, i->entry->row.key);
    }
}
