/* SPDX-License-Identifier: GPL-3.0-only */

/* What the library pager keeps in its window (window.c), for a library of
 * more than RVX_PAGER_TRACKS tracks on flash storage:
 *
 * - The title cache's strings, from the cache's first growth in the import.
 *   HeapBuffer_Resize changes their size in place.
 * - The title cache's entries, after the import. During the import their
 *   half-filled pages would go to the file again and again.
 * - The library's large sorted orders, after the import. Among them are the
 *   orders iTunes wrote, which Apple's importer skips for a list of more
 *   than 65,524 tracks (stored_order). Without a stored title order the
 *   import's end sorts the titles, and a sort reads them in random order.
 * - The ArtworkDB's thumbnail records, when the track list starts.
 *
 * Each move writes the heap block to the file, points Apple's field at the
 * window and frees the block. A failed write leaves the block where it is.
 * Freeing a window address releases its pages. The window goes when the
 * library and the ArtworkDB are gone.
 *
 * The pager's lock guards the tables below and the start and the end of the
 * window. Code that holds it reads heap memory only: a fault on the window
 * takes the same lock.
 *
 * A core library: the runtime loads it when such a library starts to import
 * (runtime/memory/paging.c), and it stays until the restart. */

#include "pager.h"
#include "osos.h"
#include "resident/patch.h"
#include "rv_api.h"
#include "runtime/hooks/core_sites.h"

#define TITLE_CACHE "TrackData::NameCache"
/* Thumbnail records go to the file this many bytes at a time. */
#define THUMB_STAGE 0x10000u
#define MAX_ORDERS 24
/* A smaller order stays in the heap: 16,000 tracks. */
#define ORDER_MIN_BYTES 0x10000u
#define STR_(x) #x
#define STR(x) STR_(x)

/* The HeapBuffer whose data fills the start of the titles and entries areas,
 * and the pages its capacity takes. */
static struct {
    uint8_t *buffer;
    uint32_t pages;
} buffers[2];
_Static_assert(AREA_TITLES == 0 && AREA_ENTRIES == 1, "buffers[] is indexed by area");

static struct {
    uint16_t first, pages; /* pages 0: free */
} orders[MAX_ORDERS];

/* The ArtworkDB whose thumbnail records are in the window, and their pages. */
static uint8_t *artwork;
static uint32_t thumb_pages;

static uint32_t pages_for(uint32_t bytes)
{
    return (bytes + PAGE - 1) / PAGE;
}

/* Frees the window once nothing points into it. With the lock held. */
static void retire(void)
{
    if (!pager || artwork || buffers[0].buffer || buffers[1].buffer)
        return;
    for (uint32_t i = 0; i < MAX_ORDERS; i++)
        if (orders[i].pages)
            return;
    pager_stop();
}

/* Moves a HeapBuffer's data to the start of area `a`. */
static void migrate(uint8_t *buffer, uint32_t a)
{
    uint8_t *data = RV_FIELD(buffer, HeapBuffer_data, uint8_t *);
    uint32_t capacity = RV_FIELD(buffer, HeapBuffer_capacity, uint32_t);
    if (RV_FIELD(buffer, HeapBuffer_magic, uint32_t) != HeapBuffer_Magic || !data ||
        pager_holds(data) || capacity > pager_areas[a].pages * PAGE)
        return;
    pager_lock();
    int ok = !buffers[a].buffer && pager_start() &&
             pager_store(pager_areas[a].first, data, capacity);
    if (ok) {
        buffers[a].pages = pages_for(capacity);
        buffers[a].buffer = buffer;
        RV_FIELD(buffer, HeapBuffer_data, uint8_t *) =
            pager_address(pager_areas[a].first);
    }
    pager_unlock();
    if (ok)
        NATIVE_CALL(Heap_Free)(data);
}

static int is_title_cache(void **field)
{
    const char *name = (const char *)field - StringCache_data + StringCache_name;
    const char *want = TITLE_CACHE;
    for (uint32_t i = 0; i < sizeof TITLE_CACHE; i++)
        if (name[i] != want[i])
            return 0;
    return 1;
}

/* HeapBuffer_Grow(field, delta). The title strings move before the growth
 * when the buffer exists, else after the growth made it. */
