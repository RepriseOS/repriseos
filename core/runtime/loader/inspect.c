/* SPDX-License-Identifier: GPL-3.0-only */

/* Finds the package files at boot and checks each one's header, manifest and
 * catalog. A package that passes gets one heap block for all the runtime keeps
 * of it. */

#include "runtime/loader/package.h"
#include "runtime/loader/manifest_lists.h"
#include "runtime/runtime.h"
#include "resident/string_equal.h"
#include "resident/settings/store.h"
#include "runtime/services/directory.h"
#include "osos.h"
#include "osos-2.0.5.h"

RVX_BOOT static int order(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

RVX_BOOT static void collect(Pkg **list, const char *folder, const char *name)
{
    unsigned len = 0, prefix = 0;
    /* A Mac leaves files that start with "._" beside the ones it copies. */
    if (!name || (name[0] == '.' && name[1] == '_'))
        return;
    while (folder[prefix])
        prefix++;
    while (name[len]) {
        if (name[len] == '/' || name[len] == '\\' || name[len] == ':' ||
            prefix + 1 + len + 1 >= sizeof(((struct osos_path *)0)->text))
            return;
        len++;
    }
    if (len <= 4 || name[len - 4] != '.' || (name[len - 3] | 32) != 'r' ||
        (name[len - 2] | 32) != 'v' || (name[len - 1] | 32) != 'x')
        return;
    Pkg *file = osos_import_alloc(sizeof *file + prefix + len + 2);
    if (!file)
        return;
    rvx_count_alloc(file, sizeof *file + prefix + len + 2);
    for (unsigned i = 0; i < prefix; i++)
        file->path[i] = folder[i];
    file->path[prefix] = '/';
    for (unsigned i = 0; i <= len; i++)
        file->path[prefix + 1 + i] = name[i];
    while (*list && order((*list)->path, file->path) < 0)
        list = &(*list)->next;
    file->id[0] = 0;
    file->next = *list;
    *list = file;
}

RVX_BOOT static void scan(Pkg **list, const char *folder)
{
    struct osos_directory_iterator dir;
    struct osos_native_path_string path;
    uint8_t is_directory;
    osos_path_string_init(&path);
    osos_directory_init(&dir, folder, 0);
    while (osos_directory_next(&dir, &path, &is_directory)) {
        if (!is_directory)
            collect(list, folder, osos_path_string_text(&path));
    }
    osos_directory_destroy(&dir);
    osos_path_string_destroy(&path);
}

RVX_BOOT static int read_exact(void *handle, void *buffer, uint32_t bytes)
{
    uint32_t got = 0;
    return !osos_file_read(handle, buffer, bytes, &got) && got == bytes;
}

/* What inspect reads and keep turns into the package's one block. */
struct draft {
    struct rvx_file_manifest *m;
    const struct rvx_site *sites;
    const struct module_record *records;
    const char *strings;
    const struct entry *catalog;
    u32 entries, lists; /* the bytes of its lists */
};

RVX_BOOT static int strings_valid(const struct draft *d, unsigned off, unsigned count)
{
    while (count--) {
        if (off >= d->m->strings || !d->strings[off])
            return 0;
        while (d->strings[off])
            off++;
        off++;
    }
    return 1;
}

/* Content folder names: a capital, then 1 to 15 lower-case letters or digits,
 * none of the runtime's own folders under /Reprise. */
RVX_BOOT static int content_valid(const struct draft *d, unsigned off, unsigned count)
{
    static const char *const own[] = {"Extensions", "Data", "Settings", "Firmware",
                                      "Crashes",    "Logs", "Cache"};
    while (count--) {
        const char *folder = d->strings + off;
        unsigned n = 0;
        if (*folder < 'A' || *folder > 'Z')
            return 0;
        for (const char *c = folder + 1; *c; c++, n++)
            if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9')))
                return 0;
        if (n < 1 || n > 15)
            return 0;
        for (unsigned i = 0; i < sizeof own / sizeof own[0]; i++)
            if (reprise_string_equal(folder, own[i]))
                return 0;
        off += n + 2;
    }
    return 1;
}

int rvx_package_lists(const Pkg *p, struct rvx_lists *out)
{
    const struct rvx_manifest *m = p->manifest;
    const struct rvx_lists_source source = {
        .flags = m->flags,
        .module_count = m->modules,
        .site_count = m->sites,
        .bytes = MAX_MANIFEST, /* inspect checked them */
        .sites = p->sites,
        .strings = p->strings,
    };
    return rvx_lists_read(&source, out);
}

/* RVX_RUNNING for a manifest with lists the runtime knows. */
RVX_BOOT static int inspect_lists(Pkg *p, struct draft *d)
{
    const struct rvx_lists_source source = {
        .flags = d->m->flags,
        .module_count = d->m->modules,
        .site_count = d->m->sites,
        .bytes = d->m->strings,
        .sites = d->sites,
        .strings = d->strings,
    };
    struct rvx_lists lists;
    int result = rvx_lists_read(&source, &lists);
    p->memory = lists.memory;
    p->background = (uint8_t)rvx_lists_can(&lists, RVX_CAPABILITY_BACKGROUND);
    d->lists = lists.bytes;
    return result == RVX_LISTS_OK        ? RVX_RUNNING
           : result == RVX_LISTS_TOO_NEW ? RVX_FAIL_TOO_NEW
                                         : RVX_FAIL_UNREADABLE;
}

/* RVX_RUNNING for a package the runtime can start, else why it cannot. */
RVX_BOOT static int inspect(Pkg *p, struct draft *d, void *f)
{
    struct rvx_header h;
    u32 bytes;
    if (!read_exact(f, &h, sizeof h) || h.magic != 0x30585652)
        return RVX_FAIL_UNREADABLE;
    if (h.format != 1 || h.firmware != RVX_FIRMWARE_ID ||
        (h.sdk_api >> 16) != RVX_API_MAJOR || h.sdk_api < RVX_API_LAYOUT)
        return RVX_FAIL_INCOMPATIBLE;
    if (h.manifest_bytes < sizeof(struct rvx_file_manifest) ||
        h.manifest_bytes > MAX_MANIFEST || !h.entries || h.entries > 4096 ||
        osos_file_size(f, &bytes))
        return RVX_FAIL_UNREADABLE;
    u32 cat = (h.manifest_bytes + 3) & ~3u,
        metadata = cat + h.entries * sizeof(struct entry);
    if (bytes < sizeof h + metadata)
        return RVX_FAIL_UNREADABLE;
    if (!rvx_boot_read(p, f, bytes, sizeof h, h.hash) || osos_file_seek(f, sizeof h, 0))
        return RVX_FAIL_UNREADABLE;
    p->bytes = bytes;
    p->hash = h.hash;
    struct rvx_file_manifest *m = d->m = osos_import_alloc(metadata);
    if (!m)
        return RVX_FAIL_NO_MEMORY;
    if (!read_exact(f, m, metadata) || m->magic != 0x464d5652 || m->version != 5)
        return RVX_FAIL_UNREADABLE;
    if ((m->minimum_api >> 16) != RVX_API_MAJOR)
        return RVX_FAIL_INCOMPATIBLE;
    if (m->minimum_api > RVX_API)
        return RVX_FAIL_TOO_NEW;
    /* Any category loads: Extensions lists one it does not know under
     * Other. A library has the flag and category 0. */
    if (!m->category == !(m->flags & RVX_MANIFEST_LIBRARY) || !m->modules ||
        m->modules > RVX_MODULES || m->modules > h.entries || m->sites > RVX_RAW_MAX ||
        m->content_count > 4 || m->library_count > 4 ||
        m->optional_count > m->library_count)
        return RVX_FAIL_UNREADABLE;
    d->sites = (const void *)(m + 1);
    d->records = (const void *)(d->sites + m->sites);
    d->strings = (const char *)(d->records + m->modules);
    unsigned table = d->strings - (const char *)m;
    if (table >= h.manifest_bytes || m->strings != h.manifest_bytes - table ||
        d->strings[m->strings - 1] || !strings_valid(d, m->text[0], 1) ||
        !strings_valid(d, m->content, m->content_count) ||
        !content_valid(d, m->content, m->content_count) ||
        !strings_valid(d, m->libraries, m->library_count) ||
        !strings_valid(d, m->text[6], 1))
        return RVX_FAIL_UNREADABLE;
    /* The crash screen shows the repository after its https://. */
    const char *repository = d->strings + m->text[6];
    for (const char *scheme = "https://"; *scheme; scheme++, repository++)
        if (*repository != *scheme)
            return RVX_FAIL_UNREADABLE;
    if (!*repository)
        return RVX_FAIL_UNREADABLE;
    const char *id = d->strings + m->text[0];
    if (*id < 'a' || *id > 'z')
        return RVX_FAIL_UNREADABLE;
    for (unsigned i = 0; id[i]; i++) {
        char c = id[i];
        if (i >= sizeof p->id - 1 ||
            !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
              c == '_')) {
            p->id[0] = 0;
            return RVX_FAIL_UNREADABLE;
        }
        p->id[i] = c;
    }
    p->owner = rvx_hash(p->id);
    for (unsigned i = 0; i < m->sites; i++) {
        const struct rvx_site *raw = d->sites + i;
        if (!strings_valid(d, raw->name, 1) || (raw->address & 3) || raw->argc > 4 ||
            (raw->kind != 0 && raw->kind != 1 && raw->kind != 4) ||
            (raw->kind == 4 && raw->argc))
            return RVX_FAIL_UNREADABLE;
        for (unsigned j = 0; j < i; j++)
            if (d->sites[j].address == raw->address)
                return RVX_FAIL_UNREADABLE;
    }
    if (!strings_valid(d, d->records[0].name, 1) ||
        !reprise_string_equal(d->strings + d->records[0].name, "main"))
        return RVX_FAIL_UNREADABLE;
    int lists = inspect_lists(p, d);
    if (lists != RVX_RUNNING)
        return lists;
    d->entries = h.entries;
    d->catalog = (void *)((uint8_t *)m + cat);
    for (unsigned i = 0; i < h.entries; i++) {
        const struct entry *e = d->catalog + i;
        /* Text pools (kind 3) are raw and never preloaded. */
        if (e->kind > 3 || e->reserved || e->codec > 1 || e->preload > 2 ||
            (e->kind == 3 && (e->codec || e->preload != 2)) ||
            e->offset < sizeof h + metadata || (e->offset & 3) || e->offset > bytes ||
            e->stored > bytes - e->offset || (!e->codec && e->stored != e->size) ||
            (i < m->modules) != (e->kind == 0))
            return RVX_FAIL_UNREADABLE;
        if (i < m->modules) {
            const struct module_record *r = d->records + i;
            if (e->codec || e->size < sizeof(struct module_header) ||
                e->size > 2 * MAX_IMAGE || !strings_valid(d, r->name, 1) ||
                rvx_hash(d->strings + r->name) != e->name ||
                (!i) != (r->trigger == 0) || r->trigger > 2 || r->preload > 2 ||
                r->reserved || (r->trigger == 1) != !!r->screens ||
                !strings_valid(d, r->first_screen, r->screens))
                return RVX_FAIL_UNREADABLE;
        }
    }
    return RVX_RUNNING;
}

