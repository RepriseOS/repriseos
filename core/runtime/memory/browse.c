/* SPDX-License-Identifier: GPL-3.0-only */

/* The Search service keeps a browser of its own with every song, artist and album of
 * the library, filled at boot, at the disk mode reload and after a row action.
 * SearchController_Activate resets and refills it on every open, so its arrays go after
 * SearchService_Prepare and when Search is left. A screen pushed over Search (an album
 * or artist from the results) reads the selection the row action made in that browser,
 * so a push keeps it. MediaBrowser_SelectListIndex empties the artist and album rows of
 * a browser and keeps their storage, which has the size of the longest list shown;
 * empty storage is freed, which leaves the vectors as a fresh browser has them. The
 * root browser keeps its album storage: LibraryBrowser_GetOwnerAlbumArtwork reads it by
 * the model's own album count. SearchService_Create resets the browser and calls
 * SearchService_Prepare, whose own reset repeats it on the same browser:
 * SelectListIndex(0), the state change and the four model calls (vtable +0xf0, songs,
 * artists, albums). Prepare's text reset, its busy wait and the emptying of the result
 * list run between the two and read neither the browser nor the state. Create's reset
 * is skipped; its result is unused. */

#include "runtime/internal.h"
#include "memory.h"
#include "resident/patch.h"
#include "rv_api.h"
#include "runtime/hooks/core_sites.h"
#include "osos-2.0.5.h"

static uint8_t search_shown;

static void free_rows(uint8_t *browser, uint32_t begin_field, uint32_t end_field,
                      uint32_t capacity_field)
{
    uint8_t *begin = RV_FIELD(browser, begin_field, uint8_t *);
    if (!begin || RV_FIELD(browser, end_field, uint8_t *) != begin)
        return;
    RV_FIELD(browser, begin_field, uint8_t *) = 0;
    RV_FIELD(browser, end_field, uint8_t *) = 0;
    RV_FIELD(browser, capacity_field, uint8_t *) = 0;
    NATIVE_CALL(Runtime_OperatorDelete)(begin);
}

static uint32_t select_list(uint32_t browser, uint32_t index, const void *next)
{
    uint32_t result = rvx_next(next, browser, index, 0, 0, 0, 0);
    uint8_t *service = *(void **)ADDR_SearchService_Instance;
    /* The search helper reads names from these rows while a query runs. */
    if (!browser || (service && NATIVE_CALL(SearchService_IsBusy)(service)))
        return result;
    free_rows((uint8_t *)browser, MediaBrowser_artists, MediaBrowser_artists_end,
              MediaBrowser_artists_capacity);
    /* The root browser is its own owner. */
    if (NATIVE_CALL(MediaBrowser_GetOwner)((void *)browser) != (void *)browser)
        free_rows((uint8_t *)browser, MediaBrowser_albums, MediaBrowser_albums_end,
                  MediaBrowser_albums_capacity);
    return result;
}

/* A running query reads the arrays. SearchService_Prepare waits for the helper before
 * it fills them, so the service is idle after it. SearchController_Deactivate only asks
 * the helper to stop, which marks the service busy until the helper has run: at once
 * when it is idle, within 300 names of a query. The wait for that is short. A service
 * that stays busy keeps its arrays until the next Prepare or the next time Search is
 * left. */
enum { STOP_WAIT_MS = 20 };

static void release_search(void)
{
    uint8_t *service = *(void **)ADDR_SearchService_Instance;
    if (!service || search_shown)
        return;
    for (u32 waited = 0; NATIVE_CALL(SearchService_IsBusy)(service); waited++) {
        if (waited == STOP_WAIT_MS)
            return;
        NATIVE_CALL(Scheduler_YieldOrDelay)(1);
    }
    uint8_t *model =
        NATIVE_CALL(LibraryModelRef_Get)(service + SearchService_library_browser);
    uint8_t *browser = model ? RV_FIELD(model, LibraryBrowser_browser, uint8_t *) : 0;
    if (browser)
        NATIVE_CALL(MediaBrowser_SelectListIndex)(browser, 0);
}

/* ARM, because SearchService_ResetBrowser ends in a function that returns to ARM code
 * only. */
PATCH_ARM void rvx_search_shows(int shows)
{
    void *service = *(void **)ADDR_SearchService_Instance;
    search_shown = (uint8_t)shows;
    if (shows) {
        NATIVE_CALL(SearchService_ResetBrowser)(service);
        return;
    }
    NATIVE_CALL(SearchService_RequestStop)(service);
    release_search();
}

static void create_reset(uint32_t service, const void *next)
{
    (void)service;
    (void)next;
}

static void prepare(uint32_t service, const void *next)
{
    rvx_next(next, service, 0, 0, 0, 0, 0);
    /* The rows on show have numbers of the library before. */
    if (search_shown)
        NATIVE_CALL(SearchService_PublishResults)((void *)service);
    release_search();
}

static void activate_reset(uint32_t service, const void *next)
{
    search_shown = 1;
    rvx_next(next, service, 0, 0, 0, 0, 0);
}

/* leaving == 0 is a push of another screen over Search: the browser stays. */
static uint32_t deactivate(uint32_t controller, uint32_t leaving, const void *next)
{
    uint32_t result = rvx_next(next, controller, leaving, 0, 0, 0, 0);
    if (leaving) {
        search_shown = 0;
        release_search();
    }
    return result;
}

RVX_BOOT_DATA static const struct rvx_hook select_hook = {
    RV_CORE_SITE_MediaBrowser_SelectListIndex_entry, (u32)select_list, 0,
    RV_HOOK_MODE_FILTER, 0};
RVX_BOOT_DATA static const struct rvx_hook create_hook = {
    RV_CORE_SITE_SearchService_ResetBrowser_Create_call, (u32)create_reset, 0,
    RV_HOOK_MODE_REPLACE, 0};

/* The shown flag comes first: a release only runs once Activate is watched. */
RVX_BOOT_DATA static const struct rvx_hook search_hooks[] = {
    {RV_CORE_SITE_SearchController_Activate_ResetBrowser_call, (u32)activate_reset, 0,
     RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_SearchController_Deactivate_entry, (u32)deactivate, 0,
     RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_SearchService_Prepare_entry, (u32)prepare, 0, RV_HOOK_MODE_FILTER, 0},
};

RVX_BOOT void rvx_browse_bind(void)
{
    rvx_bind_core(&select_hook);
    rvx_bind_core(&create_hook);
    if (rvx_bind_core(&search_hooks[0]) != OK)
        return;
    for (uint32_t i = 1; i < sizeof search_hooks / sizeof search_hooks[0]; i++)
        rvx_bind_core(&search_hooks[i]);
}
