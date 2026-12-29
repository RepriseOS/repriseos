/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include <stdint.h>

/* A bitmap a screen decoded, kept until the screen closes, with its name
 * copied behind the entry. Apple's views of a list or choice screen hold
 * `data` while the screen is open. */
struct cached_bitmap {
    struct cached_bitmap *next;
    uint32_t id;
    const char *name;
    void *data; /* NULL when it did not load */
    uint32_t size;
    void *owner; /* the extension it is an asset of */
};

static inline int rvx_is_pane_icon(const uint32_t *image, uint32_t bytes)
{
    return image && bytes == 28 + 80 * 121 && image[0] == 8 && image[1] == 0x00080050 &&
           image[2] == 0 && image[3] == 0 && image[4] == 121 && image[5] == 78 &&
           image[6] == bytes - 28;
}

/* Decodes each cached bitmap again and copies the result over the old bytes,
 * so a view that holds `data` draws the new pixels. The view retains the pointer, so
 * enforce the same pane icon layout as when the view first bound it. */
static inline void bitmaps_renew(struct cached_bitmap *b,
                                 void *(*load)(void *owner, const char *name,
                                               uint32_t *bytes),
                                 void (*release)(void *owner, void *data))
{
    for (; b; b = b->next) {
        uint32_t bytes;
        uint8_t *fresh = (uint8_t *)load(b->owner, b->name, &bytes);
        if (!fresh)
            continue;
        if (bytes == b->size && rvx_is_pane_icon((const uint32_t *)fresh, bytes))
            for (uint32_t i = 0; i < bytes; i++)
                ((uint8_t *)b->data)[i] = fresh[i];
        release(b->owner, fresh);
    }
}
