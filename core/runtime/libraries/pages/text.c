/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's screens of text as pages. The text views of a layout, from the first to the
 * last, are the paragraphs. A view in one of the label fonts and the view with its value
 * are one paragraph.
 *
 * The services build most values in a buffer they share, and some read the disk. The page
 * copies those as it opens, and a draw reads the copies.
 *
 * The phone numbers, addresses and notes of a contact are the rows of a list, which has a
 * service of its own. */

#include "apple.h"

enum { NONE = UINT32_MAX };

enum { SECTION_GAP = 20 }; /* pixels above a paragraph of Legal */

static const struct {
    u32 screen;
    const char *id;
    u32 first, layouts; /* the page joins layouts that follow each other */
    uint8_t runs;       /* the controller becomes active, to answer Next and Previous */
} screens[] = {
    {RES_About_Screen, "about", RES_SettingsMenu_About_Screen_Capacity_Layout, 3, 0},
    {RES_About_Accessory_Screen, "about",
     RES_SettingsMenu_AboutWithAccessory_Screen_Capacity_Layout, 4, 0},
    {RES_Settings_Legal_Screen, "legal", 0, 0, 0},
    {RES_ToDo_Instructions_Screen, "help", 0, 0, 0},
    {RES_OnTheGo_Instructions_Screen, "help", 0, 0, 0},
    {RES_Notes_Instructions_Screen, "help", 0, 0, 0},
    {RES_Genius_Intro_Screen, "help", 0, 0, 0},
    {RES_GeniusMixes_Intro_Screen, "help", 0, 0, 0},
    {RES_Genius_Error_Screen, "help", 0, 0, 0},
    {RES_Notes_Contents_Screen, "note", 0, 0, 0},
    {RES_Notes_Contents_Screen_Alt, "note", 0, 0, 0},
    {RES_NoContent_Screen, "empty", 0, 0, 0},
    {RES_No_Photos_Screen, "empty", 0, 0, 0},
    {RES_AddressViewer_ContactDetails_Screen, "contact", 0, 0, 1},
    {RES_Calendar_Event_Screen, "event", 0, 0, 1},
    {RES_ToDo_Item_Screen, "todo", 0, 0, 1},
};

static u32 screen_of(void *controller)
{
    u32 screen = controller ? rvx_screen_id(controller) : 0;
    for (u32 i = 0; i < sizeof screens / sizeof *screens; i++)
        if (screens[i].screen == screen)
            return i;
    return NONE;
}

int page_text_fits(void *controller)
{
    return screen_of(controller) != NONE;
}

const char *page_text_id(void *controller)
{
    u32 at = screen_of(controller);
    return at != NONE ? screens[at].id : page_apple_text.id;
}

int page_text_joined(void *controller)
{
    u32 at = screen_of(controller);
    return at != NONE && screens[at].layouts;
}

int page_text_runs(void *controller)
{
    u32 at = screen_of(controller);
    return at != NONE && screens[at].runs;
}

/* The layouts the page shows, from `*first` on. */
static u32 layouts_of(void *controller, u32 *first)
{
    if (!page_text_joined(controller)) {
        *first = apple_layout(controller);
        return 1;
    }
    u32 at = screen_of(controller);
    *first = screens[at].first;
    return screens[at].layouts;
}

/* The views of the layouts. */

struct view {
    u32 source, instance, template, font;
    uint8_t edge[ViewDescriptor_top_anchor_mode + 4 - ViewDescriptor_top_offset];
    uint8_t gap;  /* starts a section below the view above it */
    uint8_t used; /* its text is the value of another */
};

struct views {
    struct view *view; /* NULL to count them */
    u32 count, instances;
    int later; /* in a layout after the first */
};

static u32 each_view(const void *views, const uint8_t *instance, void *argument)
{
    (void)views;
    struct views *all = argument;
    u32 template = core_word_at(instance, SsinInstance_template), source;
    const void *described = apple_resource(Resource_View, template);
    struct core_block b;
    /* Every layout of About has the used and the free space at its top. */
    if (apple_is_status_bar(template) ||
        (all->later && template == RES_About_Top_Template))
        return 0;
    all->instances++;
    for (u32 i = 0; described && i < core_blocks_count(described); i++) {
        if (!core_block_at(described, i, &b) || !apple_view_text(instance, &b, &source))
            continue;
        if (all->view) {
            struct view *v = all->view + all->count;
            *v = (struct view){.source = source,
                               .instance = all->instances,
                               .template = template,
                               .font = core_word_at(b.data, TextViewDescriptor_font)};
            for (u32 j = 0; j < sizeof v->edge; j++)
                v->edge[j] = b.data[ViewDescriptor_top_offset + j];
            v->gap =
                core_word_at(b.data, ViewDescriptor_top_anchor_mode) ==
                    AnchorMode_Bottom &&
                (int32_t)core_word_at(b.data, ViewDescriptor_top_offset) >= SECTION_GAP;
        }
        all->count++;
    }
    return 0;
}

