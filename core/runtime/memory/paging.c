/* SPDX-License-Identifier: GPL-3.0-only */

/* The gate of the library pager (libraries/pager), and the limit on podcast
 * descriptions.
 *
 * The free heap decides what pages. An import on flash storage that leaves
 * less than rvx_library_reserve moves parts of the library to a file, one
 * after another, until the heap has that room. The descriptions go first.
 * The heap is checked before each description, at each growth of the titles
 * and at the end of the import. A library that fits stays in memory, and the
 * pager's code stays on the disk.
 *
 * A string cache grows by a copy: the old and the new block are in the heap
 * at once. Apple's importer ends with an empty library when that fails. The
 * descriptions are the longest strings of a library, and only the details of
 * an episode show them. One that finds no room is left empty here, and the
 * import goes on. On a hard disk, and without the pager's file, descriptions
 * take rvx_description_budget at most, so the tracks behind them fit.
 *
 * A start with Previous held pages too, like the other memory rules. After a
 * crash inside the pager's window the next start loads the library without
 * the pager, once. */

#include "runtime/internal.h"
#include "resident/panic/recovery.h"
#include "memory.h"
#include "rv_api.h"
#include "runtime/hooks/core_sites.h"
#include "osos-2.0.5.h"

/* The data-abort hook of resident/panic/panic.S. */
extern int (*reprise_pager_abort)(uint32_t *frame);

void rvx_pager_abort(int (*handler)(uint32_t *frame))
{
    reprise_pager_abort = handler;
}

/* HeapBuffer_Grow's answer when the heap has no block of the size. */
#define NO_HEAP (-108)
/* A longer description than this may come without a check of the heap. */
#define LONG_DESCRIPTION 0x8000u
/* The largest step of a string cache's growth (StringCache_Insert). */
#define STRING_STEP 0x20000u

/* The music ArtworkDB, which loads before the track list tells the count. */
static uint8_t *artwork;
/* Between the track list's header and the end of the import. */
static uint8_t importing;
/* The list has more than RVX_STORED_ORDER_TRACKS tracks. */
static uint8_t stored_orders;
/* The pager got begin() for this import. */
static uint8_t begun;
/* The last start ended in a data abort inside the pager's window. */
static uint8_t crashed;
static uint32_t description_budget;

void rvx_paging_artwork(void *db)
{
    artwork = db;
}

static uint32_t heap_free(void)
{
    return RV_FIELD(*(void **)ADDR_MainHeap, MainHeap_free_bytes, uint32_t);
}

static int heap_low(void)
{
    return heap_free() < rvx_library_reserve(rvx_flash_disk());
}

/* The pager for this import, or NULL. */
static const struct rvx_pager_calls *open_pager(int load_it)
{
    const struct rvx_pager_calls *pager = rvx_pager_library(load_it);
    if (pager && !begun) {
        begun = 1;
        pager->begin(stored_orders);
    }
    return pager;
}

static void make_room(uint8_t *track_data, int descriptions)
{
    if (crashed || !rvx_flash_disk() || (!descriptions && !heap_low()))
        return;
    const struct rvx_pager_calls *pager = open_pager(1);
    if (pager)
        pager->make_room(track_data, artwork, descriptions);
}

/* ITunesDB_ZeroHeaderTail(header, expected, length) for the track list's
 * header, which the importer has checked and byte-swapped. */
static u32 track_header(u32 header, u32 expected, u32 length, const void *next)
{
    uint32_t tracks =
        length >= expected ? RV_FIELD(header, ITunesDBTrackList_count, uint32_t) : 0;
    int flash = rvx_flash_disk();
    importing = 1;
    begun = 0;
    stored_orders = flash && !crashed && tracks > RVX_STORED_ORDER_TRACKS;
    open_pager(stored_orders);
    description_budget = rvx_description_budget(heap_free(), tracks, flash);
    return rvx_next(next, header, expected, length, 0, 0, 0);
}

static int is_cache(const uint8_t *cache, const char *want)
{
    const char *name = (const char *)cache + StringCache_name;
    while (*want && *name == *want)
        name++, want++;
    return *name == *want;
}

/* HeapBuffer_Grow(field, delta), which StringCache_Insert alone calls. */
static int grow(uint8_t *field, int32_t delta, const void *next)
{
    uint8_t *cache = field - StringCache_data;
    if (importing && field && is_cache(cache, "TrackData::NameCache"))
        make_room(cache - TrackData_title_cache, 0);
    return (int)rvx_next(next, (u32)field, (u32)delta, 0, 0, 0, 0);
}

