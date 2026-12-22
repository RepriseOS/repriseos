/* SPDX-License-Identifier: GPL-3.0-only */
#include "screen.h"
#include "cfw.h"
#include "osos.h"
#include "patch.h"
#include "directory.h"
#include "../../rvx-sdk/rv_debug.h"
#include "native/layout.h"
#include "runtime.h"

struct rvx_file {
    File *next;
    void *handle;
    u32 base, size, pos;
    int writable, bounded;
    int busy; /* a read of rvx_file_read_async is queued or running */
};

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
            ((mkdir_fn)0x08090840)(path.text, 0);
            *last = '/';
        }
    }
    void *handle;
    if (osos_file_open(&path, mode, &handle))
        return NOT_FOUND;
    File *f = osos_import_alloc(sizeof *f);
    if (!f) {
        osos_file_close(handle);
        return NO_MEMORY;
    }
    rvx_count_alloc(p, sizeof *f);
    f->handle = handle;
    f->writable = mode == 2;
    f->next = p->files;
    p->files = f;
    *out = f;
    return OK;
}

static File **find(Pkg *p, File *f)
{
    File **it = &p->files;
    while (*it && *it != f)
        it = &(*it)->next;
    return it;
}

int rvx_file_open(Pkg *p, const char *name, int mode, File **out)
{
    struct osos_path path;
    if (!out || (mode != 1 && mode != 2) || !build_path(p, name, 0, 0, &path))
        return BAD_ARGUMENT;
    return open_path(p, path.text, mode, out);
}

int rvx_content_open(Pkg *p, const char *name, File **out)
{
    struct osos_path path;
    if (!out || !build_path(p, name, 1, 0, &path))
        return BAD_ARGUMENT;
    return open_path(p, path.text, 1, out);
}

int rvx_firmware_open(Pkg *p, File **out)
{
    return out ? open_path(p, "/Reprise/Firmware/reprise.bin", 1, out) : BAD_ARGUMENT;
}

int rvx_file_read(Pkg *p, File *f, void *out, u32 bytes, u32 *got)
{
    if (!got)
        return BAD_ARGUMENT;
    *got = 0;
    if (!f || !*find(p, f) || (!out && bytes))
        return BAD_ARGUMENT;
    if (f->busy)
        return CONFLICT;
    if (f->bounded && bytes > f->size - f->pos)
        bytes = f->size - f->pos;
    int result = bytes ? osos_file_read(f->handle, out, bytes, got) : 0;
    if (result && result != -39)
        return NOT_FOUND;
    f->pos += *got;
    return OK;
}

int rvx_file_write(Pkg *p, File *f, const void *data, u32 bytes)
{
    u32 n;
    if (!f || !*find(p, f) || !f->writable || (!data && bytes))
        return BAD_ARGUMENT;
    if (f->busy)
        return CONFLICT;
    return !osos_file_write(f->handle, data, bytes, &n) && n == bytes ? OK : NOT_FOUND;
}

int rvx_file_seek(Pkg *p, File *f, u32 offset)
{
    if (!f || !*find(p, f) || (f->bounded && offset > f->size))
        return BAD_ARGUMENT;
    if (f->busy)
        return CONFLICT;
    if (osos_file_seek(f->handle, (uint64_t)f->base + offset, 0))
        return NOT_FOUND;
    f->pos = offset;
    return OK;
}

static void drop_reads(Pkg *p, const File *f, const struct rvx_module *m);

void rvx_file_close(Pkg *p, File *f)
{
    if (!f)
        return;
    File **it = find(p, f);
    if (!*it)
        return;
    if (f->busy)
        drop_reads(p, f, NULL);
    *it = f->next;
    osos_file_close(f->handle);
    rvx_count_free(p, sizeof *f);
    osos_import_free(f);
}

/* Reads off the UI task. One worker task at Apple's level 1, below the UI
 * task, reads into the caller's buffer, so a disk that spins up holds the
 * worker and leaves the UI running. A UI timer hands finished reads to their
 * callbacks. The worker starts with the first read and runs from then on. */
