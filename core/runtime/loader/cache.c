/* SPDX-License-Identifier: GPL-3.0-only */

/* What menus and screens read again and again, kept in memory as stored: the
 * compressed icons of the runtime and of each running extension. On a hard disk
 * the block also holds the theme's bitmap in place of an icon the theme
 * replaces, and the modules that load with a screen. There each read of a
 * sleeping disk holds the UI task for the spin-up.
 *
 * The block goes when the free heap falls under BITMAP_RESERVE. On a hard disk
 * it is built again once there is room, while the disk runs. The first UI
 * message also reads the runtime's icons, and each message reads one entry. The
 * UI task builds it. Any task may read or drop it: `bitmaps`, `wanted`,
 * `fill.cache` and `fill.busy` change under cfw_rvx_lock. */

#include "runtime/services/files.h"
#include "runtime/runtime.h"
#include "resident/cfw.h"
#include "osos.h"
#include "rv_debug.h"
#include "osos-2.0.5.h"

static struct bitmap_cache *volatile bitmaps;
/* A hard disk's block is missing or lacks entries. */
static volatile uint8_t wanted;

enum { RETRY_US = 60 * 1000 * 1000 };

struct walk {
    Pkg *p; /* NULL before the first package */
    u32 next;
    int modules;
};

/* The build under way. It holds a reference to its block, which a drop takes
 * over unless `busy`: then the UI task is adding to the block. */
static struct {
    struct bitmap_cache *cache;
    u32 room;
    struct walk at;
    int busy;
} fill;

/* Heap a new build leaves beside the reserve: more after a drop for memory, so
 * the block does not come and go. */
static u32 spare;

/* When a build could not start, for the wait before the next try. */
static u32 failed_at;
static int failed;

static int hard_disk(void)
{
    return !rvx_storage_is_flash((const uint16_t *)ADDR_ATA_Identify);
}

/* Only the pointer and the reader count need protection. Free outside the
 * IRQ mask. */
void rvx_cache_release(struct bitmap_cache *cache)
{
    if (!cache)
        return;
    u32 irq = cfw_rvx_lock();
    int last = --cache->readers == 0;
    cfw_rvx_unlock(irq);
    if (last)
        rvx_free(NULL, cache);
}

static int drop(void)
{
    int again = hard_disk();
    u32 irq = cfw_rvx_lock();
    struct bitmap_cache *cache = bitmaps, *building = NULL;
    if (cache) {
        bitmaps = NULL;
        wanted = again;
        if (fill.cache == cache && !fill.busy) {
            building = cache;
            fill.cache = NULL;
        }
    }
    cfw_rvx_unlock(irq);
    rvx_cache_release(building);
    rvx_cache_release(cache);
    return cache != NULL;
}

int rvx_trim_bitmaps(u32 request)
{
    if (!bitmaps || bitmap_room(rv_heap_free_bytes(), request))
        return 0;
    /* Before the drop: the UI task may start a build right after it. */
    spare = REFILL_SPARE;
    return drop();
}

const uint8_t *rvx_cache_take(const Pkg *p, const struct entry *e,
                              struct bitmap_cache **held)
{
    const struct stored_bitmap *b = rvx_cache_find(p, e->name, e->reserved, held);
    if (b && b->entry.kind == e->kind && b->entry.offset == e->offset &&
        b->entry.stored == e->stored && b->entry.codec == e->codec)
        return b->data;
    rvx_cache_release(*held);
    *held = NULL;
    return NULL;
}

const struct stored_bitmap *rvx_cache_find(const Pkg *p, u32 name, int themed,
                                           struct bitmap_cache **held)
{
    u32 irq = cfw_rvx_lock();
    *held = bitmaps;
    if (*held)
        (*held)->readers++;
    cfw_rvx_unlock(irq);
    if (!*held)
        return NULL;
    const struct stored_bitmap *b = bitmap_find(*held, p, name, themed);
    if (!b) {
        rvx_cache_release(*held);
        *held = NULL;
    }
    return b;
}

/* What the block keeps for icon `e`: on a hard disk the theme's bitmap when
 * the theme replaces it. */
static int icon(const Pkg *p, const struct entry *e, struct entry *out)
{
    if (hard_disk() && e->kind == 2 && rvx_replacement(p, e->name, out))
        return e->preload != 2 && out->stored <= BITMAP_LIMIT;
    *out = *e;
    return bitmap_cost(e) != 0;
}

static int screen_module(const Pkg *p, u32 i)
{
    return i && i < p->manifest->modules && p->records[i].trigger == 1 &&
           p->records[i].preload == 1 && p->catalog[i].stored <= MODULE_LIMIT;
}

/* The next entry to keep of the running packages: every icon, then on a hard
 * disk every screen module. */
static int next_entry(struct walk *w, struct entry *out)
{
    for (;;) {
        while (w->p && w->next < w->p->entries) {
            u32 i = w->next++;
            const struct entry *e = w->p->catalog + i;
            if (w->modules && screen_module(w->p, i)) {
                *out = *e;
                return 1;
            }
            if (!w->modules && i >= w->p->manifest->modules && icon(w->p, e, out))
                return 1;
        }
        int first = !w->p;
        w->p = first ? rvx_packages : w->p->next;
        while (w->p && w->p->state != 2)
            w->p = w->p->next;
        w->next = 0;
        if (w->p)
            continue;
        if (first || w->modules || !hard_disk())
            return 0;
        w->modules = 1;
    }
}

