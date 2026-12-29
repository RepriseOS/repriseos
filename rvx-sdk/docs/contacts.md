# Contacts

`rv_contacts.h` reads the contacts of Extras > Contacts. An extension can show them in a list and on a page of its own. The calls run on the UI task and only read. The core library `contacts` holds them.

| Call | |
|---|---|
| `rv_contact_count(&count)` | the number of contacts |
| `rv_contact_field(contact, index, &field)` | one field of a contact |

- The contacts come in the order of Extras > Contacts. The setting Sort By decides it. An index holds within one callback.
- The iPod reads the contacts in the background after the start and after a computer was connected. Until it is done, both calls return `RV_NOT_READY`. Try again in a tick.
- The first call after that sorts the contacts.
- No call reads the disk.
- The contact that is open on Apple's page stays open.

## Fields

Set `size` of the `struct rv_contact_field`. Read a contact from field 0 up to `RV_NOT_FOUND`.

| Kind | Value | Label |
|---|---|---|
| `RV_CONTACT_NAME` | the name in Apple's list. Always field 0 | "" |
| `RV_CONTACT_JOB_TITLE` | the job title | "" |
| `RV_CONTACT_COMPANY` | the company, with a department on the next line | "" |
| `RV_CONTACT_NICKNAME` | the nickname | "" |
| `RV_CONTACT_PHONE` | a phone number | Mobile:, Home:, Work: and others |
| `RV_CONTACT_EMAIL` | a mail address | Home: or Work: |
| `RV_CONTACT_WEB` | a web page | Home: or Work: |
| `RV_CONTACT_ADDRESS` | a postal address, on several lines | Home: or Work: |
| `RV_CONTACT_NOTE` | the note, which can have several lines | Notes: |

- The fields come in this order. A contact can have several phone numbers, mail addresses, web pages and postal addresses. The preferred phone numbers and mail addresses come first.
- A kind without a value is left out. The name is always there.
- A contact without a name is listed under its nickname, its company, its first mail address or its first phone number. The iPod takes the first of these it finds. With none of them the name is "".
- The nickname and the company are left out when they are the name. A mail address and a phone number stay.
- Apple's page shows neither the company nor the nickname.
- Labels are in the iPod's language.
- `label` and `value` stay valid until the next call of `rv_contact_field` or until the callback returns. Copy a text you keep.

## Example

```c
#include "rv_contacts.h"

static void draw_contact(uint32_t contact, rv_color color)
{
    struct rv_contact_field field = {.size = sizeof field};
    int y = 4;
    for (uint32_t i = 0; rv_contact_field(contact, i, &field) == RV_OK; i++) {
        if (*field.label) {
            rv_gfx_text(8, y, RV_FONT_TITLE, color, field.label);
            y += rv_gfx_line_height(RV_FONT_TITLE);
        }
        y = rv_gfx_paragraph(8, y, 304, RV_FONT_TEXT, color, field.value, 10);
    }
}
```
