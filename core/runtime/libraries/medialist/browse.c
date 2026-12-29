/* SPDX-License-Identifier: GPL-3.0-only */

/* What a list shows of the library. All of Apple's lists share one browser with one
 * open playlist, one set of kinds and one chosen name per group. Apple's lists fill
 * it as they open. A list opened above a canvas leaves its own there, so the
 * canvas's list keeps a copy and puts it back. */

#include "medialist.h"

/* The groups of the browser, whose chosen rows and names lie in this order. A
 * season has a number for a name. */
enum { GENRE, ARTIST, COMPOSER, ALBUM, PODCAST, ITUNES_U, SERIES, SEASON, GROUPS };

enum { NAMES = SEASON };

struct browse {
    struct browse *next;
    const uint8_t *controller;
    void *list;
    u32 include, exclude, order, built_order;
    int32_t chosen[GROUPS], season, audiobook;
    uint8_t order_flag, compilations, no_compilations;
    uint16_t names[]; /* NAMES counted texts, one after the other */
};
static struct browse *kept;

static int32_t *chosen_row(void *browser, u32 group)
{
    return &RV_FIELD(browser, MediaBrowser_selected_genre, int32_t) + group;
}

static uint16_t *name_filter(void *browser, u32 group)
{
    return &RV_FIELD(browser,
                     MediaBrowser_genre_filter + group * (MediaBrowser_artist_filter -
                                                          MediaBrowser_genre_filter),
                     uint16_t);
}

