/* SPDX-License-Identifier: GPL-3.0-only */
/* Host side of test_manifest_lists.py.
 *
 *   lists_host decode FILE...          prints what each compiled manifest holds
 *   lists_host fuzz ROUNDS FILE...     damages the manifests' lists
 *
 * Every area is an allocation of its exact size, so AddressSanitizer reports a
 * read past it. */
#include "manifest_lists.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { HEADER = 56, SITE = 12, MODULE = 8, MANIFEST_MAX = 1024 };

struct manifest {
    uint32_t bytes, flags, modules, sites, strings;
    uint8_t data[MANIFEST_MAX];
};

static uint32_t word(const uint8_t *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

static void load(const char *path, struct manifest *m)
{
    FILE *f = fopen(path, "rb");
    assert(f);
    m->bytes = (uint32_t)fread(m->data, 1, sizeof m->data, f);
    assert(feof(f) || fgetc(f) == EOF);
    fclose(f);
    assert(m->bytes > HEADER);
    m->flags = word(m->data + 12);
    m->modules = word(m->data + 16);
    m->sites = word(m->data + 20);
    m->strings = HEADER + m->sites * SITE + m->modules * MODULE;
    assert(m->strings + word(m->data + 24) == m->bytes);
}

static void *copy(const void *from, size_t bytes)
{
    void *to = malloc(bytes);
    assert(to);
    if (bytes)
        memcpy(to, from, bytes);
    return to;
}

static uint32_t text(const struct rvx_lists_source *s, const char *t)
{
    size_t length = strlen(t);
    assert(length);
    assert(t >= s->strings && t + length < s->strings + s->bytes);
    return (uint32_t)length;
}

/* Reads everything an accepted source offers. */
static uint32_t use(const struct rvx_lists_source *s, const struct rvx_lists *l)
{
    uint32_t sum = l->capabilities ^ l->memory;
    for (uint32_t i = 0; i < s->module_count; i++)
        sum += rvx_lists_events(l, i);
    for (uint32_t i = 0; i < s->site_count; i++)
        sum += rvx_lists_raw(l, i);
    for (uint32_t i = 0; i < l->read_count; i++)
        sum += text(s, rvx_lists_text(l->reads, l->read_count, i));
    for (uint32_t i = 0; i < l->write_count; i++)
        sum += text(s, rvx_lists_text(l->writes, l->write_count, i));
    assert(!rvx_lists_text(l->reads, l->read_count, l->read_count));
    assert(!rvx_lists_text(l->writes, l->write_count, l->write_count));
    if (l->open_at_start)
        sum += text(s, l->open_at_start);
    if (l->site_request)
        sum += text(s, l->site_request);
    return sum;
}

static void decode(const char *path)
{
    static const char *const results[] = {"ok", "too-new", "unreadable"};
    struct manifest m;
    struct rvx_lists l;
    load(path, &m);
    struct rvx_lists_source s = {
        m.flags,
        m.modules,
        m.sites,
        m.bytes - m.strings,
        copy(m.data + HEADER, m.sites * SITE),
        copy(m.data + m.strings, m.bytes - m.strings),
    };
    enum rvx_lists_result result = rvx_lists_read(&s, &l);
    printf("result=%s\n", results[result]);
    if (result == RVX_LISTS_OK) {
        use(&s, &l);
        printf("capabilities=%u\nmemory=%u\n", l.capabilities, l.memory);
        for (uint32_t i = 0; i < m.modules; i++)
            printf("events=%u\n", rvx_lists_events(&l, i));
        for (uint32_t i = 0; i < m.sites; i++)
            printf("raw=%u\n", rvx_lists_raw(&l, i));
        for (uint32_t i = 0; i < l.read_count; i++)
            printf("reads=%s\n", rvx_lists_text(l.reads, l.read_count, i));
        for (uint32_t i = 0; i < l.write_count; i++)
            printf("writes=%s\n", rvx_lists_text(l.writes, l.write_count, i));
        if (l.open_at_start)
            printf("open_at_start=%s\n", l.open_at_start);
        if (l.site_request)
            printf("site_request=%s\n", l.site_request);
    }
    printf("end\n");
    free((void *)s.sites);
    free((void *)s.strings);
}

static uint32_t state = 0x9e3779b9;

static uint32_t below(uint32_t limit)
{
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state % limit;
}

static enum rvx_lists_result attempt(uint32_t flags, uint32_t modules, uint32_t sites,
                                     const uint8_t *records, const uint8_t *strings,
                                     uint32_t bytes)
{
    struct rvx_lists l;
    struct rvx_lists_source s = {flags,
                                 modules,
                                 sites,
                                 bytes,
                                 copy(records, sites * SITE),
                                 copy(strings, bytes)};
    enum rvx_lists_result result = rvx_lists_read(&s, &l);
    if (flags & ~(uint32_t)RVX_FLAGS_KNOWN)
        assert(result == RVX_LISTS_TOO_NEW);
    if (result == RVX_LISTS_OK)
        use(&s, &l);
    free((void *)s.sites);
    free((void *)s.strings);
    return result;
}

static void fuzz(uint32_t rounds, char **paths, int count)
{
    uint32_t seen[3] = {0};
    struct manifest *corpus = malloc((size_t)count * sizeof *corpus);
    assert(corpus);
    for (int i = 0; i < count; i++) {
        const struct manifest *m = corpus + i;
        load(paths[i], corpus + i);
        /* Every shorter string area. */
        for (uint32_t n = 0; n <= m->bytes - m->strings; n++)
            seen[attempt(m->flags, m->modules, m->sites, m->data + HEADER,
                         m->data + m->strings, n)]++;
        for (unsigned bit = 0; bit < 32; bit++)
            seen[attempt(m->flags ^ 1u << bit, m->modules, m->sites, m->data + HEADER,
                         m->data + m->strings, m->bytes - m->strings)]++;
    }
    for (uint32_t round = 0; round < rounds; round++) {
        struct manifest m = corpus[below((uint32_t)count)];
        uint32_t bytes = m.bytes - m.strings, front = bytes < 96 ? bytes : 96;
        if (!below(4)) {
            for (uint32_t i = 0; i < bytes; i++)
                m.data[m.strings + i] = (uint8_t)(below(3) ? below(12) : below(256));
            bytes = below(bytes + 1);
        } else {
            for (uint32_t n = 1 + below(4); n; n--)
                m.data[m.strings + below(front)] ^= (uint8_t)(1 + below(255));
            if (!below(4))
                bytes = below(bytes + 1);
        }
        if (m.sites && !below(4))
            m.data[HEADER + below(m.sites * SITE)] = (uint8_t)below(256);
        if (!below(3))
            m.flags = below(1u << 11);
        if (!below(64))
            m.flags |= 1u << (11 + below(21));
        /* The counts inspect() lets through, within the records at hand. */
        uint32_t sites = below(8) ? m.sites : below(m.sites + 1);
        uint32_t modules = below(8) ? m.modules : 1 + below(15);
        seen[attempt(m.flags, modules, sites, m.data + HEADER, m.data + m.strings,
                     bytes)]++;
    }
    free(corpus);
    printf("fuzz ok=%u too-new=%u unreadable=%u\n", seen[0], seen[1], seen[2]);
    assert(seen[0] && seen[1] && seen[2]);
}

int main(int argc, char **argv)
{
    assert(argc > 2);
    if (!strcmp(argv[1], "fuzz")) {
        fuzz((uint32_t)atoi(argv[2]), argv + 3, argc - 3);
        return 0;
    }
    for (int i = 2; i < argc; i++)
        decode(argv[i]);
    return 0;
}