static int grow(void **field, int32_t delta, const void *next)
{
    int titles = field && !buffers[AREA_TITLES].buffer && is_title_cache(field);
    if (titles && *field)
        migrate(*field, AREA_TITLES);
    int status = (int)rvx_next(next, (u32)field, (u32)delta, 0, 0, 0, 0);
    if (titles && !status && *field)
        migrate(*field, AREA_TITLES);
    return status;
}

/* HeapBuffer_Resize(buffer, bytes). A buffer in the window changes its size
 * in place: pages behind the new end read as zeros again. A size over the
 * area goes to Apple's function. It allocates a heap block, copies the bytes
 * out of the window and frees the window address, which release() takes. */
static int resize(uint8_t *buffer, uint32_t bytes, const void *next)
{
    uint32_t a = buffer == buffers[0].buffer ? 0 : 1;
    if (!buffer || buffer != buffers[a].buffer || bytes > pager_areas[a].pages * PAGE)
        return (int)rvx_next(next, (u32)buffer, bytes, 0, 0, 0, 0);
    uint32_t pages = pages_for(bytes);
    pager_lock();
    if (pages < buffers[a].pages)
        pager_drop(pager_areas[a].first + pages,
                   pager_areas[a].first + buffers[a].pages);
    buffers[a].pages = pages;
    pager_unlock();
    RV_FIELD(buffer, HeapBuffer_capacity, uint32_t) = bytes;
    RV_FIELD(buffer, HeapBuffer_length, uint32_t) = bytes;
    return 0;
}

/* Heap_FreeWithTag for an address in the window: a buffer's data or an
 * order. Returns to the caller of Heap_FreeWithTag. */
PATCH_ARM __attribute__((used)) static void release(uint8_t *block)
{
    if (!pager)
        return;
    uint32_t page = (uint32_t)(block - pager_address(0)) / PAGE;
    pager_lock();
    for (uint32_t a = 0; a < 2; a++)
        if (buffers[a].buffer && page == pager_areas[a].first) {
            pager_drop(page, page + buffers[a].pages);
            buffers[a].buffer = NULL;
            buffers[a].pages = 0;
        }
    for (uint32_t i = 0; i < MAX_ORDERS; i++)
        if (orders[i].pages && orders[i].first == page) {
            pager_drop(page, page + orders[i].pages);
            orders[i].pages = 0;
        }
    retire();
    pager_unlock();
}

/* The entry of Heap_FreeWithTag while the window is mapped. Every free comes
 * here, so the test for the window is three instructions. Any other address
 * goes on behind Apple's first instruction. */
PATCH_ARM __attribute__((naked, used)) static void free_entry(void)
{
    __asm__("sub ip, r0, #" STR(RVX_PAGER_WINDOW_SECTION) " << 20\n"
            "cmp ip, #" STR(RVX_PAGER_SECTIONS) " << 20\n"
            "blo release\n"
            "push {r4, r5, r6, lr}\n"
            "ldr pc, 1f\n"
            "1: .word " STR(ADDR_Heap_FreeWithTag) " + 4\n");
}

/* First fit for `pages` in the order area. */
static int place_order(uint32_t pages, uint32_t *out)
{
    uint32_t first = pager_areas[AREA_ORDERS].first;
    uint32_t limit = first + pager_areas[AREA_ORDERS].pages;
    for (;;) {
        uint32_t end = first + pages, next = 0;
        if (end > limit)
            return 0;
        for (uint32_t i = 0; i < MAX_ORDERS; i++)
            if (orders[i].pages && orders[i].first < end &&
                first < (uint32_t)orders[i].first + orders[i].pages &&
                (uint32_t)orders[i].first + orders[i].pages > next)
                next = (uint32_t)orders[i].first + orders[i].pages;
        if (!next) {
            *out = first;
            return 1;
        }
        first = next;
    }
}

/* Moves the library's large orders. `keep` stays in the heap. */
static void page_orders(struct MediaList *library, uint32_t keep)
{
    for (uint32_t mode = 1; mode <= MediaOrderMode_LastCached; mode++) {
        uint8_t **slot = &RV_FIELD(library, MediaList_order_index + mode * 4, uint8_t *);
        uint8_t *order = *slot;
        if (mode == keep || !order || pager_holds(order))
            continue;
        uint32_t bytes = RV_FIELD(order, MediaOrder_bytes, uint32_t);
        uint32_t first = 0, index = 0;
        while (index < MAX_ORDERS && orders[index].pages)
            index++;
        if (bytes < ORDER_MIN_BYTES || index == MAX_ORDERS)
            continue;
        pager_lock();
        int ok = pager_start() && place_order(pages_for(bytes), &first) &&
                 pager_store(first, order, bytes);
        if (ok) {
            orders[index].first = (uint16_t)first;
            orders[index].pages = (uint16_t)pages_for(bytes);
            *slot = pager_address(first);
        }
        pager_unlock();
        if (ok)
            NATIVE_CALL(Heap_Free)(order);
    }
}