/* A row number says nothing after the rows were built again: the names count. */
static int same_name(const uint16_t *a, const uint16_t *b)
{
    for (u32 i = 0; i <= a[0]; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}

static struct browse *browse_of(const uint8_t *controller)
{
    struct browse *b = kept;
    while (b && b->controller != controller)
        b = b->next;
    return b;
}

void browse_forget(const void *controller)
{
    for (struct browse **link = &kept; *link; link = &(*link)->next)
        if ((*link)->controller == controller) {
            struct browse *b = *link;
            *link = b->next;
            osos_import_free(b);
            return;
        }
}

void browse_keep(const uint8_t *controller, void *browser)
{
    browse_forget(controller);
    u32 units = 0;
    for (u32 g = 0; g < NAMES; g++)
        units += 1u + *name_filter(browser, g);
    struct browse *b = osos_import_alloc(sizeof *b + units * sizeof *b->names);
    if (!b)
        return;
    b->controller = controller;
    b->list = RV_FIELD(browser, MediaBrowser_list, void *);
    b->include = RV_FIELD(browser, MediaBrowser_include_kinds, u32);
    b->exclude = RV_FIELD(browser, MediaBrowser_exclude_kinds, u32);
    b->order = b->built_order = RV_FIELD(browser, MediaBrowser_order_selector, u32);
    b->order_flag = RV_FIELD(browser, MediaBrowser_order_flag, uint8_t);
    b->compilations = RV_FIELD(browser, MediaBrowser_compilation_albums, uint8_t);
    b->no_compilations = RV_FIELD(browser, MediaBrowser_exclude_compilations, uint8_t);
    b->season = RV_FIELD(browser, MediaBrowser_season_filter, int32_t);
    b->audiobook = NATIVE_CALL(MediaListSelection_GetCurrentRow)(
        NATIVE_CALL(MediaListSelection_GetInstance)());
    for (u32 g = 0; g < GROUPS; g++)
        b->chosen[g] = *chosen_row(browser, g);
    uint16_t *out = b->names;
    for (u32 g = 0; g < NAMES; g++) {
        const uint16_t *name = name_filter(browser, g);
        for (u32 i = 0; i <= name[0]; i++)
            *out++ = name[i];
    }
    b->next = kept;
    kept = b;
}

/* `own` is the group whose rows the list shows, GROUPS for none. A canvas shows it
 * without a chosen row: rows.c takes the choice back where Apple's code can. For the
 * other groups the rows are built again, which reads their unplayed marks anew. */
static int same(const struct browse *b, void *browser, u32 own)
{
    if (RV_FIELD(browser, MediaBrowser_list, void *) != b->list ||
        RV_FIELD(browser, MediaBrowser_include_kinds, u32) != b->include ||
        RV_FIELD(browser, MediaBrowser_exclude_kinds, u32) != b->exclude ||
        RV_FIELD(browser, MediaBrowser_order_selector, u32) != b->built_order ||
        RV_FIELD(browser, MediaBrowser_compilation_albums, uint8_t) !=
            b->compilations ||
        RV_FIELD(browser, MediaBrowser_exclude_compilations, uint8_t) !=
            b->no_compilations ||
        (own != SEASON &&
         RV_FIELD(browser, MediaBrowser_season_filter, int32_t) != b->season))
        return 0;
    const uint16_t *name = b->names;
    for (u32 g = 0; g < NAMES; name += 1u + name[0], g++)
        if (g != own && !same_name(name, name_filter(browser, g)))
            return 0;
    return own == GROUPS || *chosen_row(browser, own) < 0;
}

/* Opens a list on the browser again, which drops every row and choice. */
static void open_list(void *browser, const void *list)
{
    void *owner = NATIVE_CALL(MediaBrowser_GetOwner)(browser);
    void *const *lists = RV_FIELD(owner, MediaBrowser_library, void *const *);
    u32 count = RV_FIELD(owner, MediaBrowser_library_count, u32), i = 0;
    while (i < count && lists[i] != list)
        i++;
    if (i < count) {
        NATIVE_CALL(MediaBrowser_SelectListIndex)(browser, i);
        return;
    }
    /* Podcasts and iTunes U are no lists of the library. The browser holds none for
     * Podcasts. */
    if (!list)
        NATIVE_CALL(MediaBrowser_SelectPodcasts)(browser);
    else
        NATIVE_CALL(MediaBrowser_SelectITunesU)(browser);
    if (RV_FIELD(browser, MediaBrowser_list, const void *) != list) {
        NATIVE_CALL(MediaBrowser_SelectListIndex)(browser, 0); /* the list is gone */
        return;
    }
    NATIVE_CALL(MediaBrowser_ClearPodcasts)(browser);
    NATIVE_CALL(MediaBrowser_ClearITunesU)(browser);
    NATIVE_CALL(MediaBrowser_ClearSeries)(browser);
    NATIVE_CALL(MediaBrowser_ClearSeasons)(browser);
}

int browse_restore(const uint8_t *controller, void *model, u32 selected, void *playlist)
{
    void *browser = RV_FIELD(model, LibraryBrowser_browser, void *);
    const struct browse *b = browse_of(controller);
    if (!b)
        return 0;
    u32 own =
        selected ? (selected - MediaBrowser_selected_genre) / sizeof(int32_t) : GROUPS;
    if (same(b, browser, own))
        return 0;
    /* The rows are built on demand, with what is set here. */
    if (playlist)
        RV_METHOD(model, LibraryBrowser_select_list_method, void (*)(void *, void *))
    (model, playlist);
    else open_list(browser, b->list);
    RV_FIELD(browser, MediaBrowser_include_kinds, u32) = b->include;
    RV_FIELD(browser, MediaBrowser_exclude_kinds, u32) = b->exclude;
    RV_FIELD(browser, MediaBrowser_compilation_albums, uint8_t) = b->compilations;
    RV_FIELD(browser, MediaBrowser_exclude_compilations, uint8_t) = b->no_compilations;
    if (own != SEASON)
        RV_FIELD(browser, MediaBrowser_season_filter, int32_t) = b->season;
    const uint16_t *name = b->names;
    for (u32 g = 0; g < GROUPS; g++) {
        if (g != own)
            *chosen_row(browser, g) = b->chosen[g];
        if (g >= NAMES)
            break;
        uint16_t *filter = name_filter(browser, g);
        for (u32 i = 0; g != own && i <= name[0]; i++)
            filter[i] = name[i];
        name += 1u + name[0];
    }
    NATIVE_CALL(MediaBrowser_InvalidateEntryMatches)(browser);
    return 1;
}

int browse_order(const uint8_t *controller, void *browser)
{
    const struct browse *b = browse_of(controller);
    if (!b)
        return 0;
    RV_FIELD(browser, MediaBrowser_order_selector, u32) = b->order;
    RV_FIELD(browser, MediaBrowser_order_flag, uint8_t) = b->order_flag;
    return 1;
}

void browse_built(const uint8_t *controller, const void *browser)
{
    struct browse *b = browse_of(controller);
    if (b)
        b->built_order = RV_FIELD(browser, MediaBrowser_order_selector, u32);
}

int32_t browse_audiobook(const uint8_t *controller)
{
    const struct browse *b = browse_of(controller);
    return b ? b->audiobook : -1;
}