RVX_BOOT static void copy(void *to, const void *from, u32 bytes)
{
    for (u32 i = 0; i < bytes; i++)
        ((uint8_t *)to)[i] = ((const uint8_t *)from)[i];
}

/* Copies `count` strings to *at in `to`, or only counts them for NULL; the offset
 * of the first. */
RVX_BOOT static u32 put(char *to, u32 *at, const char *from, u32 count)
{
    u32 start = *at;
    while (count--)
        do {
            if (to)
                to[*at] = *from;
            ++*at;
        } while (*from++);
    return start;
}

/* `text` as an earlier package has it, NULL when none does. Only the texts that
 * packages of one author share: version, author, licence, repository, note. */
RVX_BOOT static const char *shared(const Pkg *before, unsigned field, const char *text)
{
    for (const Pkg *p = rvx_packages; field >= 3 && p && p != before; p = p->next)
        if (reprise_string_equal(p->manifest->text[field], text))
            return p->manifest->text[field];
    return *text ? NULL : "";
}

/* The lists and the strings the runtime reads of `d`, for `p` with the records
 * already copied. The lists start them, as in the file. The description comes
 * last: trim gives it back. */
RVX_BOOT static u32 put_strings(Pkg *p, char *to, const struct draft *d)
{
    static const uint8_t fields[] = {1, 3, 4, 5, 6, 7, 2};
    const struct rvx_file_manifest *m = d->m;
    u32 at = d->lists;
    if (to)
        copy(to, d->strings, at);
    u32 content = put(to, &at, d->strings + m->content, m->content_count);
    u32 libraries = put(to, &at, d->strings + m->libraries, m->library_count);
    struct rvx_manifest *out = p->manifest;
    if (to) {
        out->content = (uint16_t)content;
        out->libraries = (uint16_t)libraries;
        out->text[0] = "";
    }
    for (u32 i = 0; i < m->modules; i++) {
        u32 first = put(to, &at, d->strings + d->records[i].first_screen,
                        d->records[i].screens);
        if (to)
            ((struct module_record *)p->records)[i].first_screen = (uint16_t)first;
    }
    for (u32 i = 0; i < sizeof fields; i++) {
        unsigned field = fields[i];
        const char *text = m->text[field] < m->strings ? d->strings + m->text[field] : "";
        const char *held = shared(p, field, text);
        if (!held) {
            u32 offset = put(to, &at, text, 1);
            held = to + offset;
        }
        if (to)
            out->text[field] = held;
    }
    return at;
}

