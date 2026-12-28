/* SPDX-License-Identifier: GPL-3.0-only */
#include "osos-2.0.5.h"
#include "resident/patch.h"

/* The grouped browser compares each track's name with a copy of the previous
 * group name. The caller has already checked their lengths. Preserve native
 * collation for distinct spellings and its lazy initialization on first use. */
PATCH_ARM int reprise_compare_group_name(void *context, const uint16_t *previous,
                                         uint32_t units, const uint16_t *current,
                                         uint32_t current_units)
{
    if (*(volatile uint32_t *)ADDR_SongText_CompareOptions) {
        uint32_t i = 0;
        while (i < units && previous[i] == current[i])
            i++;
        if (i == units)
            return 0;
    }
    return ((__typeof__(&SongText_CompareUtf16))ADDR_SongText_CompareUtf16)(
        context, previous, units, current, current_units);
}

PATCH_CALL(SITE_MediaBrowser_BuildGroupedValues_CompareUtf16_call,
           ADDR_SongText_CompareUtf16, reprise_compare_group_name);

/* These branches in MediaBrowser_EvaluateEntryFilters follow an empty filter.
 * The match bits are still the ones the preceding predicate tested. Continue
 * at the next predicate's field read, retaining its native comparison hook. */
#define BEQ_WORD(site, target) (0x0a000000u | (((target) - (site) - 8u) >> 2))
#define EMPTY_FILTER(site, previous, next)                                             \
    PATCH_WORD(site, BEQ_WORD(site, previous), BEQ_WORD(site, next))

EMPTY_FILTER(SITE_MediaBrowser_GenreFilterEmptyBranch_word, SITE_MediaBrowser_ArtistFilter_state, SITE_MediaBrowser_ArtistFilter_field); /* genre to artist */
EMPTY_FILTER(SITE_MediaBrowser_ArtistFilterEmptyBranch_word, SITE_MediaBrowser_ComposerFilter_state, SITE_MediaBrowser_ComposerFilter_field); /* artist to composer */
EMPTY_FILTER(SITE_MediaBrowser_ComposerFilterEmptyBranch_word, SITE_MediaBrowser_AlbumFilter_state, SITE_MediaBrowser_AlbumFilter_field); /* composer to album */
EMPTY_FILTER(SITE_MediaBrowser_AlbumFilterEmptyBranch_word, SITE_MediaBrowser_CompilationAlbums_state, SITE_MediaBrowser_CompilationAlbums_field); /* album to compilations */
EMPTY_FILTER(SITE_MediaBrowser_CompilationAlbumsEmptyBranch_word, SITE_MediaBrowser_ExcludeCompilations_state, SITE_MediaBrowser_ExcludeCompilations_field); /* include to exclude compilations */
EMPTY_FILTER(SITE_MediaBrowser_PodcastListBranch_word, SITE_MediaBrowser_ITunesUList_state, SITE_MediaBrowser_ITunesUList_field); /* podcast to second group kind */
EMPTY_FILTER(SITE_MediaBrowser_PodcastGroupFilterEmptyBranch_word, SITE_MediaBrowser_IncludeKinds_state, SITE_MediaBrowser_IncludeKinds_field); /* empty podcast group */
EMPTY_FILTER(SITE_MediaBrowser_ITunesUGroupFilterEmptyBranch_word, SITE_MediaBrowser_IncludeKinds_state, SITE_MediaBrowser_IncludeKinds_field); /* empty second group */
EMPTY_FILTER(SITE_MediaBrowser_IncludeKindsEmptyBranch_word, SITE_MediaBrowser_ExcludeKinds_state, SITE_MediaBrowser_ExcludeKinds_field); /* include to exclude media kinds */
EMPTY_FILTER(SITE_MediaBrowser_ExcludeKindsEmptyBranch_word, SITE_MediaBrowser_SeriesNameFilter_state, SITE_MediaBrowser_SeriesNameFilter_field); /* excluded kinds to series */
EMPTY_FILTER(SITE_MediaBrowser_SeriesNameFilterEmptyBranch_word, SITE_MediaBrowser_SeasonFilter_state, SITE_MediaBrowser_SeasonFilter_field); /* series to season */

/* The cache hit already has the two match bits in r0. */
PATCH_WORD(SITE_MediaBrowser_CachedStateBranch_word, 0x1a000105, 0x1a000108);
