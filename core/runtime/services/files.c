/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/ui/screen.h"
#include "resident/cfw.h"
#include "osos.h"
#include "files.h"
#include "rv_libc.h"
#include "directory.h"
#include "rv_debug.h"
#include "native/layout.h"
#include "runtime/runtime.h"

static int append(char *out, unsigned *used, const char *s)
{
    while (*s) {
        if (*used >= 257)
            return 0;
        out[(*used)++] = *s++;
    }
    out[*used] = 0;
    return 1;
}

static int build_path(Pkg *p, const char *name, int content, int folder,
                      struct osos_path *path)
{
    if (!name || (!*name && (!folder || content)))
        return 0;
    const char *part = name;
    for (const char *s = name; *name; s++) {
        if (*s == '\\' || *s == ':' || ((uint8_t)*s < 32 && *s))
            return 0;
        if (!*s || *s == '/') {
            unsigned n = s - part;
            /* A trailing "/" ends the name like its end does. */
            if (!*s && !n && part != name)
                break;
            if (!n || (part[0] == '.' && (n == 1 || (n == 2 && part[1] == '.'))))
                return 0;
            if (!*s)
                break;
            part = s + 1;
        }
    }
    if (content) {
        const char *s = p->strings + p->manifest->content;
        unsigned i;
        for (i = 0; i < p->manifest->content_count; i++) {
            /* FAT returns names in either case. */
            unsigned j = 0;
            while (s[j] && (s[j] | 32) == (name[j] | 32))
                j++;
            if (!s[j] && (!name[j] || name[j] == '/'))
                break;
            while (*s++) {
            }
        }
        if (i == p->manifest->content_count)
            return 0;
    }
    path->volume = 0;
    unsigned len = 0;
    return append(path->text, &len,
                  content ? "/Reprise/" : "/Reprise/Data/Extensions/") &&
           (content || (append(path->text, &len, p->id) &&
                        (!*name || append(path->text, &len, "/")))) &&
           append(path->text, &len, name);
}

static File *add_file(Pkg *p, void *handle, const uint8_t *memory, File **out)
{
    File *f = osos_import_alloc(sizeof *f);
    if (!f)
        return NULL;
    rvx_count_alloc(p, sizeof *f);
    f->handle = handle;
    f->memory = memory;
    u32 irq = cfw_rvx_lock();
    f->next = p->files;
    p->files = f;
    cfw_rvx_unlock(irq);
    return *out = f;
}

static int open_path(Pkg *p, const char *name, int mode, File **out)
{
    *out = NULL;
    struct osos_path path;
    osos_path_init(&path, name);
    if (mode == RV_FILE_WRITE) {
        char *last = NULL;
        for (char *s = path.text; *s; s++)
            if (*s == '/')
                last = s;
        if (last) {
            *last = 0;
            typedef int (*mkdir_fn)(const char *, u32);
            ((mkdir_fn)ADDR_Directory_CreateWithParents)(path.text, 0);
            *last = '/';
        }
    }
    void *handle;
    if (osos_file_open(&path, mode, &handle))
        return NOT_FOUND;
    File *f = add_file(p, handle, NULL, out);
    if (!f) {
        osos_file_close(handle);
        return NO_MEMORY;
    }
    f->writable = mode == RV_FILE_WRITE;
    return OK;
}

int rvx_file_open(Pkg *p, const char *name, int mode, File **out)
{
    struct osos_path path;
    if (!out || (mode != RV_FILE_READ && mode != RV_FILE_WRITE) ||
        !build_path(p, name, 0, 0, &path))
        return BAD_ARGUMENT;
    return open_path(p, path.text, mode, out);
}

int rvx_content_open(Pkg *p, const char *name, File **out)
{
    struct osos_path path;
    if (!out || !build_path(p, name, 1, 0, &path))
        return BAD_ARGUMENT;
    return open_path(p, path.text, RV_FILE_READ, out);
}

/* Creates the folders the manifest names under /Reprise/ that are missing. */
void rvx_content_create(Pkg *p)
{
    typedef int (*mkdir_fn)(const char *, u32);
    const char *name = p->strings + p->manifest->content;
    for (unsigned i = 0; i < p->manifest->content_count; i++) {
        struct osos_path path;
        if (build_path(p, name, 1, 0, &path))
            ((mkdir_fn)ADDR_Directory_CreateWithParents)(path.text, 0);
        while (*name++) {
        }
    }
}

