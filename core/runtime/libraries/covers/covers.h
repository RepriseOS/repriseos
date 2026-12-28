/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "area.h"
#include "runtime/internal.h"
#include "osos.h"

enum { COVER_STRIP_BYTES = 16 * 1024 };

/* One of the fixed sizes a cover is stored in. */
struct cover_source {
    uint16_t format, side, row_bytes;
};

/* What the file task needs for one cover. It holds no pointer into the database,
 * which a library load can free. */
struct cover_job {
    struct osos_path path;
    u32 offset;
    const struct cover_source *source;
    u32 size;
    uint16_t *out; /* `size` rows of an even number of pixels */
    struct area area;
    uint8_t strip[COVER_STRIP_BYTES];
};

/* The library, NULL until it is there: while it loads and in disk mode. */
void *cover_browser(void);
/* 1 when the cover has a picture. Fills `job` but `out` when it is not NULL. */
int cover_find(void *browser, u32 artwork, u32 size, struct cover_job *job);
/* On the file task: reads and scales, OK or NOT_FOUND. */
int cover_load(void *job);
/* The pixels of Apple's empty cover, or NULL. */
const uint16_t *cover_proxy(u32 *side, u32 *pitch);
u32 cover_clock(void);