static int is_label(const struct view *v)
{
    return v->font == RES_Settings_SmallFontBold ||
           v->font == RES_Calendar_Event_Heading_Font;
}

static int same_edge(const struct view *a, const struct view *b)
{
    for (u32 i = 0; i < sizeof a->edge; i++)
        if (a->edge[i] != b->edge[i])
            return 0;
    return 1;
}

/* The view with the value of label `at`: the next one on the same line, else the next. */
static struct view *value_of(const struct views *all, u32 at)
{
    struct view *label = all->view + at, *next = NULL;
    for (u32 i = at + 1; i < all->count; i++) {
        struct view *v = all->view + i;
        if (v->instance != label->instance)
            break;
        if (is_label(v) || v->used)
            continue;
        if (same_edge(label, v))
            return v;
        if (i == at + 1)
            next = v;
    }
    return next;
}

/* The paragraphs. */

struct text_row {
    struct source
        label;       /* of a fixed text, read in the draw. Service 0 for a copied one */
    u32 text, value; /* where the copies start */
    uint8_t heading, section;
};

struct page_texts {
    u32 count, bytes, used;
    char *copies;
    void *picture; /* of the contact, NULL for none */
    struct text_row rows[];
};

/* Copies `text`. The answer is 0 for an empty text and without memory. */
static u32 keep(struct page_texts *t, const char *text)
{
    u32 length = 0;
    while (text && text[length])
        length++;
    if (!length)
        return 0;
    if (t->used + length + 1 > t->bytes) {
        u32 bytes = (t->used + length + 1) * 3 / 2;
        char *more = osos_import_alloc(bytes);
        if (!more)
            return 0;
        for (u32 i = 1; i < t->used; i++) /* no text starts at 0 */
            more[i] = t->copies[i];
        osos_import_free(t->copies);
        t->copies = more;
        t->bytes = bytes;
    }
    u32 at = t->used;
    for (u32 i = 0; i <= length; i++)
        t->copies[at + i] = text[i];
    t->used += length + 1;
    return at;
}

static const char *plain_text(const struct source *s)
{
    void *service = apple_service(s->service, Interface_Model);
    return service ? NATIVE_CALL(ResourceService_GetString)(service, s->property)
                   : NULL;
}

/* The line below label `index` of About's first layout. Apple's page leaves it empty. */
static const char *size_text(u32 index)
{
    struct rv_disk_usage usage = {.size = sizeof usage};
    void *model = NATIVE_CALL(SettingsModel_GetInstance)();
    if (!model || rv_disk_usage_get(&usage) != RV_OK)
        return NULL;
    const uint64_t bytes[] = {usage.audio, usage.video, usage.photos, usage.other};
    return index < sizeof bytes / sizeof *bytes
               ? NATIVE_CALL(SettingsModel_FormatBytes)(model, bytes[index])
               : NULL;
}

static void read_rows(struct page_texts *t, const struct views *all)
{
    u32 sizes = 0, above = 0;
    for (u32 i = 0; i < all->count; i++) {
        struct view *v = all->view + i;
        struct text_row *row = t->rows + t->count;
        if (v->used || !apple_first_source(v->source, &row->label))
            continue;
        struct view *value = is_label(v) ? value_of(all, i) : NULL;
        const char *text = plain_text(&row->label);
        row->text = row->value = 0;
        if (value)
            value->used = 1;
        if (row->label.service != Service_String) {
            row->label.service = 0;
            row->text = keep(t, text);
        }
        if (!text || !*text)
            continue;
        if (value) {
            struct source s;
            row->value =
                keep(t, v->template == RES_About_Capacity_Template ? size_text(sizes++)
                        : apple_first_source(value->source, &s)    ? plain_text(&s)
                                                                   : NULL);
        }
        row->heading = (is_label(v) && !value) || v->font == RES_Settings_LargeFont ||
                       v->font == RES_Font_Bold;
        row->section = t->count && (v->gap || v->instance != above);
        above = v->instance;
        t->count++;
    }
}

/* The fields of the contact. */

static int shows_contact(void *controller)
{
    return rvx_screen_id(controller) == RES_AddressViewer_ContactDetails_Screen;
}

u32 page_text_contact(void *controller)
{
    void *model = shows_contact(controller) ? NATIVE_CALL(ContactsModel_Get)() : NULL;
    return model ? RV_FIELD(model, ContactsModel_current_index, u32) : NONE;
}

static u32 field_count(void)
{
    void *plain = apple_service(Service_ContactFields, Interface_Model);
    return plain ? (u32)NATIVE_CALL(ResourceService_GetResource)(
                       plain, Property_Count, ContactFieldsProperty_Label)
                 : 0;
}

/* Between two kinds of field the service has a row with a layout of its own and without
 * texts. The first row is a field. */