/* The package of record *link, its draft and record in one block in its place;
 * 0 without memory. */
RVX_BOOT static int keep(Pkg **link, const struct draft *d)
{
    Pkg *old = *link;
    const struct rvx_file_manifest *m = d->m;
    u32 record = sizeof *old + 1;
    for (const char *c = old->path; *c; c++)
        record++;
    u32 modules = (record + 3) & ~3u;
    u32 manifest = modules + m->modules * sizeof(struct rvx_module);
    u32 sites = manifest + sizeof(struct rvx_manifest);
    u32 records = sites + m->sites * sizeof(struct rvx_site);
    u32 catalog = records + m->modules * sizeof(struct module_record);
    u32 strings = catalog + d->entries * sizeof(struct entry);
    u32 bytes = strings + put_strings(old, NULL, d);
    uint8_t *block = osos_import_alloc(bytes);
    if (!block)
        return 0;
    Pkg *p = (Pkg *)block;
    copy(p, old, record);
    p->modules = (struct rvx_module *)(block + modules);
    p->manifest = (struct rvx_manifest *)(block + manifest);
    p->sites = (const struct rvx_site *)(block + sites);
    p->records = (const struct module_record *)(block + records);
    p->catalog = (struct entry *)(block + catalog);
    p->strings = (const char *)(block + strings);
    p->entries = d->entries;
    copy(block + sites, d->sites, m->sites * sizeof(struct rvx_site));
    copy(block + records, d->records, m->modules * sizeof(struct module_record));
    copy(block + catalog, d->catalog, d->entries * sizeof(struct entry));
    struct rvx_manifest *out = p->manifest;
    out->minimum_api = m->minimum_api;
    out->category = m->category;
    out->flags = (uint8_t)m->flags;
    out->modules = (uint8_t)m->modules;
    out->sites = (uint8_t)m->sites;
    out->content_count = (uint8_t)m->content_count;
    out->library_count = (uint8_t)m->library_count;
    out->optional_count = (uint8_t)m->optional_count;
    *link = p; /* shared stops at it */
    put_strings(p, (char *)block + strings, d);
    p->live = p->peak = 0;
    rvx_count_alloc(p, bytes);
    rvx_boot_moved(old, p);
    osos_import_free(old);
    return 1;
}

