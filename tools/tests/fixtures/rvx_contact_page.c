/* SPDX-License-Identifier: GPL-3.0-only */

/* The page of a contact (text.c): the name and the title from the layout, then the rows
 * of the service with the fields, and the photo. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
#include "../../../core/runtime/libraries/pages/apple.h"
#undef _Static_assert
#undef NATIVE_CALL
#define NATIVE_CALL(name) host_##name
#define osos_import_alloc malloc
#define osos_import_free free

static void *host_ResourceService_GetResource(void *s, u32 type, u32 property);
static const char *host_ResourceService_GetString(void *s, u32 property);
static void *host_ResourceService_GetIndexedResource(void *s, u32 type, u32 property,
                                                     u32 row);
static void *host_ContactsModel_Get(void);
static void *host_SettingsModel_GetInstance(void);
static const char *host_SettingsModel_FormatBytes(void *model, uint64_t bytes);

#include "../../../core/runtime/libraries/pages/text.c"

/* Number, number, gap, address; the last kind has no label. */
enum { LAYOUT_FIELD = 5, LAYOUT_GAP = 6 };

static const struct {
    u32 layout;
    const char *label, *value;
} fields[] = {
    {LAYOUT_FIELD, "Home:", "1"}, {LAYOUT_FIELD, "Mobile:", "2"},
    {LAYOUT_GAP, NULL, NULL},     {LAYOUT_FIELD, "Work:", "Main St\nTown"},
    {LAYOUT_GAP, NULL, NULL},     {LAYOUT_FIELD, "", "Note"},
};

static u32 shown = 6, photo_bytes = 5;
static int contacts, rows, plain_rows, no_photo, has_job;
static u32 model[ContactsModel_picture_bytes / 4 + 1];
static uint8_t *photo;
static const char *const names[] = {"Anna", "Pilot"};

u32 rvx_screen_id(void *controller)
{
    return *(u32 *)controller;
}

void *apple_service(u32 id, u32 interface)
{
    assert(id != Service_ContactFields || interface == Interface_Model ||
           interface == Interface_ResourceService);
    return id == Service_ContactFields && interface == Interface_Model ? &plain_rows
           : id == Service_ContactFields                               ? &rows
           : id == Service_Contacts                                    ? &contacts
                                                                       : NULL;
}

static void *host_ResourceService_GetResource(void *s, u32 type, u32 property)
{
    if (s == &plain_rows) {
        assert(type == Property_Count);
        return (void *)(uintptr_t)shown;
    }
    assert(s == &contacts && type == Property_Bitmap &&
           property == ContactsProperty_Picture);
    return no_photo ? (void *)names : photo;
}

static const char *host_ResourceService_GetString(void *s, u32 property)
{
    assert(s == &contacts);
    return property == ContactsProperty_FormattedName ? names[0]
           : has_job                                  ? names[1]
                                                      : "";
}

/* All texts share one buffer, as Apple's do. */
static void *host_ResourceService_GetIndexedResource(void *s, u32 type, u32 property,
                                                     u32 row)
{
    static char text[32];
    assert(s == &rows && row < shown);
    if (type == Property_Layout)
        return (void *)(uintptr_t)fields[row].layout;
    assert(type == Property_String && fields[row].label);
    snprintf(text, sizeof text, "%s",
             property == ContactFieldsProperty_Label ? fields[row].label
                                                     : fields[row].value);
    return text;
}

static void *host_ContactsModel_Get(void)
{
    return model;
}

static void *host_SettingsModel_GetInstance(void)
{
    return NULL;
}

static const char *host_SettingsModel_FormatBytes(void *m, uint64_t bytes)
{
    (void)m, (void)bytes;
    return NULL;
}

int(rv_disk_usage_get)(struct rv_disk_usage *usage)
{
    (void)usage;
    return RV_NOT_READY;
}

const void *apple_resource(u32 type, u32 id)
{
    static const int described;
    return type == Resource_View && id == RES_AddressViewer_ContactDetails_Template
               ? &described
               : NULL;
}

int apple_is_status_bar(u32 template)
{
    (void)template;
    return 0;
}

u32 apple_layout(void *controller)
{
    (void)controller;
    return RES_AddressViewer_ContactDetails_Screen_Default;
}

u32 apple_in_layout(u32 layout, u32 (*use)(const void *, const uint8_t *, void *),
                    void *argument)
{
    static const u32 instance[SsinInstance_flags / 4 + 1] = {
        [SsinInstance_template / 4] = RES_AddressViewer_ContactDetails_Template};
    assert(layout == RES_AddressViewer_ContactDetails_Screen_Default);
    return use(NULL, (const uint8_t *)instance, argument);
}