/* Where `e` goes, NULL when it does not fit. */
static struct stored_bitmap *place(const struct entry *e)
{
    struct bitmap_cache *c = fill.cache;
    return kept_cost(e) <= fill.room - c->used ? (void *)(c->data + c->used) : NULL;
}

/* Other tasks read up to `used`, so it moves last. */
static void add(struct stored_bitmap *b, const Pkg *p, const struct entry *e)
{
    b->pkg = p;
    b->entry = *e;
    __asm__ volatile("" ::: "memory");
    fill.cache->used += kept_cost(e);
}

static int read_core(void *file, const struct entry *e, void *out)
{
    u32 got;
    if (e->reserved)
        return rvx_replacement_read(NULL, e, out);
    return !osos_file_seek(file, e->offset, 0) &&
           !osos_file_read(file, out, e->stored, &got) && got == e->stored;
}

static int read_entry(Pkg *p, const struct entry *e, void *out)
{
    File *f;
    if (e->reserved)
        return rvx_replacement_read(p, e, out);
    if (e->kind ? rvx_open_entry(p, e, &f) != OK
                : !rvx_open_module(p, fill.at.next - 1, &f))
        return 0;
    int ok = rvx_read_exact(p, f, out, e->stored);
    rvx_file_close(p, f);
    return ok;
}

/* Sizes the block first, so an install pays only for its own entries, and
 * fills in the runtime's icons. */
static int begin(void)
{
    struct core_assets a;
    struct entry e;
    u32 budget = hard_disk() ? HARD_DISK_BUDGET : BITMAP_BUDGET, bytes = 0;
    rvx_core_assets_open(&a);
    for (u32 i = 0; i < a.count; i++)
        if (icon(NULL, a.catalog + i, &e) && kept_cost(&e) <= budget - bytes)
            bytes += kept_cost(&e);
    for (struct walk w = {0}; next_entry(&w, &e);)
        if (kept_cost(&e) <= budget - bytes)
            bytes += kept_cost(&e);
    /* The cache header, allocation headers and alignment count too. The boot
     * frees its block right after this. */
    struct bitmap_cache *cache = NULL;
    if ((a.file || !hard_disk()) && bytes &&
        bitmap_room(rv_heap_free_bytes() + rvx_boot_files_bytes(), bytes + 32 + spare))
        cache = rvx_alloc(NULL, sizeof *cache + bytes);
    if (cache) {
        cache->readers = 2;
        cache->used = 0;
        fill.cache = cache;
        fill.room = bytes;
        fill.at = (struct walk){0};
        for (u32 i = 0; i < a.count; i++) {
            struct stored_bitmap *b;
            if (icon(NULL, a.catalog + i, &e) && (b = place(&e)) &&
                read_core(a.file, &e, b->data))
                add(b, NULL, &e);
        }
        u32 irq = cfw_rvx_lock();
        bitmaps = cache;
        cfw_rvx_unlock(irq);
    }
    rvx_core_assets_close(&a);
    return cache != NULL;
}

/* Reads one entry; 0 once the block is complete or was dropped. */
static int step(void)
{
    struct entry e;
    struct stored_bitmap *b;
    u32 irq = cfw_rvx_lock();
    fill.busy = fill.cache != NULL;
    cfw_rvx_unlock(irq);
    if (!fill.busy)
        return 0;
    int more = next_entry(&fill.at, &e);
    if (more && (b = place(&e)) && read_entry(fill.at.p, &e, b->data))
        add(b, fill.at.p, &e);
    irq = cfw_rvx_lock();
    struct bitmap_cache *cache = fill.cache;
    int kept = bitmaps == cache;
    fill.busy = 0;
    if (kept && !more)
        wanted = 0;
    if (!kept || !more)
        fill.cache = NULL;
    else
        cache = NULL;
    cfw_rvx_unlock(irq);
    rvx_cache_release(cache);
    return kept && more;
}

/* At boot, while the disk runs and the packages are in memory. */
void rvx_cache_bitmaps(void)
{
    wanted = 0;
    if (begin())
        while (step()) {
        }
    else
        wanted = hard_disk();
}

/* 1 when the theme's bitmaps play no part: none is kept and none replaces an
 * icon. */
static int plain(void)
{
    struct entry e;
    int themed = 0;
    u32 irq = cfw_rvx_lock();
    struct bitmap_cache *cache = bitmaps;
    if (cache)
        cache->readers++;
    cfw_rvx_unlock(irq);
    if (!cache)
        return 0;
    for (u32 at = 0, used = cache->used; at < used && !themed;) {
        const struct stored_bitmap *b = (const void *)(cache->data + at);
        themed = b->entry.reserved ||
                 (b->entry.kind == 2 && rvx_replacement(b->pkg, b->entry.name, &e));
        at += kept_cost(&b->entry);
    }
    rvx_cache_release(cache);
    for (struct walk w = {0}; !themed && next_entry(&w, &e);)
        themed = e.reserved;
    return !themed;
}

/* The provider's answers may differ now. */
void rvx_cache_renew(void)
{
    if (hard_disk() && !plain() && drop())
        spare = 0;
}

/* UI task, for each message. Reads only while the disk runs: a read of a disk
 * that spins up would hold the screen. */
void rvx_cache_tick(void)
{
    if (!wanted || !rvx_disk_running())
        return;
    if (!fill.cache) {
        u32 now = NATIVE_CALL(Clock_GetMicroseconds)();
        if ((failed && now - failed_at < RETRY_US) ||
            !bitmap_room(rv_heap_free_bytes(), spare))
            return;
        failed = !begin();
        failed_at = now;
        if (failed)
            return;
    }
    step();
}
