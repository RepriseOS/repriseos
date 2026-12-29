/* SPDX-License-Identifier: GPL-3.0-only */

/* The gate of the library pager (libraries/pager). A library of more than
 * RVX_PAGER_TRACKS tracks on flash storage keeps its title strings,
 * large orders and thumbnail records in a file. Without the pager such a
 * library runs out of heap when it plays. A smaller library and a
 * hard disk load as before, and the pager's code stays on the disk.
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

/* The music ArtworkDB, which loads before the track list tells the count. */
static uint8_t *artwork;
static uint8_t paging;
/* The last start ended in a data abort inside the pager's window. */
static uint8_t crashed;

void rvx_paging_artwork(void *db)
{
    artwork = db;
}

/* ITunesDB_ZeroHeaderTail(header, expected, length) for the track list's
 * header, which the importer has checked and byte-swapped. */
static u32 track_header(u32 header, u32 expected, u32 length, const void *next)
{
    int on = length >= expected && !crashed &&
             rvx_page_library(RV_FIELD(header, ITunesDBTrackList_count, uint32_t),
                              rvx_flash_disk());
    const struct rvx_pager_calls *pager = rvx_pager_library(on);
    paging = pager && pager->begin(on, artwork);
    return rvx_next(next, header, expected, length, 0, 0, 0);
}

void rvx_paging_imported(uint8_t *owner)
{
    const struct rvx_pager_calls *pager = paging ? rvx_pager_library(0) : NULL;
    if (pager)
        pager->imported(owner);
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
};

RVX_BOOT void rvx_paging_bind(void)
{
    const volatile struct panic_frame *frame = &REPRISE_CRASH_RECORD->frame;
    crashed = reprise_recovery_valid() && frame->type == PANIC_DATA_ABORT &&
              frame->dfar - RVX_PAGER_WINDOW < RVX_PAGER_WINDOW_BYTES;
    if (rvx_bind_core(&hooks[0]) == OK)
        rvx_bind_core(&hooks[1]);
}