int rvx_firmware_open(Pkg *p, File **out)
{
    return out ? open_path(p, "/Reprise/Firmware/reprise.bin", RV_FILE_READ, out)
               : BAD_ARGUMENT;
}

/* A path from the volume's root with "/" or "\" between its parts.
 * /Reprise/Data stays with the owners of its folders. A part that ends in a
 * dot or a space is refused, "." and ".." among them: what the file layer
 * makes of such a name is unverified. */
int rvx_volume_open(Pkg *p, const char *name, File **out)
{
    static const char data[] = "/reprise/data";
    struct osos_path path;
    unsigned n = 0, part = 0;
    if (!out || !name)
        return BAD_ARGUMENT;
    if (*name == '/' || *name == '\\')
        name++;
    path.text[n++] = '/';
    for (;; name++) {
        char c = *name == '\\' ? '/' : *name;
        if (!c || c == '/') {
            char last = path.text[n - 1];
            if (!part || last == '.' || last == ' ')
                return BAD_ARGUMENT;
            part = 0;
        } else if (c == ':' || (uint8_t)c < 32) {
            return BAD_ARGUMENT;
        } else {
            part++;
        }
        if (n >= sizeof path.text - 1 + !c)
            return BAD_ARGUMENT;
        path.text[n++] = c;
        if (!c)
            break;
    }
    /* FAT finds a name in either case. */
    for (n = 0; data[n] && (path.text[n] | 32) == data[n]; n++) {
    }
    if (!data[n] && (!path.text[n] || path.text[n] == '/'))
        return BAD_ARGUMENT;
    return open_path(p, path.text, RV_FILE_READ, out);
}

int rvx_file_read(Pkg *p, File *f, void *out, u32 bytes, u32 *got)
{
    if (!got)
        return BAD_ARGUMENT;
    *got = 0;
    if (!f || !rvx_has_file(p, f) || (!out && bytes))
        return BAD_ARGUMENT;
    if (f->busy)
        return CONFLICT;
    if (f->bounded && bytes > f->size - f->pos)
        bytes = f->size - f->pos;
    int result = 0;
    if (f->memory) {
        memcpy(out, f->memory + f->base + f->pos, bytes);
        *got = bytes;
    } else if (bytes)
        result = osos_file_read(f->handle, out, bytes, got);
    if (result && result != -39)
        return NOT_FOUND;
    f->pos += *got;
    return OK;
}

int rvx_file_write(Pkg *p, File *f, const void *data, u32 bytes)
{
    u32 n;
    if (!f || !rvx_has_file(p, f) || !f->writable || (!data && bytes))
        return BAD_ARGUMENT;
    if (f->busy)
        return CONFLICT;
    return !osos_file_write(f->handle, data, bytes, &n) && n == bytes ? OK : NOT_FOUND;
}

int rvx_file_size(Pkg *p, File *f, u32 *bytes)
{
    if (!f || !bytes || !rvx_has_file(p, f))
        return BAD_ARGUMENT;
    if (f->busy)
        return CONFLICT;
    if (f->bounded) {
        *bytes = f->size;
        return OK;
    }
    return osos_file_size(f->handle, bytes) ? NOT_FOUND : OK;
}

int rvx_file_seek(Pkg *p, File *f, u32 offset)
{
    if (!f || !rvx_has_file(p, f) || (f->bounded && offset > f->size))
        return BAD_ARGUMENT;
    if (f->busy)
        return CONFLICT;
    if (!f->memory && osos_file_seek(f->handle, (uint64_t)f->base + offset, 0))
        return NOT_FOUND;
    f->pos = offset;
    return OK;
}

void rvx_file_close(Pkg *p, File *f)
{
    if (!f || !rvx_has_file(p, f))
        return;
    if (f->busy)
        rvx_drop_reads(p, f, NULL);
    u32 irq = cfw_rvx_lock();
    File **it = &p->files;
    while (*it && *it != f)
        it = &(*it)->next;
    int found = *it != NULL;
    if (found)
        *it = f->next;
    cfw_rvx_unlock(irq);
    if (!found)
        return;
    if (f->memory)
        rvx_boot_release();
    else
        osos_file_close(f->handle);
    rvx_count_free(p, sizeof *f);
    osos_import_free(f);
}