enum {
    READS = 8,
    READ_POLL_MS = 16,
    READER_STACK = 0x5000, /* Apple's StreamCacheReadTask has the same */
    READER_LEVEL = 1,
    READ_CHUNK = 32 * 1024,
};
enum { READ_FREE, READ_QUEUED, READ_RUNNING, READ_DONE };

/* state changes under cfw_rvx_lock: the worker takes QUEUED to RUNNING to DONE,
 * the UI task everything else. */
static struct read {
    Pkg *pkg;
    File *file;
    void *out;
    u32 bytes, got, seq;
    int result;
    ReadDone done;
    void *arg;
    volatile uint8_t state;
} reads[READS];
static u32 read_seq;
static void *reader_work, *reader_task;

static PATCH_ARM int reader_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    for (;;) {
        NATIVE_CALL(Semaphore_Wait)(reader_work);
        u32 s = cfw_rvx_lock();
        struct read *r = NULL;
        for (struct read *it = reads; it < reads + READS; it++)
            if (it->state == READ_QUEUED && (!r || (int32_t)(it->seq - r->seq) < 0))
                r = it;
        if (r)
            r->state = READ_RUNNING;
        cfw_rvx_unlock(s);
        /* A read dropped while queued leaves its post behind. */
        if (!r)
            continue;
        /* In chunks: Apple's volume lock holds for each call, and the UI's own
         * file calls wait for it. */
        u32 got = 0;
        int e = 0;
        while (got < r->bytes) {
            u32 n = r->bytes - got < READ_CHUNK ? r->bytes - got : READ_CHUNK, part = 0;
            e = osos_file_read(r->file->handle, (uint8_t *)r->out + got, n, &part);
            got += part;
            if (e || part < n)
                break;
        }
        s = cfw_rvx_lock();
        r->got = got;
        r->result = e && e != -39 ? NOT_FOUND : OK;
        r->state = READ_DONE;
        cfw_rvx_unlock(s);
    }
    return 0;
}

static PATCH_ARM u32 read_event(void *self, const uint8_t *event);
static const void *const read_vtable[EventRecipient_event_method / 4 + 1] = {
    [EventRecipient_event_method / 4] = read_event};
static struct {
    const void *vtable;
} read_recipient = {read_vtable};
static u32 read_timer[EventTimer_bytes / 4];
static uint8_t read_timer_ready, read_timer_armed;

static void arm_reads(void)
{
    if (!read_timer_ready) {
        NATIVE_CALL(UI_InitializeEventTimer)(&read_recipient, read_timer, READ_POLL_MS,
                                             NULL);
        NATIVE_CALL(Timer_SetPeriod)(read_timer, READ_POLL_MS);
        read_timer_ready = 1;
    }
    if (!read_timer_armed) {
        NATIVE_CALL(Timer_Start)(read_timer);
        read_timer_armed = 1;
    }
}

/* On the UI task: each finished read leaves the ring before its callback, so
 * a callback can queue the next read on the same handle. */
static PATCH_ARM u32 read_event(void *self, const uint8_t *event)
{
    (void)self;
    if (!event || RV_FIELD(event, Event_kind, u32) != Event_Timer)
        return 0;
    read_timer_armed = 0;
    int pending;
    for (;;) {
        struct read done = {0};
        pending = 0;
        u32 s = cfw_rvx_lock();
        struct read *r = NULL;
        for (struct read *it = reads; it < reads + READS; it++) {
            if (it->state == READ_DONE && (!r || (int32_t)(it->seq - r->seq) < 0))
                r = it;
            pending |= it->state == READ_QUEUED || it->state == READ_RUNNING;
        }
        if (r) {
            done = *r;
            r->state = READ_FREE;
            r->file->busy = 0;
            r->file->pos += r->got;
        }
        cfw_rvx_unlock(s);
        if (!r)
            break;
        u32 outer = rvx_enter(done.pkg);
        done.done(done.arg, done.result, done.got);
        rvx_leave(outer);
    }
    if (pending)
        arm_reads();
    return 1;
}

static const struct rvx_module *module_of(Pkg *p, const void *code)
{
    for (u32 i = 0; i < p->manifest->modules; i++) {
        const struct rvx_module *m = p->modules + i;
        if (m->image && (uintptr_t)code - (uintptr_t)m->image < m->text)
            return m;
    }
    return NULL;
}

