/* SPDX-License-Identifier: GPL-3.0-only */

#pragma once
#include "runtime/internal.h"
#include "osos.h"
#include "resident/cfw.h"
#include "osos-2.0.5.h"
#include "rv_api.h"

/* selection->value: an enum rv_media_list, with LIST_STOCK when `owner` is the
 * MediaListController_model of the Apple list a screen opened in place of. */
enum { LIST_STOCK = 0x100, LIST_MASK = 0xff };

static inline u32 list_kind(const struct rv_media_selection *selection)
{
    return selection->value & LIST_MASK;
}

/* That Apple list, NULL for a selection of rv_media_selection_model. */
static inline uint8_t *list_controller(const struct rv_media_selection *selection)
{
    return selection->value & LIST_STOCK
               ? (uint8_t *)selection->owner - MediaListController_model
               : NULL;
}

/* A selection of this library: enough of it is there and `get` is its own. */
int list_valid(const struct rv_media_selection *selection);

/* What Apple's layouts do with the list `controller` before it opens: its title,
 * the kinds of Playlists, the playlist that is open. */
void rows_opened(u32 list, uint8_t *controller);
/* Selects the list on Apple's browser and in the shared MediaListSelection again,
 * where the screens above it left their own. RV_OK or RV_NOT_FOUND. */
int rows_prepare(const struct rv_media_selection *selection);
/* rows_prepare for the canvas on top. Any other one reads the list while it is the last
 * that was prepared, else RV_CONFLICT. */
int rows_ready(const struct rv_media_selection *selection);
/* The rows Apple shows; those before the first of the model. After rows_prepare. */
u32 rows_count(const struct rv_media_selection *selection);
int32_t rows_leading(const struct rv_media_selection *selection);

/* Whether On-The-Go is the playlist that is open on the model. */
int rows_on_the_go(void *model);
/* The number of songs of the playlist that is open on the model. */
u32 rows_songs(void *model);

/* The rows above the songs of On-The-Go. */
enum rows_action { ROWS_ACTION_NONE, ROWS_SAVE, ROWS_CLEAR };
enum rows_action rows_action(const struct rv_media_selection *selection, u32 index);
const char *rows_action_title(enum rows_action);