int rvx_file_delete(Pkg *p, const char *name)
{
    struct osos_path path;
    if (!build_path(p, name, 0, 0, &path))
        return BAD_ARGUMENT;
    return osos_file_delete(&path) ? NOT_FOUND : OK;
}

static int list(Pkg *p, const char *name, int content, ListFn each, void *arg)
{
    struct osos_path path;
    if (!each || !build_path(p, name, content, 1, &path))
        return BAD_ARGUMENT;
    struct osos_directory_iterator dir;
    struct osos_native_path_string entry;
    uint8_t is_dir;
    osos_path_string_init(&entry);
    osos_directory_init(&dir, path.text, 0);
    while (osos_directory_next(&dir, &entry, &is_dir))
        each(osos_path_string_text(&entry), is_dir, arg);
    osos_directory_destroy(&dir);
    osos_path_string_destroy(&entry);
    return OK;
}

int rvx_folder_list(Pkg *p, const char *name, ListFn each, void *arg)
{
    return list(p, name, 0, each, arg);
}

int rvx_content_list(Pkg *p, const char *name, ListFn each, void *arg)
{
    return list(p, name, 1, each, arg);
}

static int decode(const uint8_t *src, u32 stored, uint8_t *out, u32 size)
{
    rvx_trace(RV_TRACE_KIND_DECODE_BEGIN, size);
    int ok = rvx_decode(src, stored, out, size);
    rvx_trace(RV_TRACE_KIND_DECODE_END, ok);
    return ok;
}

static const struct entry *asset(Pkg *p, const char *name)
{
    if (name) {
        u32 hash = rvx_hash(name);
        for (u32 i = p->manifest->modules; i < p->entries; i++)
            if (p->catalog[i].name == hash && p->catalog[i].kind != 3)
                return p->catalog + i;
    }
    return NULL;
}

static int open_entry(Pkg *p, const struct entry *e, const uint8_t *memory, File **out)
{
    if (memory) {
        *out = NULL;
        if (!add_file(p, NULL, memory, out)) {
            rvx_boot_release();
            return NO_MEMORY;
        }
    } else {
        int status = open_path(p, p->path, RV_FILE_READ, out);
        if (status != OK)
            return status;
    }
    File *f = *out;
    f->bounded = 1;
    f->base = e->offset;
    f->size = e->stored;
    if (rvx_file_seek(p, f, 0) == OK)
        return OK;
    rvx_file_close(p, f);
    *out = NULL;
    return NOT_FOUND;
}

int rvx_open_held(Pkg *p, const struct entry *e, File **out)
{
    const uint8_t *memory = rvx_boot_take(p, e);
    return memory ? open_entry(p, e, memory, out) : NOT_FOUND;
}

int rvx_open_stored(Pkg *p, const struct entry *e, File **out)
{
    return open_entry(p, e, NULL, out);
}

int rvx_open_entry(Pkg *p, const struct entry *e, File **out)
{
    return open_entry(p, e, rvx_boot_take(p, e), out);
}

int rvx_read_exact(Pkg *p, File *f, void *out, u32 n)
{
    u32 got = 0;
    return rvx_file_read(p, f, out, n, &got) == OK && got == n;
}

static int read_asset(Pkg *p, const struct entry *e, void *out)
{
    File *f;
    if (rvx_open_entry(p, e, &f) != OK)
        return 0;
    int ok = rvx_read_exact(p, f, out, e->stored);
    rvx_file_close(p, f);
    return ok;
}

int rvx_asset_open(Pkg *p, const char *name, File **out)
{
    const struct entry *e = asset(p, name);
    if (!out)
        return BAD_ARGUMENT;
    *out = NULL;
    if (!e)
        return NOT_FOUND;
    if (e->codec || e->preload != 2)
        return BAD_ARGUMENT;
    /* The extension keeps the file past the boot. */
    return rvx_open_stored(p, e, out);
}

static struct bitmap_cache *volatile bitmaps;

/* The USB task can be decoding while the UI reclaims the cache. Only the
 * pointer and reader count need protection. Free outside the IRQ mask. */
static void release_cache(struct bitmap_cache *cache)
{
    if (!cache)
        return;
    u32 irq = cfw_rvx_lock();
    int last = --cache->readers == 0;
    cfw_rvx_unlock(irq);
    if (last)
        rvx_free(NULL, cache);
}

