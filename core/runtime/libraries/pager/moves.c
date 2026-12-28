/* SPDX-License-Identifier: GPL-3.0-only */

/* What the library pager keeps in its window (window.c), for a library of
 * more than RVX_PAGER_TRACKS tracks on flash storage:
 *
 * - The title cache's strings, from the cache's first growth in the import.
 *   HeapBuffer_Resize changes their size in place. After the import they move
 *   to the order of the title list (sort_titles). The rows of a list then
 *   share pages: a page read takes about 20 ms on an iPod. The cache's
 *   entries, 8 bytes for each title, stay in the heap for the same reason.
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
/* The sorted titles go to the file this many bytes at a time. */
#define TITLE_STAGE 0x10000u
#define MAX_ORDERS 24
/* A smaller order stays in the heap: 16,000 tracks. */
#define ORDER_MIN_BYTES 0x10000u
#define STR_(x) #x
#define STR(x) STR_(x)

/* The HeapBuffer of the title strings, the first page of its data and the
 * pages its capacity takes. */
static struct {
    uint8_t *buffer;
    uint32_t first, pages;
} titles;

/* An entry of a StringCache: a string's place in the data and its length. A
 * token is the index of its entry plus 1. */
struct string_entry {
    int32_t offset, bytes;
};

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
    if (!pager || artwork || titles.buffer)
        return;
    for (uint32_t i = 0; i < MAX_ORDERS; i++)
        if (orders[i].pages)
            return;
    pager_stop();
}

/* 1 when area `a` holds no order and no titles. With the lock held. */
static int area_free(uint32_t a)
{
    uint32_t first = pager_areas[a].first, end = first + pager_areas[a].pages;
    if (titles.buffer && titles.first == first)
        return 0;
    for (uint32_t i = 0; i < MAX_ORDERS; i++)
        if (orders[i].pages && orders[i].first >= first && orders[i].first < end)
            return 0;
    return 1;
}