uint32_t core_blocks_count(const void *list)
{
    (void)list;
    return 2;
}

uint32_t core_word_at(const void *data, uint32_t at)
{
    return *(const uint32_t *)((const uint8_t *)data + at);
}

static uint8_t views[2][TextViewDescriptor_font + 8];

int core_block_at(const void *list, uint32_t i, struct core_block *out)
{
    (void)list;
    *(u32 *)(views[0] + TextViewDescriptor_font) = RES_Font_Bold;
    *(u32 *)(views[1] + TextViewDescriptor_font) = RES_Font_BoldSmall;
    *out = (struct core_block){
        .kind = ViewType_Text, .bytes = sizeof views[i], .data = views[i]};
    return 1;
}

int apple_view_text(const uint8_t *instance, const struct core_block *view, u32 *source)
{
    (void)instance;
    *source = view->data == views[0] ? 1 : 2;
    return 1;
}

int apple_first_source(u32 sorc, struct source *out)
{
    *out = (struct source){Service_Contacts, sorc == 1 ? ContactsProperty_FormattedName
                                                       : ContactsProperty_Title};
    return 1;
}

const char *apple_title(const struct context *ctx)
{
    (void)ctx;
    return "Contacts";
}

void apple_opened(const struct context *ctx)
{
    (void)ctx;
}

void apple_closed(const struct context *ctx)
{
    (void)ctx;
}

int page_note_read(struct frame *f)
{
    (void)f;
    return 0;
}

void page_note_free(struct frame *f)
{
    (void)f;
}

u32 page_note_count(const struct frame *f)
{
    (void)f;
    return 0;
}

void page_note_row(const struct frame *f, u32 index, struct rv_page_row *out)
{
    (void)f, (void)index, (void)out;
}

const char *page_note_title(const struct frame *f)
{
    (void)f;
    return NULL;
}

struct frame *apple_frame(const struct context *ctx)
{
    return (struct frame *)ctx;
}

void page_want(const char *text)
{
    (void)text;
}

int rvx_build_wanted_glyphs(void)
{
    return 0;
}

struct frame *rvx_drawing;
static struct frame page;
static struct rvx_page drawn;

static int is(u32 index, const char *wanted)
{
    char line[64];
    struct rv_page_row row = {.size = sizeof row};
    page_text_row(&page, index, &row);
    snprintf(line, sizeof line, "%s|%s%s%s", row.label, row.value,
             row.heading ? " heading" : "", row.section ? " section" : "");
    return !strcmp(line, wanted);
}

static void take_photo(const char *pixels)
{
    free(photo);
    photo = malloc(photo_bytes);
    memcpy(photo, pixels, photo_bytes);
    model[ContactsModel_picture / 4] = (u32)(uintptr_t)photo;
    model[ContactsModel_picture_bytes / 4] = photo_bytes;
}

int main(void)
{
    static u32 controller = RES_AddressViewer_ContactDetails_Screen;
    page.stock_controller = &controller;
    page.drawn = &drawn;
    page.page = &page_apple_text;
    assert(page_text_fits(&controller) && page_text_runs(&controller));
    assert(!strcmp(page_text_id(&controller), "contact"));

    has_job = 1;
    take_photo("ANNA");
    page_text_read(&page);
    assert(page_text_count(&page) == 6);
    assert(is(0, "Anna| heading") && is(1, "Pilot|"));
    assert(is(2, "Home:|1 section") && is(3, "Mobile:|2"));
    assert(is(4, "Work:|Main St\nTown section") && is(5, "|Note section"));

    RV_FIELD(model, ContactsModel_current_index, u32) = 7;
    assert(page_text_contact(page.stock_controller) == 7);

    /* The page keeps its photo when the model loads another. */
    const void *kept = page_text_picture(&page);
    assert(kept && kept != photo);
    take_photo("OTTO");
    assert(!memcmp(kept, "ANNA", 5));

    /* A contact with a name only, and Apple's picture for none. */
    has_job = 0;
    shown = 0;
    no_photo = 1;
    page_text_read(&page);
    assert(page_text_count(&page) == 1 && is(0, "Anna| heading"));
    assert(!page_text_picture(&page));

    page_text_free(&page);
    assert(!page_text_picture(&page));
    free(photo);
    return 0;
}
