/* SPDX-License-Identifier: GPL-3.0-only */
/* The contacts for extensions: the order of the fields, the name Apple lists, what is left
 * out, the lifetime of the texts, a load, and the contact of the stock page. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* The firmware's addresses fit 32 bits, the host's do not. */
#pragma GCC diagnostic ignored "-Wpragmas"
#pragma GCC diagnostic ignored "-Wunknown-warning-option"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/resident/patch.h"
#undef PATCH_ARM
#define PATCH_ARM
#include "../../../core/runtime/internal.h"
#include "rv_api.h"
#undef _Static_assert
#undef NATIVE_CALL
#define NATIVE_CALL(name) fake_##name

/* A pointer of the host needs 8 bytes: the pointers of the model lie at twice their
 * offset, and a string holds the number of its text. */
#undef RV_FIELD
#define RV_FIELD(base, offset, type)                                                   \
    (((struct __attribute__((packed)) {                                                \
         __typeof__(type) at;                                                          \
     } *)((uint8_t *)(base) + (offset) * (sizeof(type) > 4 ? 2 : 1)))                  \
         ->at)

enum { PEOPLE = 7, MANY = 3, STRINGS = 64 };

struct person {
    const char *full, *title, *company, *nickname, *note;
    const char *phones[MANY], *emails[MANY], *webs[MANY], *addresses[MANY];
};
static const struct person people[PEOPLE] = {
    {.full = "Zoe Last",
     .title = "Engineer",
     .company = "Acme",
     .nickname = "Zo",
     .note = "One\nTwo",
     .phones = {"1", "2"},
     .emails = {"z@a"},
     .webs = {"a.example"},
     .addresses = {"Street 1\nTown"}},
    {.company = "Bakery", .phones = {"3"}},
    {.company = "Cinema", .nickname = "Cy"},
    {.emails = {"d@a"}, .phones = {"4"}},
    {.full = "Only Name"},
    /* A company's card, and a full name that is the nickname. */
    {.full = "Dairy", .company = "Dairy", .phones = {"5"}},
    {.full = "Kit", .company = "Eatery", .nickname = "Kit"},
};
static _Alignas(8) uint8_t model[0x200], contacts[PEOPLE][Contact_bytes];
static void *order[PEOPLE], *instance = model;
static uint8_t loading;
static int sorted, sorts, selects;

static char *strings[STRINGS];
static u32 live;

static void hold(struct NativeString *string, const char *text)
{
    u32 number = 0;
    if (text && *text) {
        for (number = 1; strings[number]; number++)
            assert(number + 1 < STRINGS);
        strings[number] = malloc(strlen(text) + 1);
        strcpy(strings[number], text);
        live++;
    }
    memcpy((uint8_t *)string + NativeString_data, &number, sizeof number);
}

static u32 number_of(const struct NativeString *string)
{
    u32 number;
    memcpy(&number, (const uint8_t *)string + NativeString_data, sizeof number);
    return number;
}

static struct NativeString *fake_NativeString_Destroy(struct NativeString *string)
{
    u32 number = number_of(string);
    if (number) {
        /* A text used after its string is gone must not look right. */
        free(strings[number]);
        strings[number] = NULL;
        live--;
    }
    hold(string, NULL);
    return string;
}

static char *fake_NativeString_GetUtf8(struct NativeString *string)
{
    static char empty[1];
    return number_of(string) ? strings[number_of(string)] : empty;
}

static struct NativeString *
fake_NativeString_InitCopy(struct NativeString *string,
                           const struct NativeString *source)
{
    hold(string, fake_NativeString_GetUtf8((struct NativeString *)(uintptr_t)source));
    return string;
}

static int fake_NativeString_Equals(const struct NativeString *left,
                                    const struct NativeString *right)
{
    return !strcmp(fake_NativeString_GetUtf8((struct NativeString *)(uintptr_t)left),
                   fake_NativeString_GetUtf8((struct NativeString *)(uintptr_t)right));
}

static const struct person *person(const void *contact)
{
    size_t i = (size_t)((const uint8_t *)contact - contacts[0]) / Contact_bytes;
    assert(i < PEOPLE);
    return &people[i];
}

static void *fake_ContactsModel_Get(void)
{
    return instance;
}

static void *fake_ContactArray_Get(void *array, int index)
{
    assert(array == model + ContactsModel_contacts && !loading);
    assert(index >= 0 && index < PEOPLE);
    return order[index];
}

/* As the firmware does: nothing when the order holds, else the current contact goes. The
 * test's order is the reverse of the files'. */
static void fake_ContactsModel_ApplySortPreference(void *m)
{
    assert(m == model && !loading);
    if (sorted)
        return;
    sorted = 1;
    sorts++;
    for (int i = 0; i < PEOPLE; i++) {
        order[i] = contacts[PEOPLE - 1 - i];
        const struct person *p = person(order[i]);
        RV_FIELD(order[i], Contact_name_source, u32) =
            p->full       ? ContactNameSource_FullName
            : p->nickname ? ContactNameSource_Nickname
            : p->company  ? ContactNameSource_Company
            : *p->emails  ? ContactNameSource_Email
                          : ContactNameSource_Phone;
        struct NativeString *name =
            (struct NativeString *)((uint8_t *)order[i] + Contact_display_name);
        fake_NativeString_Destroy(name);
        hold(name, p->full       ? p->full
                   : p->nickname ? p->nickname
                   : p->company  ? p->company
                   : *p->emails  ? *p->emails
                                 : *p->phones);
    }
    RV_FIELD(model, ContactsModel_current, void *) = NULL;
    RV_FIELD(model, ContactsModel_current_index, int32_t) = -1;
}

