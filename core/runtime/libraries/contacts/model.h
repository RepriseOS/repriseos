/* SPDX-License-Identifier: GPL-3.0-only */
/* Apple's contacts in the order of the stock list.
 *
 * A load runs on a task of its own. It sets ContactsModel_Loading before it frees the
 * contacts, and the byte is 1 from the start on, before the model exists. */
#pragma once
#include "runtime/internal.h"
#include "osos-2.0.5.h"
#include "rv_api.h"

static inline int contacts_load(void)
{
    return *(const volatile uint8_t *)ADDR_ContactsModel_Loading;
}

static inline void *contact_at(void *model, u32 index)
{
    return NATIVE_CALL(ContactArray_Get)((uint8_t *)model + ContactsModel_contacts,
                                         (int)index);
}

static inline u32 contact_count(void *model)
{
    return RV_FIELD(model, ContactsModel_contact_count, u32);
}

/* The model with its contacts in the order of the stock list, NULL during a load.
 * Apple sorts them, and writes the names of the list, only as that list opens. A sort
 * after a load or a change of Sort By or the language drops the current contact,
 * which is selected again here. */
static inline void *sorted_contacts(void)
{
    if (contacts_load())
        return NULL;
    void *model = NATIVE_CALL(ContactsModel_Get)();
    if (!model)
        return NULL;
    void *current = RV_FIELD(model, ContactsModel_current, void *);
    NATIVE_CALL(ContactsModel_ApplySortPreference)(model);
    if (!current || RV_FIELD(model, ContactsModel_current, void *))
        return model;
    for (u32 i = 0; i < contact_count(model); i++)
        if (contact_at(model, i) == current) {
            NATIVE_CALL(ContactsModel_Select)(model, (int)i, 0);
            break;
        }
    return model;
}
