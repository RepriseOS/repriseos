/* SPDX-License-Identifier: GPL-3.0-only */

/* The Search service keeps a browser of its own with every song, artist and album of
 * the library (1.6 MB at 100,000 tracks), filled at boot, at the disk mode reload and
 * after a row action. SearchController_Activate resets and refills it on every open,
 * so its arrays go after SearchService_Prepare and when Search is left. A screen
 * pushed over Search (an album or artist from the results) reads the selection the
 * row action made in that browser, so a push keeps it. MediaBrowser_SelectListIndex
 * empties the artist and album rows of a browser and keeps their storage (418 KB at
 * 100,000 tracks in the Music screens' browser); empty storage is freed, which leaves
 * the vectors as a fresh browser has them. The root browser keeps its album storage:
 * LibraryBrowser_GetOwnerAlbumArtwork reads it by the model's own album count.
 * SearchService_Create resets the browser and calls SearchService_Prepare, whose
 * own reset repeats it on the same browser: SelectListIndex(0), the state change and
 * the four model calls (vtable +0xf0, songs, artists, albums; 552M instructions at
 * boot with 80,000 tracks). Prepare's text reset, busy wait and lock run between the
 * two and read neither the browser nor the state. Create's reset is skipped; its
 * result is unused. */

#include "internal.h"
#include "memory.h"
#include "../../rvx-sdk/rv_api.h"
#include "../../rvx-sdk/rv_sites.h"
#include "../../rvx-sdk/osos-2.0.5.h"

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
    if (!browser)
        return result;
    free_rows((uint8_t *)browser, MediaBrowser_artists, MediaBrowser_artists_end,
              MediaBrowser_artists_capacity);
    /* The root browser is its own owner. */
    if (NATIVE_CALL(MediaBrowser_GetOwner)((void *)browser) != (void *)browser)
        free_rows((uint8_t *)browser, MediaBrowser_albums, MediaBrowser_albums_end,
                  MediaBrowser_albums_capacity);
    return result;
}

/* A running query reads the arrays. Both callers run after Apple's stop request to the
 * search helper (SearchController_Deactivate when leaving, SearchService_Prepare), which
 * keeps the service busy until the helper has finished, so the release waits as
 * SearchService_Prepare does. */
static void release_search(void)
{
    uint8_t *service = *(void **)ADDR_SearchService_Instance;
    if (!service || search_shown)
        return;
    while (NATIVE_CALL(SearchService_IsBusy)(service))
        NATIVE_CALL(Scheduler_YieldOrDelay)(100);
    if (search_shown)
        return;
    uint8_t *model =
        NATIVE_CALL(LibraryModelRef_Get)(service + SearchService_library_browser);
    uint8_t *browser = model ? RV_FIELD(model, LibraryBrowser_browser, uint8_t *) : 0;
    if (browser)
        NATIVE_CALL(MediaBrowser_SelectListIndex)(browser, 0);
}

static void create_reset(uint32_t service, const void *next)
{
    (void)service;
    (void)next;
}

static void prepare(uint32_t service, const void *next)
{
    rvx_next(next, service, 0, 0, 0, 0, 0);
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

static const struct rvx_hook select_hook = {RV_SITE_MediaBrowser_SelectListIndex_entry,
                                            (u32)select_list, 0, RV_HOOK_MODE_FILTER,
                                            0};
static const struct rvx_hook create_hook = {
    RV_SITE_SearchService_ResetBrowser_Create_call, (u32)create_reset, 0,
    RV_HOOK_MODE_REPLACE, 0};

/* The shown flag comes first: a release only runs once Activate is watched. */
static const struct rvx_hook search_hooks[] = {
    {RV_SITE_SearchController_Activate_ResetBrowser_call, (u32)activate_reset, 0,
     RV_HOOK_MODE_FILTER, 0},
    {RV_SITE_SearchController_Deactivate_entry, (u32)deactivate, 0, RV_HOOK_MODE_FILTER,
     0},
    {RV_SITE_SearchService_Prepare_entry, (u32)prepare, 0, RV_HOOK_MODE_FILTER, 0},
};

void rvx_browse_bind(void)
{
    rvx_bind_core(&select_hook);
    rvx_bind_core(&create_hook);
    if (rvx_bind_core(&search_hooks[0]) != OK)
        return;
    for (uint32_t i = 1; i < sizeof search_hooks / sizeof search_hooks[0]; i++)
        rvx_bind_core(&search_hooks[i]);
}
