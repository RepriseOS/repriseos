/* SPDX-License-Identifier: GPL-3.0-only */
/* The pictures screens decoded, kept while they show. */

#include "pages.h"
#include "osos.h"

static void *renew_load(void *owner, const char *name, u32 *bytes)
{
    return rvx_bitmap_load(owner, name, bytes);
}

static void renew_release(void *owner, void *data)
{
    rvx_free(owner, data);
}

void rvx_renew_bitmaps(struct frame *f)
{
    bitmaps_renew(f->bitmaps, renew_load, renew_release);
}

/* The bytes of a cache entry with its name copied behind it. */
static u32 entry_bytes(const char *name)
{
    u32 n = 0;
    while (name[n])
        n++;
    return sizeof(struct cached_bitmap) + n + 1;
}

struct cached_bitmap *rvx_interface_bitmaps;

void rvx_clear_cached_bitmaps(struct cached_bitmap **list)
{
    while (*list) {
        struct cached_bitmap *b = *list;
        *list = b->next;
        if (b->data)
            rvx_free(b->owner, b->data);
        rvx_count_free(b->owner, entry_bytes(b->name));
        osos_import_free(b);
    }
}

void rvx_forget_missing_bitmaps(struct cached_bitmap **list)
{
    while (*list) {
        struct cached_bitmap *b = *list;
        if (b->data) {
            list = &b->next;
            continue;
        }
        *list = b->next;
        rvx_count_free(b->owner, entry_bytes(b->name));
        osos_import_free(b);
    }
}

void rvx_clear_bitmaps(struct frame *f)
{
    rvx_clear_cached_bitmaps(&f->bitmaps);
}

const void *rvx_cached_bitmap(Pkg *owner, struct cached_bitmap **list,
                              const struct bitmap *bitmap, u32 *size)
{
    if (!bitmap || !bitmap->name)
        return NULL;
    u32 id = rvx_hash(bitmap->name);
    for (struct cached_bitmap *b = *list; b; b = b->next)
        if (b->id == id && b->owner == owner) {
            if (size)
                *size = b->size;
            return b->data;
        }
    u32 bytes = 0;
    void *data = rvx_bitmap_load(owner, bitmap->name, &bytes);
    /* A BMap whose rows fit the block it was loaded into. One that does not
     * load in a draw stays as an entry without data until the screen shows
     * again: every draw would read the disk. */
    int fits = data && bytes >= BMap_payload && rvx_bmap_whole(data) &&
               *(const u32 *)((const uint8_t *)data + BMap_payload_bytes) <=
                   bytes - BMap_payload;
    /* The name is copied: a pane's `bitmap_for` may reuse its buffer, and a
     * theme change decodes the bitmap again by name. */
    u32 entry = entry_bytes(bitmap->name);
    struct cached_bitmap *b = fits || rvx_drawing ? osos_import_alloc(entry) : NULL;
    if (data && (!b || !fits)) {
        rvx_free(owner, data);
        data = NULL;
        bytes = 0;
    }
    if (!b)
        return NULL;
    rvx_count_alloc(owner, entry);
    char *name = (char *)(b + 1);
    for (u32 i = 0; i + sizeof *b < entry; i++)
        name[i] = bitmap->name[i];
    b->size = bytes;
    if (size)
        *size = bytes;
    b->id = id;
    b->name = name;
    b->data = data;
    b->owner = owner;
    b->next = *list;
    *list = b;
    return data;
}

const void *rvx_frame_bitmap(struct frame *f, const struct bitmap *bitmap, u32 *size)
{
    return f ? rvx_cached_bitmap(f->ctx.self, &f->bitmaps, bitmap, size) : NULL;
}

const void *rvx_drawn_bitmap(const struct bitmap *bitmap, u32 *size)
{
    struct frame *f = rvx_drawing;
    return !f ? NULL
           : !f->page
               ? rvx_frame_bitmap(f, bitmap, size)
               : rvx_cached_bitmap(f->drawer, &rvx_interface_bitmaps, bitmap, size);
}