int rvx_file_read_async(Pkg *p, File *f, void *out, u32 bytes, ReadDone done, void *arg)
{
    if (!f || !*find(p, f) || !done || (!out && bytes))
        return BAD_ARGUMENT;
    const struct rvx_module *m = module_of(p, done);
    /* A module that is unloading takes no new reads. */
    if (!m || m->loading)
        return BAD_ARGUMENT;
    if (f->busy)
        return CONFLICT;
    if (f->bounded && bytes > f->size - f->pos)
        bytes = f->size - f->pos;
    if (!reader_work && !(reader_work = NATIVE_CALL(Semaphore_Create)()))
        return NO_MEMORY;
    if (!reader_task &&
        !(reader_task = NATIVE_CALL(Process_SpawnLevel)("RVXReader", reader_main,
                                                        READER_STACK, READER_LEVEL)))
        return NO_MEMORY;
    struct read *r = NULL;
    u32 s = cfw_rvx_lock();
    for (struct read *it = reads; it < reads + READS && !r; it++)
        if (it->state == READ_FREE)
            r = it;
    if (r) {
        *r = (struct read){p, f, out, bytes, 0, ++read_seq, OK, done, arg, READ_QUEUED};
        f->busy = 1;
    }
    cfw_rvx_unlock(s);
    if (!r)
        return CONFLICT;
    arm_reads();
    NATIVE_CALL(Semaphore_Post)(reader_work);
    return OK;
}

/* Drops `p`'s reads on `f`, or those whose callback or buffer lies in `m`, or
 * all of them: a queued or finished read goes without its callback, a running one is
 * waited for, as the buffer may go once this returns. UI task. */
static void drop_reads(Pkg *p, const File *f, const struct rvx_module *m)
{
    for (;;) {
        int running = 0;
        u32 s = cfw_rvx_lock();
        for (struct read *r = reads; r < reads + READS; r++) {
            if (r->state == READ_FREE || r->pkg != p || (f && r->file != f) ||
                (m && (uintptr_t)r->done - (uintptr_t)m->image >= m->text &&
                 (uintptr_t)r->out - (uintptr_t)m->image >= m->size))
                continue;
            if (r->state == READ_RUNNING) {
                running = 1;
                continue;
            }
            /* The handle stays open on a module's unload: Apple's position
             * moved with a finished read. */
            if (r->state == READ_DONE)
                r->file->pos += r->got;
            r->state = READ_FREE;
            r->file->busy = 0;
        }
        cfw_rvx_unlock(s);
        if (!running)
            return;
        NATIVE_CALL(Scheduler_YieldOrDelay)(1);
    }
}

