/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "runtime/internal.h"
#include "events.h"

/* tracks.c: times what is heard of a track and hands its record to
 * events_feed_track when it ends. */
void tracks_start(void);
void tracks_observe(void *player);
u32 tracks_skip(void *track, u32 position_ms, const void *next);
u32 tracks_release(void *track, u32 position_ms, const void *next);
u32 tracks_advance(void *player, u32 index, u32 flags, const void *next);
u32 tracks_event(void *player, u32 event, const void *next);
u32 tracks_complete(void *track, const void *next);
