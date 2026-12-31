/* SPDX-License-Identifier: GPL-3.0-only */

/* Core overlays: runtime screens that only run while one of them is open,
 * kept as modules in reprise.bin's asset trailer (tools/recipe/rvx_runtime.py).
 * An overlay named `info` holds the screens `info` and `info.*`. It loads
 * when one of them opens and is freed once no core frame shows one of them.
 * Its words point into itself or into the runtime: each list of word offsets
 * adds its base. The core libraries (library.c) are modules of the same form.
 * An overlay starts no timers, binds no hooks and keeps no
 * pointer the runtime calls after its screens closed. */

#include "runtime/ui/pages.h"
#include "runtime/host.h"
#include "resident/string_equal.h"
#include "osos.h"

#define OVERLAY_FILE_MAGIC 0x564f5652u /* RVOV */
#define OVERLAY_MAX_BYTES (64u << 10)

/* The runtime's hash (rvx_trailer) ties an overlay to the runtime it was
 * linked against. */
struct overlay_header {
    u32 magic, runtime_hash, stored, memory, own, runtime;
};

static u32 loaded_name;
static uint8_t *image;
static u32 image_bytes;

static int read_exact(void *f, void *out, u32 n)
{
    u32 got;
    return !osos_file_read(f, out, n, &got) && got == n;
}

/* Adds `base` to each word the next `count` offsets name. */
static int relocate(void *f, uint8_t *image, u32 count, u32 base, u32 stored, u32 limit)
{
    u32 previous = 0;
    for (u32 done = 0; done < count;) {
        uint16_t offsets[64];
        u32 n = count - done < 64 ? count - done : 64;
        if (!read_exact(f, offsets, n * sizeof *offsets))
            return 0;
        for (u32 i = 0; i < n; i++) {
            u32 off = offsets[i] * 4u;
            if (off > stored - 4 || ((i || done) && off <= previous))
                return 0;
            u32 *word = (u32 *)(image + off);
            if (*word > limit)
                return 0;
            *word += base;
            previous = off;
        }
        done += n;
    }
    return 1;
}

uint8_t *rvx_trailer_module(u32 name, u32 *bytes, u32 *stored)
{
    struct core_assets a;
    struct overlay_header h;
    const struct entry *e = NULL;
    uint8_t *image = NULL;
    if (!rvx_core_assets_open(&a))
        return NULL;
    void *f = a.file;
    for (u32 i = 0; i < a.count && !e; i++)
        if (a.catalog[i].name == name && a.catalog[i].kind == 0 && !a.catalog[i].codec)
            e = a.catalog + i;
    if (!e || osos_file_seek(f, e->offset, 0) || !read_exact(f, &h, sizeof h) ||
        h.magic != OVERLAY_FILE_MAGIC || h.runtime_hash != rvx_trailer.hash ||
        (h.stored | h.memory) & 3 ||
        h.stored < sizeof(struct rvx_overlay) || h.stored > h.memory ||
        h.memory > OVERLAY_MAX_BYTES ||
        h.own > h.stored / 4 || h.runtime > h.stored / 4 - h.own ||
        e->size != sizeof h + h.stored + 2 * (h.own + h.runtime))
        goto failed;
    image = osos_import_alloc(h.memory);
    if (!image)
        goto failed;
    if (!read_exact(f, image, h.stored) ||
        !relocate(f, image, h.own, (uintptr_t)image, h.stored, h.memory) ||
        !relocate(f, image, h.runtime, (uintptr_t)&rvx_exports, h.stored, rvx_trailer.memory)) {
        osos_import_free(image);
        image = NULL;
        goto failed;
    }
    for (u32 i = h.stored; i < h.memory; i++)
        image[i] = 0;
    rvx_sync(image, image + h.stored);
    rvx_count_alloc(NULL, h.memory);
    *bytes = h.memory;
    *stored = h.stored;
failed:
    rvx_core_assets_close(&a);
    return image;
}

static void unload(void)
{
    if (!image)
        return;
    rvx_cost(RVX_COST_LIBRARY_GONE, NULL, loaded_name, image_bytes);
    rvx_count_free(NULL, image_bytes);
    osos_import_free(image);
    image = NULL;
    loaded_name = 0;
}

static const struct rvx_overlay *overlay(void)
{
    return image ? (const struct rvx_overlay *)image : NULL;
}

static int load(u32 name)
{
    u32 stored;
    image = rvx_trailer_module(name, &image_bytes, &stored);
    if (!image)
        return 0;
    const struct rvx_overlay *o = overlay();
    u32 at = (uintptr_t)o->screens - (uintptr_t)image;
    if (o->magic != RVX_OVERLAY_MAGIC || (at & 3) || at > stored ||
        o->count > (stored - at) / sizeof(struct screen)) {
        unload();
        return 0;
    }
    loaded_name = name;
    rvx_cost(RVX_COST_LIBRARY, NULL, name, image_bytes);
    return 1;
}

/* Whether a core frame, open or closing, shows a screen of the overlay. */
static int in_use(void)
{
    const struct frame *lists[] = {rvx_top, rvx_closing};
    for (unsigned l = 0; l < 2; l++)
        for (const struct frame *f = lists[l]; f; f = f->parent)
            if (!f->ctx.self &&
                (uintptr_t)rvx_page_of(f) - (uintptr_t)image < image_bytes)
                return 1;
    return 0;
}

const struct screen *rvx_overlay_screen(const char *id)
{
    u32 name = 2166136261u;
    for (const char *c = id; *c && *c != '.'; c++)
        name = (name ^ (uint8_t)*c) * 16777619u;
    if (!image || loaded_name != name) {
        if (image && in_use())
            return NULL;
        unload();
        if (!load(name))
            return NULL;
    }
    const struct rvx_overlay *o = overlay();
    for (u32 i = 0; i < o->count; i++)
        if (reprise_string_equal(o->screens[i].id, id))
            return o->screens + i;
    rvx_overlay_retire();
    return NULL;
}

void rvx_overlay_retire(void)
{
    if (image && !in_use())
        unload();
}
