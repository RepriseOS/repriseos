/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's contacts, in the order of Extras > Contacts, see docs/contacts.md. The first
 * call after the iPod read them sorts them. No call reads the disk. The contact that is
 * open on Apple's screens stays open. UI task.
 *
 * RV_NOT_READY while the iPod reads the contacts: after the start and after a computer was
 * connected. Try again in a tick. */

#ifndef RV_CONTACTS_H
#define RV_CONTACTS_H
#include "rv_api.h"

enum rv_contact_field_kind {
    RV_CONTACT_NAME, /* the first field of every contact, as Apple's list shows it */
    RV_CONTACT_JOB_TITLE,
    RV_CONTACT_COMPANY, /* left out when it is the name. Can have several lines. Apple's
                           page does not show it */
    RV_CONTACT_NICKNAME, /* left out when it is the name. Apple's page does not show it */
    RV_CONTACT_PHONE,
    RV_CONTACT_EMAIL,
    RV_CONTACT_WEB,
    RV_CONTACT_ADDRESS, /* several lines */
    RV_CONTACT_NOTE,    /* can have several lines */
};

struct rv_contact_field {
    uint32_t size;
    uint32_t kind;     /* rv_contact_field_kind */
    const char *label; /* Apple's word in the iPod's language, such as "Mobile:". "" for
                          the first four kinds */
    const char *value;
};

/* Writes the number of contacts to `count`, 0 without any. RV_BAD_ARGUMENT for NULL. */
int (rv_contact_count)(uint32_t *count);

/* Field `index` of contact `contact`, in the order of the enum, preferred phone numbers
 * and mail addresses first. Set `size` before the call. Read from 0 up to RV_NOT_FOUND. A
 * list needs only index 0.
 *
 * The texts stay valid until the next call of rv_contact_field or until the callback
 * returns. RV_NOT_FOUND for a contact past the last one too. RV_BAD_ARGUMENT for a small
 * `size`. */
int (rv_contact_field)(uint32_t contact, uint32_t index, struct rv_contact_field *field);

#endif