int rvx_trim_bitmaps(u32 request)
{
    if (!bitmaps || bitmap_room(rv_heap_free_bytes(), request))
        return 0;
    u32 irq = cfw_rvx_lock();
    struct bitmap_cache *cache = bitmaps;
    bitmaps = NULL;
    cfw_rvx_unlock(irq);
    if (!cache)
        return 0;
    release_cache(cache);
    return 1;
}

static const struct stored_bitmap *lookup_bitmap(Pkg *p, u32 hash,
                                                 struct bitmap_cache **held)
{
    u32 irq = cfw_rvx_lock();
    *held = bitmaps;
    if (*held)
        (*held)->readers++;
    cfw_rvx_unlock(irq);
    if (!*held)
        return NULL;
    const struct stored_bitmap *b = bitmap_find(*held, p, hash);
    if (!b) {
        release_cache(*held);
        *held = NULL;
    }
    return b;
}

static const uint8_t *stored_bytes(Pkg *p, const struct entry *e,
                                   struct bitmap_cache **held)
{
    if (!bitmap_cost(e))
        return p->preloaded ? p->preloaded[e - p->catalog] : NULL;
    const struct stored_bitmap *b = lookup_bitmap(p, e->name, held);
    if (!b || b->entry.offset != e->offset || b->entry.stored != e->stored)
        return NULL;
    return b->data;
}

int rvx_asset_read(Pkg *p, const char *name, u32 offset, void *out, u32 n, u32 *got)
{
    const struct entry *e = asset(p, name);
    if (!got)
        return BAD_ARGUMENT;
    *got = 0;
    if (!e)
        return NOT_FOUND;
    if (e->codec || (n && !out))
        return BAD_ARGUMENT;
    if (offset >= e->size)
        return OK;
    struct bitmap_cache *held = NULL;
    const uint8_t *cached = stored_bytes(p, e, &held);
    if (cached) {
        if (n > e->size - offset)
            n = e->size - offset;
        memcpy(out, cached + offset, n);
        *got = n;
        release_cache(held);
        return OK;
    }
    release_cache(held);
    File *f;
    int status = rvx_open_entry(p, e, &f);
    if (status != OK)
        return status;
    if ((status = rvx_file_seek(p, f, offset)) == OK)
        status = rvx_file_read(p, f, out, n, got);
    rvx_file_close(p, f);
    return status;
}

static void *load_asset(Pkg *p, const char *name, u32 *bytes)
{
    const struct entry *e = asset(p, name);
    if (bytes)
        *bytes = 0;
    if (!e || e->size > 16 * 1024 * 1024)
        return NULL;
    uint8_t *out = rvx_alloc(p, e->size ? e->size : 1);
    if (!out)
        return NULL;
    struct bitmap_cache *held = NULL;
    const uint8_t *cached = stored_bytes(p, e, &held);
    int ok = 1;
    if (!e->codec) {
        if (cached)
            memcpy(out, cached, e->size);
        else
            ok = read_asset(p, e, out);
    } else if (cached) {
        ok = decode(cached, e->stored, out, e->size);
    } else {
        u32 stored = e->stored ? e->stored : 1;
        uint8_t *src = osos_import_alloc(stored);
        if (src)
            rvx_count_alloc(p, stored);
        ok = src && read_asset(p, e, src) && decode(src, e->stored, out, e->size);
        if (src) {
            rvx_count_free(p, stored);
            osos_import_free(src);
        }
    }
    release_cache(held);
    if (!ok) {
        rvx_free(p, out);
        return NULL;
    }
    if (bytes)
        *bytes = e->size;
    return out;
}

void *rvx_asset_load(Pkg *p, const char *name, u32 *bytes)
{
    rvx_trace(RV_TRACE_KIND_ASSET_BEGIN, p->owner);
    void *out = load_asset(p, name, bytes);
    rvx_trace(RV_TRACE_KIND_ASSET_END, p->owner);
    return out;
}

/* An asset that cannot be kept in memory stays on disk and is read when used. */
void rvx_preload_assets(Pkg *p)
{
    for (u32 i = p->manifest->modules; i < p->entries; i++) {
        if (p->catalog[i].preload != 0)
            continue;
        if (!p->preloaded)
            p->preloaded = rvx_alloc(p, p->entries * sizeof(void *));
        if (!p->preloaded)
            return;
        const struct entry *e = p->catalog + i;
        uint8_t *data = rvx_alloc(p, e->stored);
        File *f;
        if (!data)
            continue;
        u32 got = 0;
        int status = rvx_open_entry(p, e, &f);
        if (status == OK) {
            status = rvx_file_read(p, f, data, e->stored, &got);
            rvx_file_close(p, f);
        }
        if (status == OK && got == e->stored)
            p->preloaded[i] = data;
        else
            rvx_free(p, data);
    }
}

