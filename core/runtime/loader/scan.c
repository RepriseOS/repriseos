/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/loader/package.h"
#include "runtime/loader/manifest_lists.h"
#include "resident/cfw.h"
#include "osos.h"
#include "runtime/services/directory.h"

static int order(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

static const char folder[] = "/Reprise/Extensions";

static void collect(Pkg **list, const char *name)
{
    enum { prefix = sizeof folder - 1 };

    unsigned len = 0;
    while (name && name[len]) {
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

void rvx_scan(Pkg **list)
{
    struct osos_directory_iterator dir;
    struct osos_native_path_string path;
    uint8_t is_directory;
    osos_path_string_init(&path);
    osos_directory_init(&dir, folder, 0);
    while (osos_directory_next(&dir, &path, &is_directory)) {
        if (!is_directory)
            collect(list, osos_path_string_text(&path));
    }
    osos_directory_destroy(&dir);
    osos_path_string_destroy(&path);
}

static int read_exact(void *handle, void *buffer, uint32_t bytes)
{
    uint32_t got = 0;
    return !osos_file_read(handle, buffer, bytes, &got) && got == bytes;
}

static int strings_valid(Pkg *p, unsigned off, unsigned count)
{
    while (count--) {
        if (off >= p->manifest->strings || !p->strings[off])
            return 0;
        while (p->strings[off])
            off++;
        off++;
    }
    return 1;
}

/* Content folder names: a capital, then 1 to 15 lower-case letters or digits,
 * none of the runtime's own folders under /Reprise. */
static int content_valid(Pkg *p, unsigned off, unsigned count)
{
    static const char *const own[] = {"Extensions", "Data",    "Settings",
                                      "Firmware",   "Crashes", "Logs"};
    while (count--) {
        const char *folder = p->strings + off;
        unsigned n = 0;
        if (*folder < 'A' || *folder > 'Z')
            return 0;
        for (const char *c = folder + 1; *c; c++, n++)
            if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9')))
                return 0;
        if (n < 1 || n > 15)
            return 0;
        for (unsigned i = 0; i < sizeof own / sizeof own[0]; i++)
            if (cfw_string_equal(folder, own[i]))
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
        .bytes = m->strings,
        .sites = p->sites,
        .strings = p->strings,
    };
    return rvx_lists_read(&source, out);
}

/* RVX_RUNNING for a package the runtime can start, else why it cannot. */
int rvx_inspect(Pkg *p, void *f)
{
    struct rvx_header h;
    u32 bytes;
    if (!read_exact(f, &h, sizeof h) || h.magic != 0x30585652)
        return RVX_FAIL_UNREADABLE;
    if (h.format != 1 || h.firmware != RVX_FIRMWARE_ID ||
        (h.sdk_api >> 16) != RVX_API_MAJOR || h.sdk_api < RVX_API_LAYOUT)
        return RVX_FAIL_INCOMPATIBLE;
    if (h.manifest_bytes < sizeof(struct rvx_manifest) ||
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
    struct rvx_manifest *m = p->manifest = osos_import_alloc(metadata);
    if (!m)
        return RVX_FAIL_NO_MEMORY;
    rvx_count_alloc(p, metadata);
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
    p->sites = (const void *)(m + 1);
    p->records = (const void *)(p->sites + m->sites);
    p->strings = (const char *)(p->records + m->modules);
    unsigned table = p->strings - (const char *)m;
    if (table >= h.manifest_bytes || m->strings != h.manifest_bytes - table ||
        p->strings[m->strings - 1] || !strings_valid(p, m->text[0], 1) ||
        !strings_valid(p, m->content, m->content_count) ||
        !content_valid(p, m->content, m->content_count) ||
        !strings_valid(p, m->libraries, m->library_count) ||
        !strings_valid(p, m->text[6], 1))
        return RVX_FAIL_UNREADABLE;
    /* The crash screen shows the repository after its https://. */
    const char *repository = p->strings + m->text[6];
    for (const char *scheme = "https://"; *scheme; scheme++, repository++)
        if (*repository != *scheme)
            return RVX_FAIL_UNREADABLE;
    if (!*repository)
        return RVX_FAIL_UNREADABLE;
    const char *id = p->strings + m->text[0];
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
        const struct rvx_site *raw = p->sites + i;
        if (!strings_valid(p, raw->name, 1) || (raw->address & 3) || raw->argc > 4 ||
            (raw->kind != 0 && raw->kind != 1 && raw->kind != 4) ||
            (raw->kind == 4 && raw->argc))
            return RVX_FAIL_UNREADABLE;
        for (unsigned j = 0; j < i; j++)
            if (p->sites[j].address == raw->address)
                return RVX_FAIL_UNREADABLE;
    }
    if (!strings_valid(p, p->records[0].name, 1) ||
        !cfw_string_equal(p->strings + p->records[0].name, "main"))
        return RVX_FAIL_UNREADABLE;
    struct rvx_lists lists;
    switch (rvx_package_lists(p, &lists)) {
    case RVX_LISTS_OK:
        p->memory = lists.memory;
        break;
    case RVX_LISTS_TOO_NEW:
        return RVX_FAIL_TOO_NEW;
    default:
        return RVX_FAIL_UNREADABLE;
    }
    p->entries = h.entries;
    p->catalog = (void *)((uint8_t *)m + cat);
    for (unsigned i = 0; i < h.entries; i++) {
        const struct entry *e = p->catalog + i;
        /* Text pools (kind 3) are raw and never preloaded. */
        if (e->kind > 3 || e->reserved || e->codec > 1 || e->preload > 2 ||
            (e->kind == 3 && (e->codec || e->preload != 2)) ||
            e->offset < sizeof h + metadata || (e->offset & 3) || e->offset > bytes ||
            e->stored > bytes - e->offset || (!e->codec && e->stored != e->size) ||
            (i < m->modules) != (e->kind == 0))
            return RVX_FAIL_UNREADABLE;
        if (i < m->modules) {
            const struct module_record *r = p->records + i;
            if (e->codec || e->size < sizeof(struct module_header) ||
                e->size > 2 * MAX_IMAGE || !strings_valid(p, r->name, 1) ||
                rvx_hash(p->strings + r->name) != e->name ||
                (!i) != (r->trigger == 0) || r->trigger > 2 || r->preload > 2 ||
                r->reserved || (r->trigger == 1) != !!r->screens ||
                !strings_valid(p, r->first_screen, r->screens))
                return RVX_FAIL_UNREADABLE;
        }
    }
    p->modules = osos_import_alloc(m->modules * sizeof *p->modules);
    if (!p->modules)
        return RVX_FAIL_NO_MEMORY;
    rvx_count_alloc(p, m->modules * sizeof *p->modules);
    return RVX_RUNNING;
}
