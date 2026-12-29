/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "area.h"
#include "runtime/internal.h"
#include "osos.h"

enum { COVER_STRIP_BYTES = 16 * 1024 };

/* A picture of the iPod. */
enum { COVER_MUSIC, COVER_PHOTO, COVER_CONTACT };

struct cover_key {
    u32 id;
    uint16_t size; /* of the square, 0 for a whole photo */
    uint8_t kind;
};

/* One of the fixed sizes a picture is stored in. */
struct cover_source {
    uint16_t format, width, height, row_bytes;
};

enum { PHOTO_WIDTH = 320, PHOTO_HEIGHT = 240 }; /* of a whole photo */

/* What the file task needs for one picture. It holds no pointer into the database,
 * which a library load can free. */
struct cover_job {
    struct osos_path path;
    u32 offset;                             /* of the first row it reads */
    uint16_t row_bytes, left, width, rows; /* the part it reads, in pixels */
    uint16_t size;                          /* as in the key */
    uint16_t *out; /* zeros, `size` rows of an even number of pixels */
    /* Of a contact only, 0 and NULL otherwise. */
    u32 text_bytes; /* the room `text` needs */
    char *text;     /* the JPEG, first as Base64 */
    u32 jpeg_bytes;
    uint16_t jpeg_width, jpeg_height;
    u32 quant[2]; /* where its quantisation tables are, for luma and chroma */
    struct area area;
    uint8_t strip[COVER_STRIP_BYTES];
};

/* The library, NULL until it is there: while it loads and in disk mode. */
void *cover_browser(void);
/* 1 when the cover or photo has a picture. Fills `job` but `out` when it is not NULL. */
int cover_find(void *browser, struct cover_key key, struct cover_job *job);
/* On the file task: reads and scales, OK or NOT_FOUND. A contact's photo it only reads. */
int cover_load(void *job);
/* The pixels of Apple's empty cover, or NULL. */
const uint16_t *cover_proxy(u32 *side, u32 *pitch);
u32 cover_clock(void);
/* A photo of an album, 0 for none. */
u32 cover_photo_id(void *browser, u32 album, u32 photo);
/* The photo of a contact, 0 for none and during a load of the contacts. */
u32 cover_contact_id(u32 index);
int cover_contact_find(u32 id, struct cover_job *job);
int cover_contact_load(struct cover_job *job);
/* On the UI task after cover_load: decodes and scales, OK or NOT_FOUND. */
int cover_contact_decode(struct cover_job *job);
int cover_contacts_load(void);
/* Whether the decoder takes the JPEG in `text`. Stores its size and tables, and changes
 * bytes of it. */
int cover_jpeg_check(struct cover_job *job);
void cover_jpeg_swap_quants(uint8_t swap[2][64]);
/* The library is not there. A canvas that asks as it draws draws again once it is. */
void cover_await(void);
