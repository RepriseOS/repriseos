/* SPDX-License-Identifier: GPL-3.0-only */

/* ITunesDB_ImportPlaylistDataset adds every mhip of every playlist, the library's
 * own included, through MediaList_AddRecordEntry, which links the entry with
 * MediaList_InvalidateAllOrderCaches over the list's 48 order slots: 1,795
 * instructions per track, 144M for 80,000 tracks at boot, against slots that are
 * all null. Between two adds of one playlist nothing builds an order: the playlist's
 * sorted orders (MHOD 52) and jump tables (MHOD 53) follow its last mhip. So while
 * the playlist pass runs, the first entry of each list invalidates every order as
 * Apple does and later entries invalidate the database order alone. The other
 * callers of MediaList_AddRecordEntry (voice memos, game audio, On-The-Go and Genius
 * restores, the Genius builder, the player, a list-view add) run outside the pass and
 * keep Apple's invalidation. */

#include "internal.h"
#include "memory.h"
#include "../../rvx-sdk/rv_api.h"
#include "../../rvx-sdk/rv_sites.h"
#include "../../rvx-sdk/osos-2.0.5.h"

static uint8_t importing;
static uint8_t *batch_list; /* the list the last added entry went to */

static uint32_t import_playlists(uint32_t reader, const void *next)
{
    batch_list = 0;
    importing = 1;
    uint32_t result = rvx_next(next, reader, 0, 0, 0, 0, 0);
    importing = 0;
    batch_list = 0;
    return result;
}

static void link_imported(uint32_t entry, uint32_t cursor, uint32_t invalidate_all,
                          const void *next)
{
    if (importing) {
        uint8_t *list = RV_FIELD((uint8_t *)entry, MediaEntry_list, uint8_t *);
        if (list == batch_list)
            invalidate_all = 0;
        else
            batch_list = list;
    }
    rvx_next(next, entry, cursor, invalidate_all, 0, 0, 0);
}

/* The gate comes first: the link only batches inside a watched pass. */
static const struct rvx_hook import_hooks[] = {
    {RV_SITE_ITunesDB_ImportPlaylistDataset_call, (u32)import_playlists, 0,
     RV_HOOK_MODE_FILTER, 0},
    {RV_SITE_MediaList_AddRecordEntry_LinkEntryAfterCursor_call, (u32)link_imported, 0,
     RV_HOOK_MODE_FILTER, 0},
};

void rvx_import_bind(void)
{
    if (rvx_bind_core(&import_hooks[0]) == OK)
        rvx_bind_core(&import_hooks[1]);
}
