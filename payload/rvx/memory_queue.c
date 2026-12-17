/* SPDX-License-Identifier: GPL-3.0-only */

/* Playing from a list copies every track of it into a new playback list. Each copied
 * entry is linked with MediaList_InvalidateAllOrderCaches over the list's 48 order
 * slots, the playlist-membership change of its record is posted to every list of the
 * library, and Notify_AddListItem is posted to the new list: about 3,600 instructions
 * per track, 1.9 s for 80,000 tracks on the iPod. Nothing reads the new list while it
 * fills, its two receivers ignore Notify_AddListItem, and the membership post leaves
 * the same state whichever record it names. So when the list is the empty one made by
 * MediaPlayer_CreatePlaybackList for a play or a rebuild, the first track does all of
 * it, later entries are linked with the database order's invalidation alone and post
 * nothing, and the copy ends with one invalidation of every order. */

#include "internal.h"
#include "memory.h"
#include "../../rvx-sdk/rv_api.h"
#include "../../rvx-sdk/rv_sites.h"
#include "../../rvx-sdk/osos-2.0.5.h"

static uint8_t *fresh_list; /* empty, made for a play or a rebuild */
static uint8_t *batch_list; /* being filled by MediaBrowser_CopyMatchingEntries */
static uint8_t batch_linked;
static uint8_t batch_posted;

static uint32_t create_playback_list(uint32_t player, uint32_t context, uint32_t out,
                                     const void *next)
{
    uint32_t result = rvx_next(next, player, context, out, 0, 0, 0);
    fresh_list = result || !out ? 0 : *(uint8_t **)out;
    return result;
}

static uint32_t copy_entry(uint32_t entry, uint32_t destination, uint32_t cursor,
                           uint32_t flags, const void *next)
{
    uint8_t *list = (uint8_t *)destination;
    uint8_t *fresh = fresh_list;
    fresh_list = 0;
    if (list && list == fresh) {
        uint8_t *root = RV_FIELD(list, MediaList_root, uint8_t *);
        if (root && !RV_FIELD(root, MediaEntry_group_first, void *)) {
            batch_list = list;
            batch_linked = 0;
            batch_posted = 0;
        }
    }
    return rvx_next(next, entry, destination, cursor, flags, 0, 0);
}

/* A link outside a batch consumes the mark: MediaBrowser_CopyMatchingEntry's single
 * copy links the fresh list through MediaList_CopyEntryTree alone. */
static void link_entry(uint32_t entry, uint32_t cursor, uint32_t invalidate_all,
                       const void *next)
{
    fresh_list = 0;
    if (batch_list &&
        RV_FIELD((uint8_t *)entry, MediaEntry_list, uint8_t *) == batch_list) {
        if (batch_linked)
            invalidate_all = 0;
        else if (NATIVE_CALL(MediaEntry_GetRecord)((struct MediaEntry *)entry))
            batch_linked = 1;
    }
    rvx_next(next, entry, cursor, invalidate_all, 0, 0, 0);
}

static void post_added(uint32_t notifier, uint32_t code, uint32_t a, uint32_t b,
                       const void *next, uint32_t c)
{
    if (batch_list && (uint8_t *)notifier == batch_list + MediaList_notifier) {
        if (batch_posted)
            return;
        batch_posted = 1;
    }
    rvx_next(next, notifier, code, a, b, c, 0);
}

static uint32_t copy_done(uint32_t caches, const void *next)
{
    fresh_list = 0;
    if (batch_list) {
        NATIVE_CALL(MediaList_InvalidateAllOrderCaches)((struct MediaList *)batch_list);
        batch_list = 0;
        batch_linked = 0;
        batch_posted = 0;
    }
    return rvx_next(next, caches, 0, 0, 0, 0, 0);
}

static void destroy_list(uint32_t list, uint32_t flags, const void *next)
{
    if ((uint8_t *)list == fresh_list)
        fresh_list = 0;
    if ((uint8_t *)list == batch_list)
        batch_list = 0;
    rvx_next(next, list, flags, 0, 0, 0, 0);
}

/* The copy's end and the list teardown come first: a batch is only started where it
 * also ends. */
static const struct rvx_hook queue_hooks[] = {
    {RV_SITE_MediaBrowser_CopyMatchingEntries_ReleaseStringCaches_branch,
     (u32)copy_done, 0, RV_HOOK_MODE_FILTER, 0},
    {RV_SITE_MediaList_Destroy_entry, (u32)destroy_list, 0, RV_HOOK_MODE_FILTER, 0},
    {RV_SITE_MediaList_CopyEntryTree_LinkEntryAfterCursor_call, (u32)link_entry, 0,
     RV_HOOK_MODE_FILTER, 0},
    {RV_SITE_MediaList_CopyEntryTree_Notifier_Post_call, (u32)post_added, 0,
     RV_HOOK_MODE_FILTER, 0},
    {RV_SITE_MediaBrowser_CopyMatchingEntries_CopyEntryAtPosition_call, (u32)copy_entry,
     0, RV_HOOK_MODE_FILTER, 0},
    {RV_SITE_MediaPlayer_PlayBrowserSelection_CreatePlaybackList_call,
     (u32)create_playback_list, 0, RV_HOOK_MODE_FILTER, 0},
    {RV_SITE_MediaPlayer_RebuildPlaybackListFromBrowser_CreatePlaybackList_call,
     (u32)create_playback_list, 0, RV_HOOK_MODE_FILTER, 0},
};

void rvx_queue_bind(void)
{
    for (uint32_t i = 0; i < 5; i++)
        if (rvx_bind_core(&queue_hooks[i]) != OK)
            return;
    rvx_bind_core(&queue_hooks[5]);
    rvx_bind_core(&queue_hooks[6]);
}