struct stream {
    uint8_t codec;
    u32 stored, size;
};

struct provider {
    int (*replacement)(u32, u32, struct stream *);
    int (*read)(u32, u32, void *, u32);
    int (*adjust)(u32, u32, void *, u32);
};

static Pkg *provider_owner;
static const struct provider *provider;

int rvx_provider(Pkg *p, const void *new_provider)
{
    if (provider_owner && provider_owner != p)
        return ALREADY_BOUND;
    provider = new_provider;
    provider_owner = provider ? p : NULL;
    rvx_theme_changed();
    return OK;
}

/* The runtime's own bitmaps, core/runtime/assets/<name>.png as menu masks,
 * lz-compressed behind a header and an entry table after the runtime image
 * in /Reprise/Firmware/reprise.bin, entry offsets relative to the trailer,
 * then its text pools raw (text.c). A theme's provider sees the bitmaps as
 * the assets of the owner "reprise". */
#define CORE_ASSETS_MAGIC 0x41435652u /* RVCA */
#define CORE_ASSET_MAX_BYTES (64u << 10)

struct core_assets_header {
    u32 magic, count, bytes, reserved;
};

extern const unsigned char __payload_limit[], __payload_start[];

static int file_read_exact(void *f, void *out, u32 n)
{
    u32 got;
    return !osos_file_read(f, out, n, &got) && got == n;
}

int rvx_core_assets_open(struct core_assets *a)
{
    struct osos_path path;
    *a = (struct core_assets){0};
    osos_path_init(&path, "/Reprise/Firmware/reprise.bin");
    if (osos_file_open(&path, 1, &a->file)) {
        a->file = NULL;
        return 0;
    }
    u32 runtime = CFW_PAYLOAD_FILE_OFFSET + (u32)(__payload_limit - __payload_start);
    u32 base = (runtime + rvx_trailer.stored + rvx_trailer.relocations * 2 + 3) & ~3u;
    struct core_assets_header h;
    u32 size;
    if (osos_file_size(a->file, &size) || size < base || osos_file_seek(a->file, base, 0) ||
        !file_read_exact(a->file, &h, sizeof h) || h.magic != CORE_ASSETS_MAGIC ||
        h.bytes < sizeof h || h.bytes > size - base || !h.count ||
        h.count > (h.bytes - sizeof h) / sizeof *a->catalog ||
        !(a->catalog = osos_import_alloc(h.count * sizeof *a->catalog)) ||
        !file_read_exact(a->file, a->catalog, h.count * sizeof *a->catalog)) {
        rvx_core_assets_close(a);
        return 0;
    }
    for (u32 i = 0; i < h.count; i++) {
        const struct entry *e = a->catalog + i;
        if (e->offset <= h.bytes && e->stored <= h.bytes - e->offset &&
            (e->codec || e->stored == e->size)) {
            a->catalog[a->count] = *e;
            a->catalog[a->count++].offset += base;
        }
    }
    return 1;
}

void rvx_core_assets_close(struct core_assets *a)
{
    if (a->catalog)
        osos_import_free(a->catalog);
    if (a->file)
        osos_file_close(a->file);
    *a = (struct core_assets){0};
}

/* Size first so a default install only pays for its own icons. The second
 * pass reads them while the boot disk is already awake. */
static u32 collect_bitmaps(struct bitmap_cache *cache, u32 limit, void *file,
                           const struct entry *core, u32 count)
{
    u32 used = 0;
    Pkg *p = NULL;
    do {
        const struct entry *catalog = p ? p->catalog : core;
        u32 end = p ? p->entries : count;
        for (u32 i = p ? p->manifest->modules : 0; i < end; i++) {
            const struct entry *e = catalog + i;
            u32 cost = bitmap_cost(e);
            if (!cost || cost > limit - used)
                continue;
            if (cache) {
                struct stored_bitmap *b = (void *)(cache->data + used);
                int ok = p ? read_asset(p, e, b->data)
                           : !osos_file_seek(file, e->offset, 0) &&
                                 file_read_exact(file, b->data, e->stored);
                if (!ok)
                    continue;
                b->pkg = p;
                b->entry = *e;
            }
            used += cost;
        }
        p = p ? p->next : rvx_packages;
        while (p && p->state != 2)
            p = p->next;
    } while (p);
    return used;
}