/* The import built every list: the title entries and the orders move. The
 * title strings move too when the import left them in a heap block. */
static void imported(uint8_t *owner)
{
    if (!owner)
        return;
    uint8_t *track_data = RV_FIELD(owner, MediaBrowser_track_data, uint8_t *);
    uint8_t *cache = track_data ? track_data + TrackData_title_cache : NULL;
    uint8_t *titles = cache ? RV_FIELD(cache, StringCache_data, uint8_t *) : NULL;
    uint8_t *entries = cache ? RV_FIELD(cache, StringCache_entries, uint8_t *) : NULL;
    struct MediaList **slot = RV_FIELD(owner, MediaBrowser_library, struct MediaList **);
    struct MediaList *library = slot ? *slot : NULL;
    if (titles)
        migrate(titles, AREA_TITLES);
    /* A library without a stored title order sorts its titles here when all
     * their pages fit in the heap. Beside a play queue of the whole library
     * they seldom fit. The entries are in the heap for the sort. */
    if (library && buffers[AREA_TITLES].buffer &&
        pager_sort_fits(buffers[AREA_TITLES].pages))
        NATIVE_CALL(MediaList_BuildOrderIndex)(library, MediaOrderMode_Title);
    if (entries)
        migrate(entries, AREA_ENTRIES);
    if (!library)
        return;
    /* Album Artists sorts its groups with lookups all over one order: the
     * Album Artist order, or the Album order when the library has none. In
     * the window those lookups would load a page each. */
    uint32_t keep = 0;
    if (rvx_extension_service("album-artists"))
        keep = RV_FIELD(library, MediaList_order_index + AlbumArtist_order_mode * 4,
                        uint8_t *)
                   ? AlbumArtist_order_mode
                   : MediaOrderMode_Album;
    page_orders(library, keep);
}

/* MediaList_SortOrderIndex(list, order, mode): sorts an order of any list that
 * has no stored copy. */
static int sort_order(struct MediaList *list, void *order, uint32_t mode,
                      const void *next)
{
    pager_sort_begin();
    int result = (int)rvx_next(next, (u32)list, (u32)order, mode, 0, 0, 0);
    pager_sort_end();
    return result;
}

/* The largest order body the importer takes: 262,132 tracks. */
#define ORDER_BODY_LIMIT 0x100000u
/* cmp r1, #ORDER_BODY_LIMIT */
#define ORDER_BODY_LIMIT_WORD 0xe3510601u

/* ITunesDB_ImportPlaylistOrderIndex(reader, list, buffer, bytes) for an order
 * iTunes wrote (MHOD 52). Apple reads the body into the reader's buffer of
 * ITunesReader_file bytes and skips a larger one. A larger body goes to a
 * heap block in reads of that size. Apple's function then reads 0 bytes more
 * and installs the order from the block. The order moves to the window
 * after the import (imported). */
static int stored_order(uint8_t *reader, struct MediaList *list, uint32_t *buffer,
                        uint32_t bytes, const void *next)
{
    if (bytes <= ITunesReader_file)
        return (int)rvx_next(next, (u32)reader, (u32)list, (u32)buffer, bytes, 0, 0);
    uint8_t *body = NATIVE_CALL(Heap_Allocate)(bytes);
    if (!body)
        return NATIVE_CALL(ITunesDB_SkipImportBytes)(reader, (int)bytes);
    int status = 0;
    for (uint32_t done = 0; done < bytes && !status;) {
        uint32_t step = bytes - done < ITunesReader_file ? bytes - done : ITunesReader_file;
        status = NATIVE_CALL(ITunesDB_ReadImportBytes)(reader, body + done, step);
        done += step;
    }
    if (!status)
        status = (int)rvx_next(next, (u32)reader, (u32)list, (u32)body, 0, 0, 0);
    NATIVE_CALL(Heap_Free)(body);
    return status;
}

/* A chain copied into the area. Its image takes the copy once the stage that
 * holds it is in the file. */
struct moved_chain {
    uint8_t *image, *copy;
};

