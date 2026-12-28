/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/ui/screen.h"
#include "resident/cfw.h"
#include "osos.h"
#include "resident/patch.h"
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

/* The folders whose names an extension gives. Its id follows all but the
 * content folders. */
enum root { ROOT_DATA, ROOT_CONTENT, ROOT_CACHE };
static const char *const roots[] = {
    [ROOT_DATA] = "/Reprise/Data/Extensions/",
    [ROOT_CONTENT] = "/Reprise/",
    [ROOT_CACHE] = "/Reprise/Cache/Extensions/",
};

static int build_path(Pkg *p, const char *name, enum root root, int folder,
                      struct osos_path *path)
{
    if (!name || (!*name && (!folder || root == ROOT_CONTENT)))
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
    if (root == ROOT_CONTENT) {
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
    return append(path->text, &len, roots[root]) &&
           (root == ROOT_CONTENT || (append(path->text, &len, p->id) &&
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
    if (mode == 2) {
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
    f->writable = mode == 2;
    return OK;
}

static int open_in(Pkg *p, enum root root, const char *name, int mode, File **out)
{
    struct osos_path path;
    if (!out || (mode != 1 && mode != 2) || !build_path(p, name, root, 0, &path))
        return BAD_ARGUMENT;
    return open_path(p, path.text, mode, out);
}

int rvx_file_open(Pkg *p, const char *name, int mode, File **out)
{
    return open_in(p, ROOT_DATA, name, mode, out);
}

int rvx_cache_file_open(Pkg *p, const char *name, int mode, File **out)
{
    return open_in(p, ROOT_CACHE, name, mode, out);
}

int rvx_content_open(Pkg *p, const char *name, File **out)
{
    return open_in(p, ROOT_CONTENT, name, 1, out);
}

/* Creates the folders the manifest names under /Reprise/ that are missing. */
RVX_BOOT void rvx_content_create(Pkg *p)
{
    typedef int (*mkdir_fn)(const char *, u32);
    const char *name = p->strings + p->manifest->content;
    for (unsigned i = 0; i < p->manifest->content_count; i++) {
        struct osos_path path;
        if (build_path(p, name, ROOT_CONTENT, 0, &path))
            ((mkdir_fn)ADDR_Directory_CreateWithParents)(path.text, 0);
        while (*name++) {
        }
    }
}

int rvx_firmware_open(Pkg *p, File **out)
{
    return out ? open_path(p, "/Reprise/Firmware/reprise.bin", 1, out) : BAD_ARGUMENT;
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
    return open_path(p, path.text, 1, out);
}

int rvx_file_ready(File *f)
{
    if (!f->unopened)
        return f->handle != NULL;
    struct osos_path path;
    osos_path_init(&path, f->unopened);
    void *handle;
    if (osos_file_open(&path, 1, &handle))
        return 0;
    if (osos_file_seek(handle, (uint64_t)f->base + f->pos, 0)) {
        osos_file_close(handle);
        return 0;
    }
    f->handle = handle;
    f->unopened = NULL;
    return 1;
}

void rvx_file_lose(File *f)
{
    if (f->handle)
        osos_file_close(f->handle);
    f->handle = NULL;
}

/* Takes `f` for one call. Another task gets CONFLICT meanwhile. */
static int claim(const Pkg *p, File *f)
{
    int result = BAD_ARGUMENT;
    u32 irq = cfw_rvx_lock();
    for (const File *it = p->files; f && it; it = it->next)
        if (it == f)
            result = f->busy ? CONFLICT : OK;
    if (result == OK)
        f->busy = FILE_CALL;
    cfw_rvx_unlock(irq);
    return result;
}

/* The lock keeps the file's other fields written before `busy`. */
static void release(File *f, int busy)
{
    u32 irq = cfw_rvx_lock();
    f->busy = busy;
    cfw_rvx_unlock(irq);
}

/* A computer takes the disk. Apple waits without a limit for every open file. */
void rvx_files_detach(Pkg *p)
{
    for (;;) {
        File *f;
        int waiting = 0;
        u32 irq = cfw_rvx_lock();
        for (f = p->files; f; f = f->next) {
            /* The call of another task may be about to open the file. */
            if (!f->memory && f->busy == FILE_CALL)
                waiting = 1;
            else if (!f->memory && f->handle)
                break;
        }
        int before = f ? f->busy : FILE_IDLE;
        if (f)
            f->busy = FILE_CALL;
        cfw_rvx_unlock(irq);
        if (f) {
            rvx_file_lose(f);
            release(f, before);
        } else if (waiting) {
            NATIVE_CALL(Scheduler_YieldOrDelay)(1);
        } else {
            return;
        }
    }
}

int rvx_file_read(Pkg *p, File *f, void *out, u32 bytes, u32 *got)
{
    if (!got)
        return BAD_ARGUMENT;
    *got = 0;
    if (!out && bytes)
        return BAD_ARGUMENT;
    int result = claim(p, f);
    if (result != OK)
        return result;
    if (f->bounded && bytes > f->size - f->pos)
        bytes = f->size - f->pos;
    if (f->memory) {
        memcpy(out, f->memory + f->base + f->pos, bytes);
        *got = bytes;
    } else if (bytes) {
        int error = rvx_file_ready(f) ? osos_file_read(f->handle, out, bytes, got) : -1;
        if (error && error != -39)
            result = NOT_FOUND;
    }
    if (result == OK)
        f->pos += *got;
    release(f, FILE_IDLE);
    return result;
}

int rvx_file_write(Pkg *p, File *f, const void *data, u32 bytes)
{
    u32 n;
    if (!data && bytes)
        return BAD_ARGUMENT;
    int result = claim(p, f);
    if (result != OK)
        return result;
    if (!f->writable)
        result = BAD_ARGUMENT;
    else if (!f->handle || osos_file_write(f->handle, data, bytes, &n) || n != bytes)
        result = NOT_FOUND;
    release(f, FILE_IDLE);
    return result;
}

int rvx_file_size(Pkg *p, File *f, u32 *bytes)
{
    if (!bytes)
        return BAD_ARGUMENT;
    int result = claim(p, f);
    if (result != OK)
        return result;
    if (f->bounded)
        *bytes = f->size;
    else if (!f->handle || osos_file_size(f->handle, bytes))
        result = NOT_FOUND;
    release(f, FILE_IDLE);
    return result;
}

int rvx_file_seek(Pkg *p, File *f, u32 offset)
{
    int result = claim(p, f);
    if (result != OK)
        return result;
    if (f->bounded && offset > f->size)
        result = BAD_ARGUMENT;
    else if (f->handle ? osos_file_seek(f->handle, (uint64_t)f->base + offset, 0)
                       : !f->memory && !f->unopened)
        result = NOT_FOUND;
    else
        f->pos = offset;
    release(f, FILE_IDLE);
    return result;
}

void rvx_file_close(Pkg *p, File *f)
{
    int result;
    while ((result = claim(p, f)) == CONFLICT) {
        if (f->busy == FILE_READING)
            rvx_drop_reads(p, f, NULL);
        else
            NATIVE_CALL(Scheduler_YieldOrDelay)(1);
    }
    if (result != OK)
        return;
    u32 irq = cfw_rvx_lock();
    File **it = &p->files;
    while (*it != f)
        it = &(*it)->next;
    *it = f->next;
    cfw_rvx_unlock(irq);
    if (f->cache)
        rvx_cache_release(f->cache);
    else if (f->memory)
        rvx_boot_release();
    else if (f->handle)
        osos_file_close(f->handle);
    rvx_count_free(p, sizeof *f);
    osos_import_free(f);
}

static int delete_in(Pkg *p, enum root root, const char *name)
{
    struct osos_path path;
    if (!build_path(p, name, root, 0, &path))
        return BAD_ARGUMENT;
    return osos_file_delete(&path) ? NOT_FOUND : OK;
}

int rvx_file_delete(Pkg *p, const char *name)
{
    return delete_in(p, ROOT_DATA, name);
}

int rvx_cache_file_delete(Pkg *p, const char *name)
{
    return delete_in(p, ROOT_CACHE, name);
}

static int list(Pkg *p, const char *name, enum root root, ListFn each, void *arg)
{
    struct osos_path path;
    if (!each || !build_path(p, name, root, 1, &path))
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
    return list(p, name, ROOT_DATA, each, arg);
}

int rvx_cache_folder_list(Pkg *p, const char *name, ListFn each, void *arg)
{
    return list(p, name, ROOT_CACHE, each, arg);
}

int rvx_content_list(Pkg *p, const char *name, ListFn each, void *arg)
{
    return list(p, name, ROOT_CONTENT, each, arg);
}

static int decode(const uint8_t *src, u32 stored, uint8_t *out, u32 size)
{
    rvx_trace(RV_TRACE_DECODE_BEGIN, size);
    int ok = rvx_decode(src, stored, out, size);
    rvx_trace(RV_TRACE_DECODE_END, ok);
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
        int status = open_path(p, p->path, 1, out);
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
    if (memory)
        return open_entry(p, e, memory, out);
    struct bitmap_cache *cache = NULL;
    memory = rvx_cache_take(p, e, &cache);
    if (!memory)
        return NOT_FOUND;
    File *f = add_file(p, NULL, memory, out);
    if (!f) {
        rvx_cache_release(cache);
        return NO_MEMORY;
    }
    f->cache = cache;
    f->bounded = 1;
    f->size = e->stored;
    return OK;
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
    /* The extension keeps the file past the boot, so it reads the disk. Opening
     * reads folders and the FAT, which waits for a sleeping disk. The first read
     * opens the file, on its own task. */
    File *f = add_file(p, NULL, NULL, out);
    if (!f)
        return NO_MEMORY;
    f->bounded = 1;
    f->base = e->offset;
    f->size = e->stored;
    f->unopened = p->path;
    return OK;
}

static const uint8_t *stored_bytes(Pkg *p, const struct entry *e,
                                   struct bitmap_cache **held)
{
    if (!bitmap_cost(e))
        return p->preloaded ? p->preloaded[e - p->catalog] : NULL;
    return rvx_cache_take(p, e, held);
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
        rvx_cache_release(held);
        return OK;
    }
    rvx_cache_release(held);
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
    rvx_cache_release(held);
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
    rvx_trace(RV_TRACE_ASSET_BEGIN, p->owner);
    void *out = load_asset(p, name, bytes);
    rvx_trace(RV_TRACE_ASSET_END, p->owner);
    return out;
}

/* An asset that cannot be kept in memory stays on disk and is read when used. */
RVX_BOOT void rvx_preload_assets(Pkg *p)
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
    rvx_cache_renew();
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

static void *core_bitmap_load(const char *name, u32 *n)
{
    struct core_assets a = {0};
    u32 hash = rvx_hash(name);
    struct bitmap_cache *held;
    const struct stored_bitmap *b = rvx_cache_find(NULL, hash, 0, &held);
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
    rvx_cache_release(held);
    return out;
}

static u32 owner_of(const Pkg *p)
{
    return rvx_hash(p ? p->id : "reprise");
}

int rvx_replacement(const Pkg *p, u32 name, struct entry *out)
{
    struct stream s;
    if (!provider || !provider->replacement || !provider->read ||
        !provider->replacement(owner_of(p), name, &s) || s.size < 28 ||
        s.size > 16 * 1024 * 1024 || !s.stored || s.stored > 16 * 1024 * 1024 ||
        s.codec > 1 || (!s.codec && s.stored != s.size))
        return 0;
    *out = (struct entry){.name = name,
                          .kind = 2,
                          .codec = s.codec,
                          .reserved = 1,
                          .stored = s.stored,
                          .size = s.size};
    return 1;
}

int rvx_replacement_read(const Pkg *p, const struct entry *e, void *out)
{
    return provider && provider->read(owner_of(p), e->name, out, e->stored);
}

static void *replacement_load(Pkg *p, u32 name, u32 *n)
{
    struct entry e;
    if (!rvx_replacement(p, name, &e))
        return NULL;
    struct bitmap_cache *held = NULL;
    const uint8_t *cached = rvx_cache_take(p, &e, &held);
    uint8_t *raw = cached ? NULL : rvx_alloc(p, e.stored), *bitmap = NULL;
    if (cached || (raw && rvx_replacement_read(p, &e, raw))) {
        const uint8_t *from = cached ? cached : raw;
        if (raw && !e.codec) {
            bitmap = raw;
            raw = NULL;
        } else if ((bitmap = rvx_alloc(p, e.size)) != NULL) {
            if (!e.codec) {
                memcpy(bitmap, from, e.size);
            } else if (!decode(from, e.stored, bitmap, e.size)) {
                rvx_free(p, bitmap);
                bitmap = NULL;
            }
        }
    }
    if (bitmap)
        *n = e.size;
    if (raw)
        rvx_free(p, raw);
    rvx_cache_release(held);
    return bitmap;
}

void *rvx_bitmap_load(Pkg *p, const char *name, u32 *n)
{
    if (!name)
        return NULL;
    u32 id = rvx_hash(name);
    void *bitmap = replacement_load(p, id, n);
    if (!bitmap)
        bitmap = p ? rvx_asset_load(p, name, n) : core_bitmap_load(name, n);
    if (bitmap && provider && provider->adjust)
        provider->adjust(owner_of(p), id, bitmap, *n);
    return bitmap;
}

void rvx_forget_provider(Pkg *p, const void *start, u32 bytes)
{
    if (p == provider_owner && (uintptr_t)provider - (uintptr_t)start < bytes) {
        provider = NULL;
        provider_owner = NULL;
        rvx_cache_renew();
        rvx_theme_changed();
    }
}