void rvx_cache_bitmaps(void)
{
    struct core_assets a;
    rvx_core_assets_open(&a);
    u32 bytes = collect_bitmaps(NULL, BITMAP_BUDGET, a.file, a.catalog, a.count);
    /* Include the cache header, allocation headers and alignment. The boot
     * frees its block right after this. */
    if (bytes &&
        bitmap_room(rv_heap_free_bytes() + rvx_boot_files_bytes(), bytes + 32)) {
        struct bitmap_cache *cache = rvx_alloc(NULL, sizeof *cache + bytes);
        if (cache) {
            cache->readers = 1;
            cache->used = collect_bitmaps(cache, bytes, a.file, a.catalog, a.count);
            if (cache->used)
                bitmaps = cache;
            else
                rvx_free(NULL, cache);
        }
    }
    rvx_core_assets_close(&a);
}

static void *core_bitmap_load(const char *name, u32 *n)
{
    struct core_assets a = {0};
    u32 hash = rvx_hash(name);
    struct bitmap_cache *held;
    const struct stored_bitmap *b = lookup_bitmap(NULL, hash, &held);
    const struct entry *e = b ? &b->entry : NULL;
    void *out = NULL;
    uint8_t *temp = NULL;
    if (!e && rvx_core_assets_open(&a))
        for (u32 i = 0; i < a.count && !e; i++)
            if (a.catalog[i].name == hash)
                e = a.catalog + i;
    if (!e || e->kind != 2 || e->codec > 1 || e->size < 28 ||
        e->size > CORE_ASSET_MAX_BYTES || !e->stored ||
        (!e->codec && e->stored != e->size))
        goto done;
    if (!b && (osos_file_seek(a.file, e->offset, 0) ||
               !(temp = osos_import_alloc(e->stored)) ||
               !file_read_exact(a.file, temp, e->stored)))
        goto done;
    const uint8_t *src = b ? b->data : temp;
    if ((out = rvx_alloc(NULL, e->size)) != NULL) {
        if (!e->codec) {
            memcpy(out, src, e->size);
        } else if (!decode(src, e->stored, out, e->size)) {
            rvx_free(NULL, out);
            out = NULL;
        }
    }
    if (out)
        *n = e->size;
done:
    if (temp)
        osos_import_free(temp);
    rvx_core_assets_close(&a);
    release_cache(held);
    return out;
}

void *rvx_bitmap_load(Pkg *p, const char *name, u32 *n)
{
    if (!name)
        return NULL;
    u32 owner = rvx_hash(p ? p->id : "reprise"), id = rvx_hash(name);
    void *bitmap = NULL;
    if (provider && provider->replacement && provider->read) {
        struct stream s;
        if (provider->replacement(owner, id, &s) && s.size >= 28 &&
            s.size <= 16 * 1024 * 1024 && s.stored && s.stored <= 16 * 1024 * 1024 &&
            s.codec <= 1 && (s.codec || s.stored == s.size)) {
            uint8_t *raw = rvx_alloc(p, s.stored);
            if (raw && provider->read(owner, id, raw, s.stored)) {
                if (!s.codec) {
                    bitmap = raw;
                    raw = NULL;
                } else {
                    bitmap = rvx_alloc(p, s.size);
                    if (bitmap && !decode(raw, s.stored, bitmap, s.size)) {
                        rvx_free(p, bitmap);
                        bitmap = NULL;
                    }
                }
                if (bitmap)
                    *n = s.size;
            }
            if (raw)
                rvx_free(p, raw);
        }
    }
    if (!bitmap)
        bitmap = p ? rvx_asset_load(p, name, n) : core_bitmap_load(name, n);
    if (bitmap && provider && provider->adjust)
        provider->adjust(owner, id, bitmap, *n);
    return bitmap;
}

void rvx_forget_provider(Pkg *p, const void *start, u32 bytes)
{
    if (p == provider_owner && (uintptr_t)provider - (uintptr_t)start < bytes) {
        provider = NULL;
        provider_owner = NULL;
        rvx_theme_changed();
    }
}