/* Points the images at their copies, for the chains that end at `written`
 * or before it. A chain ends where the next one starts, the last one at
 * `end`. Each old head's next field takes the copy's address with bit 0 set,
 * for an image that shares the chain. The chains left move to the front.
 * Returns their count. */
static uint32_t apply_moves(struct moved_chain *moves, uint32_t count,
                            const uint8_t *end, const uint8_t *written)
{
    uint32_t done = 0;
    while (done < count && (done + 1 < count ? moves[done + 1].copy : end) <= written) {
        uint8_t *head = RV_FIELD(moves[done].image, ArtworkImage_thumbs, uint8_t *);
        RV_FIELD(head, ArtworkThumb_next, uint32_t) = (uint32_t)moves[done].copy | 1;
        RV_FIELD(moves[done].image, ArtworkImage_thumbs, uint8_t *) = moves[done].copy;
        done++;
    }
    for (uint32_t i = done; i < count; i++)
        moves[i - done] = moves[i];
    return count - done;
}

/* Copies the ArtworkDB's thumbnail chains into the thumbnail area, the
 * records of a chain one after another, THUMB_STAGE bytes at a time. Each
 * write ends on a page boundary: every page goes to the file once. The
 * records keep their content. Only the next fields change, to the copies.
 * An image takes its copy once the whole chain is in the file. The pool's
 * chunks go back to the heap after every chain moved. Nothing takes a record
 * from the pool after the import. A failed write leaves the chains it had
 * yet to reach, and the pool, in the heap. With the lock held. */
static void page_thumbs(uint8_t *db)
{
    uint8_t *pool = RV_FIELD(db, ArtworkDatabase_thumb_pool, uint8_t *);
    uint32_t slot = pool ? RV_FIELD(pool, FixedPool_slot_size, uint32_t) : 0;
    uint32_t room = pager_areas[AREA_THUMBS].pages * PAGE;
    uint32_t first_page = pager_areas[AREA_THUMBS].first;
    uint8_t *base = pager_address(first_page);
    if (artwork || slot < ArtworkThumb_next + 4 || slot > PAGE ||
        !rvx_page_span_fits(0, RV_FIELD(db, ArtworkDatabase_thumb_count, uint32_t), slot,
                            room))
        return;
    /* Chains with a record in the stage: one per record at most, and the one
     * that ends with the write. */
    uint32_t max_moves = THUMB_STAGE / slot + 2;
    uint8_t *stage =
        NATIVE_CALL(Heap_Allocate)(THUMB_STAGE + max_moves * sizeof(struct moved_chain));
    if (!stage)
        return;
    struct moved_chain *moves = (struct moved_chain *)(stage + THUMB_STAGE);
    uint32_t pending = 0, moved = 0;
    uint32_t bytes = 0, staged = 0, flushed = 0; /* of the area: used, in stage, written */
    int ok = 1;
    for (uint8_t *image = RV_FIELD(db, ArtworkDatabase_first_image, uint8_t *);
         image && ok; image = RV_FIELD(image, ArtworkImage_next, uint8_t *)) {
        uint8_t *head = RV_FIELD(image, ArtworkImage_thumbs, uint8_t *);
        if (!head)
            continue;
        uint32_t shared = RV_FIELD(head, ArtworkThumb_next, uint32_t);
        if (shared & 1) {
            RV_FIELD(image, ArtworkImage_thumbs, uint32_t) = shared & ~1u;
            continue;
        }
        uint32_t count = 0;
        for (uint8_t *t = head; t; t = RV_FIELD(t, ArtworkThumb_next, uint8_t *))
            count++;
        if (!rvx_page_span_fits(bytes, count, slot, room)) {
            ok = 0;
            break;
        }
        uint8_t *copy = base + bytes;
        uint32_t i = 0;
        /* apply_moves below may mark this head, for an image that shares it
         * and came before. The next record is read first. */
        for (uint8_t *t = head, *following; t && ok; t = following, i++) {
            following = RV_FIELD(t, ArtworkThumb_next, uint8_t *);
            uint8_t *record = stage + staged;
            for (uint32_t b = 0; b < slot; b++)
                record[b] = t[b];
            RV_FIELD(record, ArtworkThumb_next, uint8_t *) =
                following ? copy + (i + 1) * slot : NULL;
            staged += slot;
            bytes += slot;
            /* The stage is full: its whole pages go to the file. The bytes
             * behind the last page boundary start the next stage. */
            if (staged + slot > THUMB_STAGE) {
                uint32_t rest = staged % PAGE;
                ok = pager_store(first_page + flushed / PAGE, stage, staged - rest);
                if (!ok)
                    break;
                for (uint32_t b = 0; b < rest; b++)
                    stage[b] = stage[staged - rest + b];
                flushed += staged - rest;
                staged = rest;
                uint32_t left = apply_moves(moves, pending, copy, base + flushed);
                moved += pending - left;
                pending = left;
            }
        }
        if (ok) {
            moves[pending].image = image;
            moves[pending].copy = copy;
            pending++;
        }
    }
    if (ok && staged)
        ok = pager_store(first_page + flushed / PAGE, stage, staged);
    if (ok) {
        apply_moves(moves, pending, base + bytes, base + bytes);
        moved += pending;
    }
    /* After a failed write an image may share a chain that moved. */
    for (uint8_t *image = RV_FIELD(db, ArtworkDatabase_first_image, uint8_t *);
         image && !ok; image = RV_FIELD(image, ArtworkImage_next, uint8_t *)) {
        uint8_t *head = RV_FIELD(image, ArtworkImage_thumbs, uint8_t *);
        if (head && !pager_holds(head) && (RV_FIELD(head, ArtworkThumb_next, uint32_t) & 1))
            RV_FIELD(image, ArtworkImage_thumbs, uint32_t) =
                RV_FIELD(head, ArtworkThumb_next, uint32_t) & ~1u;
    }
    thumb_pages = pages_for(bytes);
    NATIVE_CALL(Heap_Free)(stage);
    if (moved)
        artwork = db;
    if (!ok)
        return;
    rvx_pool_forget(pool);
    while (RV_FIELD(pool, FixedPool_chunks, uint8_t *))
        NATIVE_CALL(FixedPool_FreeChunk)(RV_FIELD(pool, FixedPool_chunks, uint8_t *));
}