static void fake_ContactsModel_Select(void *m, int index, int notify)
{
    assert(m == model && !notify);
    selects++;
    RV_FIELD(model, ContactsModel_current, void *) = order[index];
    RV_FIELD(model, ContactsModel_current_index, int32_t) = index;
}

static void fake_Contact_GetProperty(struct NativeString *out, void *contact,
                                     uint32_t property)
{
    const struct person *p = person(contact);
    u32 source = RV_FIELD(contact, Contact_name_source, u32);
    assert(sorted && !number_of(out));
    switch (property) {
    case ContactsProperty_Rows:
        hold(out,
             fake_NativeString_GetUtf8(
                 (struct NativeString *)((uint8_t *)contact + Contact_display_name)));
        return;
    case ContactsProperty_Title:
        hold(out, p->title);
        return;
    case ContactsProperty_Company:
        hold(out, source == ContactNameSource_Company ? "" : p->company);
        return;
    default:
        assert(!"another property");
    }
}

static void fake_Contact_GetIndexedProperty(struct NativeString *out, void *contact,
                                            uint32_t property, int index)
{
    const struct person *p = person(contact);
    assert(index >= 0 && index < MANY && !number_of(out));
    switch (property) {
    case ContactsProperty_PhoneLabel:
        hold(out, index ? "Home:" : "Mobile:");
        return;
    case ContactsProperty_Phone:
        hold(out, p->phones[index]);
        return;
    case ContactsProperty_EmailLabel:
    case ContactsProperty_WebPageLabel:
    case ContactsProperty_AddressLabel:
        hold(out, "Work:");
        return;
    case ContactsProperty_Email:
        hold(out, p->emails[index]);
        return;
    case ContactsProperty_WebPage:
        hold(out, p->webs[index]);
        return;
    case ContactsProperty_Address:
        hold(out, p->addresses[index]);
        return;
    case ContactsProperty_NoteLabel:
        hold(out, "Notes:");
        return;
    case ContactsProperty_NoteText:
        hold(out, p->note);
        return;
    default:
        assert(!"another property");
    }
}

#undef ADDR_ContactsModel_Loading
#define ADDR_ContactsModel_Loading ((uintptr_t)&loading)
const struct rvx_library_export rvx_library_exports[1];
/* The section of the library's descriptor has no place on the host. */
#define section(name) unused
#include "../../../core/runtime/libraries/contacts/contacts.c"
#undef section

static u32 total(const char *const *texts)
{
    u32 n = 0;
    while (n < MANY && texts[n])
        n++;
    return n;
}

static void fill(void)
{
    RV_FIELD(model, ContactsModel_contact_count, u32) = PEOPLE;
    RV_FIELD(model, ContactsModel_current_index, int32_t) = -1;
    for (int i = 0; i < PEOPLE; i++) {
        order[i] = contacts[i];
        RV_FIELD(contacts[i], Contact_phone_count, u32) = total(people[i].phones);
        RV_FIELD(contacts[i], Contact_email_count, u32) = total(people[i].emails);
        RV_FIELD(contacts[i], Contact_web_page_count, u32) = total(people[i].webs);
        RV_FIELD(contacts[i], Contact_address_count, u32) = total(people[i].addresses);
        hold((struct NativeString *)(contacts[i] + Contact_nickname),
             people[i].nickname);
    }
}

struct expected {
    u32 kind;
    const char *label, *value;
};

/* Contact `index` has these fields and no other. */
static void check(u32 index, const struct expected *expected, u32 count)
{
    struct rv_contact_field field = {.size = sizeof field};
    for (u32 i = 0; i < count; i++) {
        assert(rv_contact_field(index, i, &field) == RV_OK);
        assert(field.size == sizeof field && field.kind == expected[i].kind);
        assert(!strcmp(field.label, expected[i].label));
        assert(!strcmp(field.value, expected[i].value));
    }
    assert(rv_contact_field(index, count, &field) == RV_NOT_FOUND);
    assert(rv_contact_field(index, count + 1, &field) == RV_NOT_FOUND);
    assert(rv_contact_field(index, UINT32_MAX, &field) == RV_NOT_FOUND);
}

#define CHECK(index, ...)                                                              \
    do {                                                                               \
        static const struct expected list[] = {__VA_ARGS__};                           \
        check(index, list, sizeof list / sizeof *list);                                \
    } while (0)