void rvx_drop_reads(Pkg *p, const struct rvx_module *m)
{
    drop_reads(p, NULL, m);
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

int rvx_open_entry(Pkg *p, const struct entry *e, File **out)
{
    int status = open_path(p, p->path, 1, out);
    if (status != OK)
        return status;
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
    return rvx_open_entry(p, e, out);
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
        for (u32 i = 0; i < n; i++)
            ((uint8_t *)out)[i] = cached[offset + i];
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
            for (u32 i = 0; i < e->size; i++)
                out[i] = cached[i];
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
    rvx_trace(RV_TRACE_ASSET_BEGIN, p->owner);
    void *out = load_asset(p, name, bytes);
    rvx_trace(RV_TRACE_ASSET_END, p->owner);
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

/* The runtime's own bitmaps, payload/rvx/assets/<name>.png as menu masks,
 * lz-compressed behind a header and an entry table after the runtime image
 * in /Reprise/Firmware/reprise.bin, entry offsets relative to the trailer,
 * then its text pools raw (text.c). A theme's provider sees the bitmaps as
 * the assets of the owner "reprise". */
#define CORE_ASSETS_MAGIC 0x41435652u /* RVCA */
#define CORE_ASSET_MAX_BYTES (64u << 10)
#define CORE_ASSETS_MAX_BYTES (RVX_CORE_ASSETS_MAX * CORE_ASSET_MAX_BYTES)

struct core_assets_header {
    u32 magic, count, bytes, reserved;
};

extern const unsigned char __payload_limit[], __payload_start[];

static int file_read_exact(void *f, void *out, u32 n)
{
    u32 got;
    return !osos_file_read(f, out, n, &got) && got == n;
}

void *rvx_core_assets(struct entry *catalog, u32 *count)
{
    struct osos_path path;
    void *f;
    osos_path_init(&path, "/Reprise/Firmware/reprise.bin");
    if (osos_file_open(&path, 1, &f))
        return NULL;
    u32 runtime = CFW_PAYLOAD_FILE_OFFSET + (u32)(__payload_limit - __payload_start);
    u32 base = (runtime + rvx_trailer.stored + rvx_trailer.relocations * 2 + 3) & ~3u;
    struct core_assets_header h;
    if (!osos_file_seek(f, base, 0) && file_read_exact(f, &h, sizeof h) &&
        h.magic == CORE_ASSETS_MAGIC && h.count && h.count <= RVX_CORE_ASSETS_MAX &&
        h.bytes <= CORE_ASSETS_MAX_BYTES && h.bytes >= sizeof h + h.count * sizeof *catalog &&
        file_read_exact(f, catalog, h.count * sizeof *catalog)) {
        u32 n = 0;
        for (u32 i = 0; i < h.count; i++)
            if (catalog[i].offset <= h.bytes &&
                catalog[i].stored <= h.bytes - catalog[i].offset &&
                (catalog[i].codec || catalog[i].stored == catalog[i].size)) {
                catalog[n] = catalog[i];
                catalog[n++].offset += base;
            }
        *count = n;
        return f;
    }
    osos_file_close(f);
    return NULL;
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
    struct entry catalog[RVX_CORE_ASSETS_MAX];
    u32 count = 0;
    void *file = rvx_core_assets(catalog, &count);
    u32 bytes = collect_bitmaps(NULL, BITMAP_BUDGET, file, catalog, count);
    /* Include the cache header, allocation headers and alignment. */
    if (bytes && bitmap_room(rv_heap_free_bytes(), bytes + 32)) {
        struct bitmap_cache *cache = rvx_alloc(NULL, sizeof *cache + bytes);
        if (cache) {
            cache->readers = 1;
            cache->used = collect_bitmaps(cache, bytes, file, catalog, count);
            if (cache->used)
                bitmaps = cache;
            else
                rvx_free(NULL, cache);
        }
    }
    if (file)
        osos_file_close(file);
}

static void *core_bitmap_load(const char *name, u32 *n)
{
    struct entry catalog[RVX_CORE_ASSETS_MAX];
    u32 count, hash = rvx_hash(name);
    struct bitmap_cache *held;
    const struct stored_bitmap *b = lookup_bitmap(NULL, hash, &held);
    const struct entry *e = b ? &b->entry : NULL;
    void *f = NULL, *out = NULL;
    uint8_t *temp = NULL;
    if (!e && (f = rvx_core_assets(catalog, &count)) != NULL)
        for (u32 i = 0; i < count && !e; i++)
            if (catalog[i].name == hash)
                e = catalog + i;
    if (!e || e->kind != 2 || e->codec > 1 || e->size < 28 ||
        e->size > CORE_ASSET_MAX_BYTES || !e->stored ||
        (!e->codec && e->stored != e->size))
        goto done;
    if (!b && (osos_file_seek(f, e->offset, 0) ||
               !(temp = osos_import_alloc(e->stored)) ||
               !file_read_exact(f, temp, e->stored)))
        goto done;
    const uint8_t *src = b ? b->data : temp;
    if ((out = rvx_alloc(NULL, e->size)) != NULL) {
        int ok = e->codec ? decode(src, e->stored, out, e->size) : 1;
        for (u32 i = 0; ok && !e->codec && i < e->size; i++)
            ((uint8_t *)out)[i] = src[i];
        if (!ok) {
            rvx_free(NULL, out);
            out = NULL;
        }
    }
    if (out)
        *n = e->size;
done:
    if (temp)
        osos_import_free(temp);
    if (f)
        osos_file_close(f);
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
