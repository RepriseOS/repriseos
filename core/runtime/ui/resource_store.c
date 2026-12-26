/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/ui/screen.h"
#include "runtime/services/text.h"
#include "osos.h"
#include "rv_api.h"

/* One of the package's 4,096 resource ids, which its strings and bitmaps
 * share; 0 when they run out. */
static u32 take_id(Pkg *p)
{
    static u32 next = 0x72580000;
    if (!rvx_bank || p->resource_count == 4096)
        return 0;
    if (!p->resource_base) {
        p->resource_base = next;
        next += 4096;
    }
    return p->resource_base + p->resource_count++;
}

/* The bank's override of `type` under `id`: its length and data words, NULL
 * for none. */
static u32 *override_of(u32 type, u32 id)
{
    u32 *entry;
    void *map = RV_FIELD(rvx_bank, ResourceBank_overrides, void *);
    return map && NATIVE_CALL(ResourceOverrides_Find)(map, type, id, &entry) ? entry
                                                                             : NULL;
}

/* Stores a copy of `data` under `id`; 0 when the heap has no room for it. */
static int store(u32 type, u32 id, const void *data, u32 bytes)
{
    osos_resource_set(rvx_bank, type, id, data, bytes);
    return override_of(type, id) != NULL;
}

/* Stores `id` the package took last, or gives the id back. */
static u32 store_taken(Pkg *p, u32 type, u32 id, const void *data, u32 bytes)
{
    if (store(type, id, data, bytes))
        return id;
    p->resource_count--;
    return 0;
}

static u32 string_bytes(const char *s)
{
    u32 bytes = 0;
    while (s[bytes])
        bytes++;
    return bytes + 1;
}

/* Only translated resources need a record. The package owns the record
 * and its block is freed with the rest of the package heap. */
struct rvx_resource_text {
    struct rvx_resource_text *next;
    uint16_t offset, text;
};

uint32_t rv_resource_text(rv_extension_handle self, rv_text_id id)
{
    Pkg *p = (Pkg *)self;
    const char *text = rvx_text(p, id);
    if (!p || !*text)
        return 0;
    struct rvx_resource_text *r = rvx_alloc(p, sizeof *r);
    if (!r)
        return 0;
    u32 bytes = string_bytes(text), resource = bytes <= 65535 ? take_id(p) : 0;
    if (resource)
        resource = store_taken(p, Resource_String, resource, text, bytes);
    if (!resource) {
        rvx_free(p, r);
        return 0;
    }
    r->offset = resource - p->resource_base;
    r->text = id;
    r->next = p->resource_texts;
    p->resource_texts = r;
    return resource;
}

void rvx_resources_relabel(Pkg *p)
{
    for (struct rvx_resource_text *r = p->resource_texts; r; r = r->next) {
        const char *s = rvx_text(p, r->text);
        store(Resource_String, p->resource_base + r->offset, s, string_bytes(s));
    }
}

static u32 bmap_bytes(const void *bmap)
{
    return BMap_payload + RV_FIELD(bmap, BMap_payload_bytes, u32);
}

uint32_t rv_resource_bmap(rv_extension_handle self, const void *bmap)
{
    Pkg *p = (Pkg *)self;
    if (!bmap || !rvx_bmap_whole(bmap))
        return 0;
    u32 id = take_id(p);
    return id ? store_taken(p, Resource_BMap, id, bmap, bmap_bytes(bmap)) : 0;
}

/* A BMap of the same size goes over the stored copy in place, so the views
 * that borrowed it draw the new pixels; another size replaces the copy. */
int rv_resource_bmap_update(rv_extension_handle self, uint32_t id, const void *bmap)
{
    Pkg *p = (Pkg *)self;
    if (!bmap || !rvx_bmap_whole(bmap) || !p->resource_base ||
        id - p->resource_base >= p->resource_count)
        return 0;
    u32 bytes = bmap_bytes(bmap), *entry = override_of(Resource_BMap, id);
    if (!entry || entry[ResourceOverride_length / 4] != bytes)
        return store(Resource_BMap, id, bmap, bytes);
    uint8_t *to = (uint8_t *)entry[ResourceOverride_data / 4];
    for (u32 i = 0; i < bytes; i++)
        to[i] = ((const uint8_t *)bmap)[i];
    return 1;
}