/* 1 when the heap has a block for the next growth of `bytes` of strings. */
static int growth_fits(uint32_t bytes)
{
    void *block = NATIVE_CALL(Heap_Allocate)(bytes + STRING_STEP);
    if (block)
        NATIVE_CALL(Heap_Free)(block);
    return block != NULL;
}

static uint32_t string_bytes(const uint8_t *cache, int *paged)
{
    const uint8_t *buffer = RV_FIELD(cache, StringCache_data, const uint8_t *);
    *paged = buffer && RV_FIELD(buffer, HeapBuffer_data, uint32_t) - RVX_PAGER_WINDOW <
                           RVX_PAGER_WINDOW_BYTES;
    return buffer ? RV_FIELD(buffer, HeapBuffer_length, uint32_t) : 0;
}

/* Reads past a string as ITunesDB_ImportString does: a header of 16 bytes
 * with the length in its second word, then the string. */
static int skip_string(uint8_t *reader)
{
    uint32_t header[4];
    int status = NATIVE_CALL(ITunesDB_ReadImportBytes)(reader, header, sizeof header);
    if (status)
        return status;
    uint32_t bytes = header[1];
    if (reader[ITunesReader_swapped])
        bytes = __builtin_bswap32(bytes);
    return NATIVE_CALL(ITunesDB_SkipImportBytes)(reader, (int)bytes);
}

/* ITunesDB_ImportCachedString(reader, encoding, type, cache, token,
 * glyph_field, collect) for a description and a few short strings. */
static int cached_string(uint8_t *reader, u32 encoding, u32 type, uint8_t *cache,
                         const void *next, uint32_t *token, u32 glyph_field)
{
    if (!is_cache(cache, "TrackData::DescriptionCache"))
        return (int)rvx_next(next, (u32)reader, encoding, type, (u32)cache, (u32)token,
                             glyph_field);
    int paged;
    uint32_t bytes = string_bytes(cache, &paged);
    if (!paged) {
        int over = bytes > description_budget;
        if (RV_FIELD(cache, StringCache_free_bytes, uint32_t) < LONG_DESCRIPTION)
            over |= !growth_fits(bytes);
        make_room(cache - TrackData_description_cache, over);
        string_bytes(cache, &paged);
        if (!paged && bytes > description_budget) {
            *token = 0;
            return skip_string(reader);
        }
    }
    int status = (int)rvx_next(next, (u32)reader, encoding, type, (u32)cache,
                               (u32)token, glyph_field);
    /* The string is read when the cache looks for room. */
    if (status != NO_HEAP)
        return status;
    *token = 0;
    return 0;
}

void rvx_paging_imported(uint8_t *owner)
{
    int low = heap_low() && rvx_flash_disk() && !crashed;
    const struct rvx_pager_calls *pager = importing ? open_pager(low) : NULL;
    importing = 0;
    if (pager)
        pager->imported(owner, artwork);
}

static u32 destroy_artwork(u32 db, const void *next)
{
    u32 result = rvx_next(next, db, 0, 0, 0, 0, 0);
    if ((uint8_t *)db == artwork) {
        artwork = NULL;
        const struct rvx_pager_calls *pager = rvx_pager_library(0);
        if (pager)
            pager->artwork_gone();
    }
    return result;
}

RVX_BOOT_DATA static const struct rvx_hook hooks[] = {
    {RV_CORE_SITE_ITunesDB_TrackHeader_call, (u32)track_header, 0, RV_HOOK_MODE_FILTER,
     0},
    {RV_CORE_SITE_Library_DestroyArtwork_call, (u32)destroy_artwork, 0,
     RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_ITunesDB_ImportTrackDataset_ImportCachedString_call,
     (u32)cached_string, 0, RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_HeapBuffer_Grow_entry, (u32)grow, 0, RV_HOOK_MODE_FILTER, 0},
};

RVX_BOOT void rvx_paging_bind(void)
{
    const volatile struct panic_frame *frame = &REPRISE_CRASH_RECORD->frame;
    crashed = reprise_recovery_valid() && frame->type == PANIC_DATA_ABORT &&
              frame->dfar - RVX_PAGER_WINDOW < RVX_PAGER_WINDOW_BYTES;
    for (uint32_t i = 0; i < sizeof hooks / sizeof hooks[0]; i++)
        if (rvx_bind_core(&hooks[i]) != OK)
            return;
}
