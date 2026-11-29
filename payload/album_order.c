/* SPDX-License-Identifier: GPL-3.0-only */

/*
 * Keep same-named albums apart in the album order.
 *
 * Apple sorts a library order by a list of 64-bit field masks
 * (MediaList_GetOrderSortFields, 0x080da038 -> 0x080cdb14). Order 7, the
 * album order, compares album (0x2), then disc (bit 32, record +0x88) and
 * track (0x200, +0x84), and only then album artist (0x08000000, falling back
 * to the artist). Two albums with the same title therefore interleave track
 * by track: ALIVE track 1 of one artist, track 1 of the other, track 2 ...,
 * and the album list, which groups runs of one album, shows an entry per
 * track. iTunes never hit this because it writes its own album index; we let
 * the firmware sort (its binary searches need its own collation).
 *
 * Compare album artist straight after the album. Entries are (low, high)
 * word pairs at 0x083ea7f8, ending in (0, 0).
 */

#include "album_artist.h"
#include "patch.h"

PATCH_WORD(0x083ea800, 0x00000000u, 0x08000000u); /* 2nd: album artist */
PATCH_WORD(0x083ea804, 0x00000001u, 0x00000000u);
PATCH_WORD(0x083ea808, 0x00000200u, 0x00000000u); /* 3rd: disc */
PATCH_WORD(0x083ea80c, 0x00000000u, 0x00000001u);
PATCH_WORD(0x083ea810, 0x08000000u, 0x00000200u); /* 4th: track */

/* Field 0x08000000 reads the record's native album artist (+0x30), which
 * 2.0.5 never fills: it discards mhod 22, so every comparison fell back to
 * the track artist. A compilation would then sort by artist inside the album.
 * In the comparator (SongRecord_CompareField, 0x0803a63c) read the album
 * artist that album_artist.c keeps instead, from the same Artist cache
 * (TrackData +0x118) the artist getter uses, falling back as before. */
#define ALBUM_ARTIST_GETTER 0x0804aa10
#define STRING_CACHE_GET 0x08093598 /* (cache, token, &text, &bytes) */

PATCH_ARM __attribute__((aligned(4))) void
cfw_album_order_album_artist(struct osos_media_record *record, void *text, uint32_t *units)
{
    uint32_t token = cfw_album_artist_token(record);
    if (!token) {
        ((void (*)(struct osos_media_record *, void *, uint32_t *))ALBUM_ARTIST_GETTER)(
            record, text, units);
        return;
    }
    ((void (*)(void *, uint32_t, void *, uint32_t *))STRING_CACHE_GET)(
        *(uint8_t **)record + OSOS_TRACKDATA_ARTIST_CACHE_OFFSET, token, text, units);
    if (units)
        *units >>= 1; /* bytes to UTF-16 units, as the native getters do */
}

PATCH_CALL_WORD(0x0803a848, 0xeb004070u, cfw_album_order_album_artist); /* record a */
PATCH_CALL_WORD(0x0803a858, 0xeb00406cu, cfw_album_order_album_artist); /* record b */