static void read_fields(struct page_texts *t, u32 count)
{
    void *fields = apple_service(Service_ContactFields, Interface_ResourceService);
    const void *of_field = NULL;
    int gap = 1;
    for (u32 i = 0; fields && i < count; i++) {
        const void *layout = NATIVE_CALL(ResourceService_GetIndexedResource)(
            fields, Property_Layout, ContactFieldsProperty_Label, i);
        if (!i)
            of_field = layout;
        if (layout != of_field) {
            gap = 1;
            continue;
        }
        struct text_row *row = t->rows + t->count;
        *row = (struct text_row){.section = t->count && gap};
        row->text =
            keep(t, NATIVE_CALL(ResourceService_GetIndexedResource)(
                        fields, Property_String, ContactFieldsProperty_Label, i));
        row->value =
            keep(t, NATIVE_CALL(ResourceService_GetIndexedResource)(
                        fields, Property_String, ContactFieldsProperty_Value, i));
        gap = 0;
        t->count++;
    }
}

/* A copy of the contact's photo: the model frees it for the next one. Without a photo
 * the model answers with a picture of the firmware. */
static void *read_picture(void)
{
    void *plain = apple_service(Service_Contacts, Interface_Model);
    const uint8_t *shown = plain ? NATIVE_CALL(ResourceService_GetResource)(
                                       plain, Property_Bitmap, ContactsProperty_Picture)
                                 : NULL;
    void *model = shown ? NATIVE_CALL(ContactsModel_Get)() : NULL;
    if (!model || (u32)(uintptr_t)shown != RV_FIELD(model, ContactsModel_picture, u32))
        return NULL;
    u32 bytes = RV_FIELD(model, ContactsModel_picture_bytes, u32);
    uint8_t *copy = osos_import_alloc(bytes);
    for (u32 i = 0; copy && i < bytes; i++)
        copy[i] = shown[i];
    return copy;
}

const void *page_text_picture(const struct frame *f)
{
    return f->drawn->texts ? f->drawn->texts->picture : NULL;
}

void page_text_free(struct frame *f)
{
    struct page_texts *t = f->drawn->texts;
    page_note_free(f);
    f->drawn->texts = NULL;
    if (!t)
        return;
    osos_import_free(t->picture);
    osos_import_free(t->copies);
    osos_import_free(t);
}

static void build_glyphs(struct frame *f)
{
    struct rv_page_row row = {.size = sizeof row};
    if (f->drawn->note)
        page_want(page_note_title(f));
    for (u32 i = 0; i < page_text_count(f); i++) {
        page_text_row(f, i, &row);
        page_want(row.label);
        page_want(row.value);
    }
    if (!rvx_drawing)
        (void)rvx_build_wanted_glyphs();
}

static void views_of(const struct frame *f, struct views *all)
{
    u32 first, layouts = layouts_of(f->stock_controller, &first);
    all->count = all->instances = 0;
    for (u32 i = 0; i < layouts; i++) {
        all->later = i != 0;
        apple_in_layout(first + i, each_view, all);
    }
}

void page_text_read(struct frame *f)
{
    struct views all = {.view = NULL};
    if (page_note_read(f)) {
        build_glyphs(f);
        return;
    }
    page_text_free(f);
    if (!f->stock_controller)
        return;
    views_of(f, &all);
    int contact = shows_contact(f->stock_controller);
    u32 fields = contact ? field_count() : 0;
    struct page_texts *t =
        osos_import_alloc(sizeof *t + (all.count + fields) * sizeof(struct text_row));
    all.view = osos_import_alloc((all.count + 1) * sizeof(struct view));
    if (t && all.view) {
        views_of(f, &all);
        *t = (struct page_texts){.used = 1};
        read_rows(t, &all);
        read_fields(t, fields);
        t->picture = contact ? read_picture() : NULL;
        f->drawn->texts = t;
    } else {
        osos_import_free(t);
    }
    osos_import_free(all.view);
    build_glyphs(f);
}

u32 page_text_count(const struct frame *f)
{
    return f->drawn->note    ? page_note_count(f)
           : f->drawn->texts ? f->drawn->texts->count
                             : 0;
}

void page_text_row(struct frame *f, u32 index, struct rv_page_row *out)
{
    const struct page_texts *t = f->drawn->texts;
    if (f->drawn->note) {
        page_note_row(f, index, out);
        return;
    }
    const struct text_row *row = t->rows + index;
    const char *text = row->label.service ? plain_text(&row->label)
                       : row->text        ? t->copies + row->text
                                          : NULL;
    out->label = text ? text : "";
    out->value = row->value ? t->copies + row->value : "";
    out->heading = row->heading;
    out->section = row->section;
}

static const char *title(const struct context *ctx)
{
    const char *note = page_note_title(apple_frame(ctx));
    return note ? note : apple_title(ctx);
}

const struct screen page_apple_text = {
    .id = "text",
    .title_text = title,
    .kind = RV_SCREEN_KIND_TEXT,
    .opened = apple_opened,
    .closed = apple_closed,
};
