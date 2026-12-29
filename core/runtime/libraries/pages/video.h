/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "runtime/internal.h"
#include "osos.h"
#include "osos-2.0.5.h"
#include "rv_api.h"

/* Now Playing shows a video on the same screen as a song. The player's item is
 * the chosen one already, its loaded track still the one before. */
static inline int plays_video(void)
{
    struct osos_player *player = osos_player_get();
    struct osos_media_item item;
    if (!player)
        return 0;
    osos_media_item_init(&item);
    osos_player_current_item(player, &item);
    int video = osos_media_item_valid(&item) &&
                (NATIVE_CALL(MediaItem_HasKind8062)((struct MediaItem *)&item) ||
                 RV_FIELD(item.record, MediaRecord_flags_8f, uint8_t) &
                     MediaRecordFlags8F_Video);
    NATIVE_CALL(MediaItem_Destroy)((struct MediaItem *)&item);
    return video;
}