/* Gives back the description at the end of a package's block when its text pool
 * has one and no extension was given it. */
RVX_BOOT static void trim(Pkg *p)
{
    const char *text = p->manifest->text[2];
    u32 bytes = text - (const char *)p, length = 1;
    while (text[length - 1])
        length++;
    /* Apple's heap splits a block only for a rest of 24 bytes and more. */
    if (!p->pool || p->described || length < 32)
        return;
    p->manifest->text[2] = "";
    osos_import_shrink(p, bytes);
    rvx_count_free(p, bytes + length);
    rvx_count_alloc(p, bytes);
}

RVX_BOOT void rvx_find_packages(void)
{
    rvx_boot_files_begin();
    scan(&rvx_packages, "/Reprise/Extensions");
    Pkg **rejected = &rvx_rejected;
    for (Pkg **link = &rvx_packages; *link;) {
        Pkg *p = *link;
        struct osos_path path;
        osos_path_init(&path, p->path);
        void *f;
        int failure = RVX_FAIL_UNREADABLE;
        struct draft draft = {0};
        if (!osos_file_open(&path, 1, &f)) {
            failure = inspect(p, &draft, f);
            osos_file_close(f);
        }
        for (Pkg *prior = rvx_packages; !failure && prior != p; prior = prior->next)
            if (reprise_string_equal(prior->id, p->id))
                failure = RVX_FAIL_DUPLICATE;
        if (!failure && !keep(link, &draft))
            failure = RVX_FAIL_NO_MEMORY;
        if (draft.m)
            osos_import_free(draft.m);
        if (!failure) {
            link = &(*link)->next;
            continue;
        }
        /* A rejected file keeps its record, without the manifest, to name
         * the file and why it was refused; the record counts to the core. */
        *link = p->next;
        u32 record = sizeof *p + 1;
        for (const char *c = p->path; *c; c++)
            record++;
        p->live = p->peak = 0;
        rvx_count_alloc(NULL, record);
        p->failure = (uint8_t)failure;
        p->state = 3;
        p->next = NULL;
        *rejected = p;
        rejected = &p->next;
    }
}

RVX_BOOT void rvx_trim_packages(void)
{
    for (Pkg *p = rvx_packages; p; p = p->next)
        trim(p);
}