static void test_load(void)
{
    struct rv_contact_field field = {.size = sizeof field};
    u32 count = 77;
    /* From the start the byte is set and there is no model. */
    loading = 1;
    instance = NULL;
    assert(rv_contact_count(&count) == RV_NOT_READY);
    assert(rv_contact_field(0, 0, &field) == RV_NOT_READY);
    loading = 0;
    assert(rv_contact_count(&count) == RV_NOT_READY);
    assert(rv_contact_field(0, 0, &field) == RV_NOT_READY);
    loading = 1;
    instance = model;
    assert(rv_contact_count(&count) == RV_NOT_READY);
    assert(rv_contact_field(0, 0, &field) == RV_NOT_READY);
    assert(count == 77 && !sorts);
    loading = 0;
    assert(rv_contact_count(&count) == RV_OK && count == PEOPLE && sorts == 1);
}

static void test_arguments(void)
{
    struct rv_contact_field field = {.size = sizeof field - 1};
    assert(rv_contact_count(NULL) == RV_BAD_ARGUMENT);
    assert(rv_contact_field(0, 0, NULL) == RV_BAD_ARGUMENT);
    assert(rv_contact_field(0, 0, &field) == RV_BAD_ARGUMENT);
    field.size = sizeof field;
    assert(rv_contact_field(PEOPLE, 0, &field) == RV_NOT_FOUND);
    assert(rv_contact_field(UINT32_MAX, 0, &field) == RV_NOT_FOUND);
}

static void test_fields(void)
{
    CHECK(6, {RV_CONTACT_NAME, "", "Zoe Last"}, {RV_CONTACT_JOB_TITLE, "", "Engineer"},
          {RV_CONTACT_COMPANY, "", "Acme"}, {RV_CONTACT_NICKNAME, "", "Zo"},
          {RV_CONTACT_PHONE, "Mobile:", "1"}, {RV_CONTACT_PHONE, "Home:", "2"},
          {RV_CONTACT_EMAIL, "Work:", "z@a"}, {RV_CONTACT_WEB, "Work:", "a.example"},
          {RV_CONTACT_ADDRESS, "Work:", "Street 1\nTown"},
          {RV_CONTACT_NOTE, "Notes:", "One\nTwo"});
    /* The company or the nickname as the name is no field of its own. */
    CHECK(5, {RV_CONTACT_NAME, "", "Bakery"}, {RV_CONTACT_PHONE, "Mobile:", "3"});
    CHECK(4, {RV_CONTACT_NAME, "", "Cy"}, {RV_CONTACT_COMPANY, "", "Cinema"});
    CHECK(3, {RV_CONTACT_NAME, "", "d@a"}, {RV_CONTACT_PHONE, "Mobile:", "4"},
          {RV_CONTACT_EMAIL, "Work:", "d@a"});
    CHECK(2, {RV_CONTACT_NAME, "", "Only Name"});
    CHECK(1, {RV_CONTACT_NAME, "", "Dairy"}, {RV_CONTACT_PHONE, "Mobile:", "5"});
    CHECK(0, {RV_CONTACT_NAME, "", "Kit"}, {RV_CONTACT_COMPANY, "", "Eatery"});
}

/* The texts outlive rv_contact_count and the start of a load. The library holds two
 * strings at most. */
static void test_lifetime(void)
{
    struct rv_contact_field kept = {.size = sizeof kept}, other = kept;
    u32 count, before;
    assert(rv_contact_field(0, 0, &other) == RV_OK);
    before = live;
    assert(rv_contact_field(6, 4, &kept) == RV_OK);
    assert(rv_contact_count(&count) == RV_OK);
    loading = 1;
    assert(rv_contact_field(6, 5, &other) == RV_NOT_READY);
    loading = 0;
    assert(!strcmp(kept.label, "Mobile:") && !strcmp(kept.value, "1"));
    for (u32 i = 0; i < 10; i++)
        assert(rv_contact_field(6, i, &other) == RV_OK);
    assert(live <= before + 1);
}

static void test_open_contact(void)
{
    u32 count;
    RV_FIELD(model, ContactsModel_current, void *) = contacts[1];
    RV_FIELD(model, ContactsModel_current_index, int32_t) = 5;
    assert(rv_contact_count(&count) == RV_OK && !selects);
    test_fields();
    assert(RV_FIELD(model, ContactsModel_current, void *) == contacts[1] && !selects);
    /* After a change of the setting the same contact is open in its new place. */
    sorted = 0;
    RV_FIELD(model, ContactsModel_current_index, int32_t) = 1;
    assert(rv_contact_count(&count) == RV_OK && selects == 1);
    assert(RV_FIELD(model, ContactsModel_current, void *) == contacts[1]);
    assert(RV_FIELD(model, ContactsModel_current_index, int32_t) == 5);
}

int main(void)
{
    fill();
    test_load();
    test_arguments();
    test_fields();
    test_lifetime();
    test_open_contact();
    /* Without contacts. */
    u32 count;
    struct rv_contact_field field = {.size = sizeof field};
    RV_FIELD(model, ContactsModel_contact_count, u32) = 0;
    assert(rv_contact_count(&count) == RV_OK && !count);
    assert(rv_contact_field(0, 0, &field) == RV_NOT_FOUND);
    for (u32 i = 0; i < STRINGS; i++)
        free(strings[i]);
    puts("contacts: ok");
    return 0;
}