/* Moves the title strings to a free area. */
static void migrate(uint8_t *buffer)
{
    uint8_t *data = RV_FIELD(buffer, HeapBuffer_data, uint8_t *);
    uint32_t capacity = RV_FIELD(buffer, HeapBuffer_capacity, uint32_t);
    if (RV_FIELD(buffer, HeapBuffer_magic, uint32_t) != HeapBuffer_Magic || !data ||
        pager_holds(data))
        return;
    pager_lock();
    uint32_t a = area_free(AREA_FIRST) ? AREA_FIRST : AREA_SECOND;
    int ok = !titles.buffer && area_free(a) && capacity <= pager_areas[a].pages * PAGE &&
             pager_start() && pager_store(pager_areas[a].first, data, capacity);
    if (ok) {
        titles.first = pager_areas[a].first;
        titles.pages = pages_for(capacity);
        titles.buffer = buffer;
        RV_FIELD(buffer, HeapBuffer_data, uint8_t *) = pager_address(titles.first);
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
    int wanted = field && !titles.buffer && is_title_cache(field);
    if (wanted && *field)
        migrate(*field);
    int status = (int)rvx_next(next, (u32)field, (u32)delta, 0, 0, 0, 0);
    if (wanted && !status && *field)
        migrate(*field);
    return status;
}

/* HeapBuffer_Resize(buffer, bytes). A buffer in the window changes its size
 * in place: pages behind the new end read as zeros again. A size over the
 * area goes to Apple's function. It allocates a heap block, copies the bytes
 * out of the window and frees the window address, which release() takes. */
static int resize(uint8_t *buffer, uint32_t bytes, const void *next)
{
    if (!buffer || buffer != titles.buffer || bytes > pager_areas[AREA_FIRST].pages * PAGE)
        return (int)rvx_next(next, (u32)buffer, bytes, 0, 0, 0, 0);
    uint32_t pages = pages_for(bytes);
    pager_lock();
    if (pages < titles.pages)
        pager_drop(titles.first + pages, titles.first + titles.pages);
    titles.pages = pages;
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
    if (titles.buffer && page == titles.first) {
        pager_drop(page, page + titles.pages);
        titles.buffer = NULL;
        titles.pages = 0;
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

/* First fit for `pages` in the area without the titles. */
static int place_order(uint32_t pages, uint32_t *out)
{
    uint32_t a = titles.buffer && titles.first == pager_areas[AREA_FIRST].first
                     ? AREA_SECOND
                     : AREA_FIRST;
    uint32_t first = pager_areas[a].first;
    uint32_t limit = first + pager_areas[a].pages;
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

/* The copy of the titles in list order. */
struct title_copy {
    const struct string_entry *entries;
    const uint8_t *data;
    /* The entries. The bytes of `data` that hold strings. */
    uint32_t count, limit;
    /* The place of each entry's string in the copy, or UNPLACED. */
    uint32_t *offsets;
    uint8_t *stage, *scratch;
    /* The first page of the copy. The most bytes it may take. */
    uint32_t first, room;
    /* Bytes placed. Bytes of them in the stage. */
    uint32_t bytes, staged;
    int ok;
};
#define UNPLACED 0xffffffffu
/* What a title sort takes from the heap: up to two orders of 4 bytes for each
 * title, then the buffers of sort_titles. */
#define SORT_BYTES(count) (2 * TITLE_STAGE + 8 * (count))

/* Writes the stage to the file. */
static void flush_titles(struct title_copy *c)
{
    if (!c->ok || !c->staged)
        return;
    pager_lock();
    c->ok = pager_store_changed(c->first + (c->bytes - c->staged) / PAGE, c->stage,
                                c->staged, c->scratch);
    pager_unlock();
    c->staged = 0;
}

/* Appends the string of entry `index`, once. */
static void place_title(struct title_copy *c, uint32_t index)
{
    if (!c->ok || index >= c->count || c->offsets[index] != UNPLACED)
        return;
    int32_t offset = c->entries[index].offset, bytes = c->entries[index].bytes;
    if (offset < 0 || bytes <= 0)
        return;
    if ((uint32_t)offset > c->limit || (uint32_t)bytes > c->limit - (uint32_t)offset ||
        (uint32_t)bytes > c->room - c->bytes) {
        c->ok = 0;
        return;
    }
    c->offsets[index] = c->bytes;
    const uint8_t *from = c->data + offset;
    for (int32_t i = 0; i < bytes; i++) {
        c->stage[c->staged++] = from[i];
        c->bytes++;
        if (c->staged == TITLE_STAGE)
            flush_titles(c);
    }
}

/* Moves the titles to the order of the title list, as StringCache_Compact moves
 * them to the order of their tokens. Titles the list leaves out follow. The
 * tokens stay the same. A later string goes behind StringCache_GetUsedBytes,
 * which the copy never passes. The file keeps the copy of the last start: for
 * the same titles the copy writes nothing. A changed title writes the copy
 * again from its place on. Orders in the copy's area, after an import with too
 * little heap for the sort, make the next start write it again. A failure
 * leaves the titles where they are. */
static void sort_titles(uint8_t *cache, const uint8_t *order)
{
    uint8_t *entries = RV_FIELD(cache, StringCache_entries, uint8_t *);
    uint32_t a = titles.first == pager_areas[AREA_FIRST].first ? AREA_SECOND : AREA_FIRST;
    struct title_copy c = {.count = RV_FIELD(cache, StringCache_entry_count, uint32_t),
                           .first = pager_areas[a].first,
                           .room = pager_areas[a].pages * PAGE,
                           .ok = 1};
    if (!entries || !area_free(a) || RV_FIELD(cache, StringCache_readers, uint32_t))
        return;
    struct string_entry *table = RV_FIELD(entries, HeapBuffer_data, struct string_entry *);
    c.entries = table;
    c.data = RV_FIELD(titles.buffer, HeapBuffer_data, const uint8_t *);
    c.limit = NATIVE_CALL(StringCache_GetUsedBytes)(cache);
    if (c.room > c.limit)
        c.room = c.limit;
    if (c.count > RV_FIELD(entries, HeapBuffer_length, uint32_t) / sizeof *table)
        return;
    c.stage = NATIVE_CALL(Heap_Allocate)(2 * TITLE_STAGE + c.count * 4);
    if (!c.stage)
        return;
    c.scratch = c.stage + TITLE_STAGE;
    c.offsets = (uint32_t *)(c.scratch + TITLE_STAGE);
    for (uint32_t i = 0; i < c.count; i++)
        c.offsets[i] = UNPLACED;
    uint32_t tracks = RV_FIELD(order, MediaOrder_count, uint32_t);
    uint8_t *const *items = (uint8_t *const *)(order + MediaOrder_entries);
    for (uint32_t i = 0; i < tracks; i++) {
        uint8_t *record =
            items[i] ? RV_FIELD(items[i], MediaEntry_song_record, uint8_t *) : NULL;
        if (record)
            place_title(&c, RV_FIELD(record, MediaRecord_title, uint32_t) - 1);
    }
    for (uint32_t i = 0; i < c.count; i++)
        place_title(&c, i);
    flush_titles(&c);
    if (c.ok && c.bytes) {
        pager_lock();
        for (uint32_t i = 0; i < c.count; i++)
            if (c.offsets[i] != UNPLACED)
                table[i].offset = (int32_t)c.offsets[i];
        RV_FIELD(titles.buffer, HeapBuffer_data, uint8_t *) = pager_address(c.first);
        pager_drop(titles.first, titles.first + titles.pages);
        titles.first = c.first;
        pager_unlock();
    } else {
        pager_lock();
        pager_drop(c.first, c.first + pager_areas[a].pages);
        pager_unlock();
    }
    NATIVE_CALL(Heap_Free)(c.stage);
}

/* The import built every list: the titles move to list order, and the orders
 * move. The titles move to the window here when the import left them in a heap
 * block. */
static void imported(uint8_t *owner)
{
    if (!owner)
        return;
    uint8_t *track_data = RV_FIELD(owner, MediaBrowser_track_data, uint8_t *);
    uint8_t *cache = track_data ? track_data + TrackData_title_cache : NULL;
    uint8_t *data = cache ? RV_FIELD(cache, StringCache_data, uint8_t *) : NULL;
    struct MediaList **slot = RV_FIELD(owner, MediaBrowser_library, struct MediaList **);
    struct MediaList *library = slot ? *slot : NULL;
    if (data)
        migrate(data);
    if (!library)
        return;
    /* A library without a stored title order sorts its titles here when all
     * their pages fit in the heap. Beside a play queue of the whole library
     * they seldom fit. */
    uint32_t count = cache ? RV_FIELD(cache, StringCache_entry_count, uint32_t) : 0;
    if (titles.buffer && titles.buffer == data &&
        pager_sort_fits(titles.pages, SORT_BYTES(count))) {
        pager_sort_begin();
        if (!NATIVE_CALL(MediaList_BuildOrderIndex)(library, MediaOrderMode_Title)) {
            const uint8_t *order = RV_FIELD(
                library, MediaList_order_index + MediaOrderMode_Title * 4, uint8_t *);
            if (order)
                sort_titles(cache, order);
        }
        pager_sort_end();
    }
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
