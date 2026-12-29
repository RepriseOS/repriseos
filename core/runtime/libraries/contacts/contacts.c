/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's contacts for extensions (rv_contact_*). The texts come from Apple's getters
 * for one contact, so the contact of the stock page stays the current one. */

#include "model.h"
#include "rv_api.h"
#include "rv_contacts.h"

/* The label and the value of the last field. Destroy leaves a string empty and takes one
 * of zeros too. */
static u32 texts[2][NativeString_bytes / 4];

#define LABEL ((struct NativeString *)texts[0])
#define VALUE ((struct NativeString *)texts[1])

/* The kinds a contact can have several of, in the order of Apple's page. */
static const struct {
    uint8_t kind, count;
    uint16_t label, value;
} groups[] = {
    {RV_CONTACT_PHONE, Contact_phone_count, ContactsProperty_PhoneLabel,
     ContactsProperty_Phone},
    {RV_CONTACT_EMAIL, Contact_email_count, ContactsProperty_EmailLabel,
     ContactsProperty_Email},
    {RV_CONTACT_WEB, Contact_web_page_count, ContactsProperty_WebPageLabel,
     ContactsProperty_WebPage},
    {RV_CONTACT_ADDRESS, Contact_address_count, ContactsProperty_AddressLabel,
     ContactsProperty_Address},
};

static const char *indexed(struct NativeString *text, void *contact, u32 property,
                           u32 index)
{
    NATIVE_CALL(NativeString_Destroy)(text);
    NATIVE_CALL(Contact_GetIndexedProperty)(text, contact, property, (int)index);
    return NATIVE_CALL(NativeString_GetUtf8)(text);
}

static const struct NativeString *text_at(const void *contact, u32 offset)
{
    return (const struct NativeString *)((const uint8_t *)contact + offset);
}

/* The value of a kind a contact has once, "" for none. The company and the nickname give
 * "" when they are the name: a company's vCard has the same full name. */
static const char *single(void *contact, u32 kind)
{
    static const uint16_t properties[] = {
        [RV_CONTACT_NAME] = ContactsProperty_Rows, /* Contact_display_name */
        [RV_CONTACT_JOB_TITLE] = ContactsProperty_Title,
        [RV_CONTACT_COMPANY] = ContactsProperty_Company,
    };
    NATIVE_CALL(NativeString_Destroy)(VALUE);
    if (kind != RV_CONTACT_NICKNAME)
        NATIVE_CALL(Contact_GetProperty)(VALUE, contact, properties[kind]);
    /* ContactsProperty_Nickname formats with a string the firmware does not have. */
    else
        NATIVE_CALL(NativeString_InitCopy)(VALUE, text_at(contact, Contact_nickname));
    if ((kind == RV_CONTACT_COMPANY || kind == RV_CONTACT_NICKNAME) &&
        NATIVE_CALL(NativeString_Equals)(VALUE, text_at(contact, Contact_display_name)))
        return "";
    return NATIVE_CALL(NativeString_GetUtf8)(VALUE);
}

static int give(struct rv_contact_field *field, u32 kind, const char *label,
                const char *value)
{
    field->kind = kind;
    field->label = label;
    field->value = value;
    return RV_OK;
}

/* The core's exports (rvx-sdk/core.toml). */

int rv_contact_count(uint32_t *count)
{
    if (!count)
        return RV_BAD_ARGUMENT;
    void *model = sorted_contacts();
    if (!model)
        return RV_NOT_READY;
    *count = contact_count(model);
    return RV_OK;
}

int rv_contact_field(uint32_t contact, uint32_t index, struct rv_contact_field *field)
{
    if (!field || field->size < sizeof *field)
        return RV_BAD_ARGUMENT;
    void *model = sorted_contacts();
    if (!model)
        return RV_NOT_READY;
    void *c = contact < contact_count(model) ? contact_at(model, contact) : NULL;
    if (!c)
        return RV_NOT_FOUND;
    if (!index)
        return give(field, RV_CONTACT_NAME, "", single(c, RV_CONTACT_NAME));
    u32 left = index - 1;
    for (u32 kind = RV_CONTACT_JOB_TITLE; kind <= RV_CONTACT_NICKNAME; kind++) {
        const char *value = single(c, kind);
        if (*value && !left--)
            return give(field, kind, "", value);
    }
    for (u32 i = 0; i < sizeof groups / sizeof *groups; i++) {
        u32 count = RV_FIELD(c, groups[i].count, u32);
        if (left < count)
            return give(field, groups[i].kind, indexed(LABEL, c, groups[i].label, left),
                        indexed(VALUE, c, groups[i].value, left));
        left -= count;
    }
    const char *note = indexed(VALUE, c, ContactsProperty_NoteText, 0);
    if (left || !*note)
        return RV_NOT_FOUND;
    return give(field, RV_CONTACT_NOTE,
                indexed(LABEL, c, ContactsProperty_NoteLabel, 0), note);
}

const struct rvx_library rvx_library __attribute__((used, section(".rvx.overlay"))) = {
    RVX_LIBRARY_MAGIC, rvx_library_exports, NULL, NULL, NULL};
