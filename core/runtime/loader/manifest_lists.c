/* SPDX-License-Identifier: GPL-3.0-only */
#include "manifest_lists.h"

enum {
    SITE_BYTES = 12, /* struct rvx_site: address, expected, kind, argc, name */
    SITE_EXPECTED = 4,
    SITE_KIND = 8,
    SITE_ARGC = 9,
    KIND_CALL = 0,
    KIND_WORD = 4,
};

struct reader {
    const uint8_t *next;
    uint32_t left;
};

static uint32_t word(const uint8_t *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

/* The next `bytes` bytes, NULL when fewer are left. */
static const uint8_t *take(struct reader *r, uint32_t bytes)
{
    const uint8_t *p = r->next;
    if (bytes > r->left)
        return 0;
    r->next += bytes;
    r->left -= bytes;
    return p;
}

/* The next `count` texts, NULL when one is empty or has no end. */
static const char *texts(struct reader *r, uint32_t count)
{
    const char *first = (const char *)r->next;
    while (count--) {
        const uint8_t *c = take(r, 1);
        if (!c || !*c)
            return 0;
        do {
            c = take(r, 1);
            if (!c)
                return 0;
        } while (*c);
    }
    return first;
}

static const char *counted(struct reader *r, uint8_t *count)
{
    const uint8_t *n = take(r, 1);
    if (!n || !*n || *n > RVX_LIST_TEXTS_MAX)
        return 0;
    *count = *n;
    return texts(r, *n);
}

/* Stack arguments follow four register arguments. The condition bit equals
 * the condition of the BL a call site expects. */
static int raw_valid(const uint8_t *site, uint32_t bits)
{
    uint32_t top = site[SITE_EXPECTED + 3], kind = site[SITE_KIND];
    if ((bits & RVX_RAW_STACK) && (site[SITE_ARGC] != 4 || kind == KIND_WORD))
        return 0;
    if (kind != KIND_CALL)
        return !(bits & RVX_RAW_CONDITIONAL);
    if (bits & RVX_RAW_CONDITIONAL)
        return (top & 15) == 11 && top < 0xe0;
    return top == 0xeb;
}

enum rvx_lists_result rvx_lists_read(const struct rvx_lists_source *source,
                                     struct rvx_lists *out)
{
    static const struct rvx_lists none;
    const uint32_t flags = source->flags;
    struct reader r = {(const uint8_t *)source->strings, source->bytes};
    const uint8_t *p;
    uint32_t any = 0;
    *out = none;
    if (flags & ~(uint32_t)RVX_FLAGS_KNOWN)
        return RVX_LISTS_TOO_NEW;
    if (flags & RVX_LIST_CAPABILITIES) {
        p = take(&r, 4);
        if (!p || !(out->capabilities = word(p)))
            return RVX_LISTS_UNREADABLE;
        if (out->capabilities >> RVX_CAPABILITY_COUNT)
            return RVX_LISTS_TOO_NEW;
    }
    if (flags & RVX_LIST_EVENTS) {
        for (uint32_t i = 0; i < source->module_count; i++) {
            p = take(&r, 4);
            if (!p)
                return RVX_LISTS_UNREADABLE;
            if (!i)
                out->events = p;
            any |= word(p);
        }
        if (!any || (any & 1u << RVX_EVENT_NONE))
            return RVX_LISTS_UNREADABLE;
        if (any >> RVX_EVENT_COUNT)
            return RVX_LISTS_TOO_NEW;
    }
    if (flags & RVX_LIST_MEMORY) {
        p = take(&r, 2);
        if (!p || !(out->memory = (uint32_t)(p[0] | p[1] << 8) << 10))
            return RVX_LISTS_UNREADABLE;
    }
    any = 0;
    if (flags & RVX_LIST_RAW_SITES) {
        out->raw = take(&r, source->site_count);
        if (!out->raw)
            return RVX_LISTS_UNREADABLE;
        for (uint32_t i = 0; i < source->site_count; i++)
            any |= out->raw[i];
        if (!any)
            return RVX_LISTS_UNREADABLE;
        if (any & ~(uint32_t)(RVX_RAW_STACK | RVX_RAW_CONDITIONAL))
            return RVX_LISTS_TOO_NEW;
    }
    for (uint32_t i = 0; i < source->site_count; i++)
        if (!raw_valid((const uint8_t *)source->sites + i * SITE_BYTES,
                       rvx_lists_raw(out, i)))
            return RVX_LISTS_UNREADABLE;
    if ((flags & RVX_LIST_OPEN_AT_START) && !(out->open_at_start = texts(&r, 1)))
        return RVX_LISTS_UNREADABLE;
    if ((flags & RVX_LIST_READS) && !(out->reads = counted(&r, &out->read_count)))
        return RVX_LISTS_UNREADABLE;
    if ((flags & RVX_LIST_WRITES) && !(out->writes = counted(&r, &out->write_count)))
        return RVX_LISTS_UNREADABLE;
    if ((flags & RVX_LIST_SITE_REQUEST) && !(out->site_request = texts(&r, 1)))
        return RVX_LISTS_UNREADABLE;
    /* A package that needs a capability shows it. */
    if ((source->site_count && !rvx_lists_can(out, RVX_CAPABILITY_RAW_SITES)) ||
        (out->writes && !rvx_lists_can(out, RVX_CAPABILITY_FILES_WRITE)) ||
        (out->open_at_start && !rvx_lists_can(out, RVX_CAPABILITY_INTERFACE)))
        return RVX_LISTS_UNREADABLE;
    return RVX_LISTS_OK;
}

uint32_t rvx_lists_events(const struct rvx_lists *lists, uint32_t module)
{
    return lists->events ? word(lists->events + module * 4) : 0;
}

const char *rvx_lists_text(const char *first, uint32_t count, uint32_t index)
{
    if (!first || index >= count)
        return 0;
    while (index--)
        while (*first++) {
        }
    return first;
}
