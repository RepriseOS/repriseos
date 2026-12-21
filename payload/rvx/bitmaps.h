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
    void *data;
    uint32_t size;
};

/* Decodes each cached bitmap again and copies the result over the old bytes,
 * so a view that holds `data` draws the new pixels. A decode that fails or has
 * another size leaves the old bitmap. */
static inline void bitmaps_renew(struct cached_bitmap *b,
                                 void *(*load)(void *arg, const char *name,
                                               uint32_t *bytes),
                                 void (*release)(void *arg, void *data), void *arg)
{
    for (; b; b = b->next) {
        uint32_t bytes;
        uint8_t *fresh = (uint8_t *)load(arg, b->name, &bytes);
        if (!fresh)
            continue;
        if (bytes == b->size)
            for (uint32_t i = 0; i < bytes; i++)
                ((uint8_t *)b->data)[i] = fresh[i];
        release(arg, fresh);
    }
}
