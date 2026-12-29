# Contacts

`rv_contacts.h` reads the contacts of Extras > Contacts. An extension can show them in a list and on a page of its own. The calls run on the UI task and only read. The core libraries `contacts` and `covers` hold them.

| Call | |
|---|---|
| `rv_contact_count(&count)` | the number of contacts |
| `rv_contact_field(contact, index, &field)` | one field of a contact |
| `rv_contact_photo_get(self, contact, size, &bitmap)` | the photo of a contact as a picture for `rv_gfx_bitmap` |

- The contacts come in the order of Extras > Contacts. The setting Sort By decides it. An index holds within one callback.
- The iPod reads the contacts in the background after the start and after a computer was connected. Until it is done, the calls return `RV_NOT_READY`. Try again in a tick.
- The first call after that sorts the contacts.
- `rv_contact_count` and `rv_contact_field` do not read the disk.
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

## Photos

`rv_contact_photo_get` works like [`rv_cover_get`](media.md#covers). Call it in the draw callback for each photo on screen. The call never waits for the disk.

```c
const void *photo;
if (rv_contact_photo_get(self, contact, 40, &photo) == RV_OK)
    rv_gfx_bitmap(x, y, photo);
else
    draw_placeholder(x, y);
```

- `size` is 1 to 240 pixels. The picture is the square in the middle of the photo.
- The core loads one photo at a time, those of the latest draw first.
- The photos of one draw have 384 KB together, with covers and [photos](photos.md).
- The picture stays until the draw callback returns. Do not keep the pointer.

| Returns | When |
|---|---|
| `RV_OK` | `bitmap` is the photo |
| `RV_NOT_READY` | it loads, or the iPod reads the contacts or the library. The canvas draws again |
| `RV_NOT_READY` | a video plays or is paused in Now Playing. The canvas does not draw again for it |
| `RV_NOT_FOUND` | there is no such contact, it has no photo, or the iPod cannot show it |
| `RV_NO_MEMORY` | no room beside the other pictures of this draw, or on the heap. The canvas does not draw again for it |
| `RV_BAD_CONTEXT` | outside a draw callback of the extension |
| `RV_BAD_ARGUMENT` | a wrong size |

`bitmap` is NULL with every result other than `RV_OK`.

The iPod shows JPEG photos that are stored in the contact's `.vcf` file with `ENCODING=BASE64`. These do not work:

- progressive JPEGs
- JPEGs above 96 KB, 2 million pixels or 4096 pixels on a side
- JPEGs with a colour sampling other than 4:4:4, 4:2:2 and 4:2:0
- damaged JPEGs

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