/* A library starts to import. With `on` it pages: the window is mapped and
 * the thumbnails of `db` move. Without, a window that a smaller library left
 * goes. 1 when the window is mapped. */
static int begin(int on, uint8_t *db)
{
    pager_retry();
    pager_lock();
    int started = on && pager_start();
    if (started && db)
        page_thumbs(db);
    if (!on)
        retire();
    pager_unlock();
    return started;
}

static void artwork_gone(void)
{
    if (!artwork)
        return;
    pager_lock();
    artwork = NULL;
    if (pager)
        pager_drop(pager_areas[AREA_THUMBS].first,
                   pager_areas[AREA_THUMBS].first + thumb_pages);
    thumb_pages = 0;
    retire();
    pager_unlock();
}

static const struct rvx_hook hooks[] = {
    {RV_CORE_SITE_HeapBuffer_Grow_entry, (u32)grow, 0, RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_HeapBuffer_Resize_entry, (u32)resize, 0, RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_Heap_FreeWithTag_entry, (u32)free_entry, 0, RV_HOOK_MODE_REPLACE, 0},
    {RV_CORE_SITE_FileVolume_DrainAndFlush_entry, (u32)pager_drain, 0,
     RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_MediaList_SortOrderIndex_entry, (u32)sort_order, 0,
     RV_HOOK_MODE_FILTER, 0},
    /* The limit rises with the call that reads into its own block. */
    {RV_CORE_SITE_ITunesDB_ImportPlaylistOrderIndex_call, (u32)stored_order, 0,
     RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_ITunesDB_OrderIndexBytesLimit_word, ORDER_BODY_LIMIT_WORD, 0,
     RV_HOOK_MODE_REPLACE, 0},
};
#define HOOKS (sizeof hooks / sizeof hooks[0])

void pager_moves_unbind(void)
{
    for (uint32_t i = 0; i < HOOKS; i++)
        rvx_unbind_core(&hooks[i]);
}

int pager_moves_bind(void)
{
    for (uint32_t i = 0; i < HOOKS; i++)
        if (rvx_bind_core(&hooks[i]) != OK) {
            pager_moves_unbind();
            return 0;
        }
    return 1;
}

/* The mutex and the hooks' table outlive a free of the image. */
static int idle(void)
{
    return 0;
}

static const struct rvx_pager_calls calls = {begin, imported, artwork_gone};

const struct rvx_library rvx_library __attribute__((used, section(".rvx.overlay"))) = {
    RVX_LIBRARY_MAGIC, rvx_library_exports, NULL, idle, &calls};
