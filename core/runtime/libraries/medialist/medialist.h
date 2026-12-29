/* SPDX-License-Identifier: GPL-3.0-only */

#pragma once
#include "runtime/internal.h"
#include "osos.h"
#include "resident/string_equal.h"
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

/* The screen and the layout Apple's own menus open each list on, and where its
 * controller keeps the definition. The layout is 0 for a list that only opens in
 * place of Apple's, which gives its own. */
struct list_kind {
    u32 screen, layout;
    uint16_t definition;
    uint8_t flags;
};

enum {
    LIST_ITEMS = 1, /* the rows are media items */
    /* The builder of the context menu reads the row from the selection too, as the
     * list on screen counts it. */
    LIST_COUNTS_SHOWN = 2,
    /* The list's own method chooses the row on the browser and opens nothing. The row's
     * event opens the next list. */
    LIST_EVENT = 4,
    /* The list's methods take the row as it shows, with the rows above the songs. */
    LIST_VISIBLE_ROWS = 8,
};
extern const struct list_kind list_kinds[]; /* by enum rv_media_list */

/* A controller keeps the id of its layout behind the definition. */
enum {
    LIST_LAYOUT = NestedPlaylistsScreenController_layout -
                  NestedPlaylistsScreenController_screen_definition
};

/* A playlist of songs or videos, or a folder of such. */
static inline int list_contents(u32 list)
{
    return list == RV_MEDIA_LIST_PLAYLIST_CONTENTS ||
           list == RV_MEDIA_LIST_VIDEO_PLAYLIST_CONTENTS;
}

/* Songs and episodes are media items, and so are the rows of a playlist. The
 * selection of the chapters stands for their audiobook. */
static inline int list_items(u32 list)
{
    return (list_kinds[list].flags & LIST_ITEMS) || list_contents(list) ||
           list == RV_MEDIA_LIST_AUDIOBOOK_CHAPTERS;
}

/* A selection of this library: enough of it is there and `get` is its own. */
int list_valid(const struct rv_media_selection *selection);

/* What Apple's layouts do with the list `controller` before it opens: its title,
 * the kinds of Playlists, the playlist that is open. */
void rows_opened(u32 list, uint8_t *controller);
/* The list `controller` closed or never opened. */
void rows_closed(const void *controller);
/* Selects the list on Apple's browser and in the shared MediaListSelection again,
 * where the screens above it left their own. RV_OK or RV_NOT_FOUND. */
int rows_prepare(const struct rv_media_selection *selection);
/* rows_prepare for the canvas on top. Any other one reads the list while it is the last
 * that was prepared, else RV_CONFLICT. */
int rows_ready(const struct rv_media_selection *selection);
/* The rows Apple shows; those before the first of the model. After rows_prepare. */
u32 rows_count(const struct rv_media_selection *selection);
int32_t rows_leading(const struct rv_media_selection *selection);

/* What the list `controller` shows of the library on the shared browser. browse_keep
 * copies it as the list opens; without memory for it the list has no copy.
 * browse_restore puts it back and returns 1 where a screen above left something
 * else. `selected` is the browser's field for the chosen row of the list's own group,
 * 0 for none. `playlist` is the MediaListView of an open playlist, NULL for any other
 * list. browse_order puts back the order of the rows, 0 without a copy. Building the
 * albums can set another order: browse_built notes the one the built rows leave. */
void browse_keep(const uint8_t *controller, void *browser);
void browse_forget(const void *controller);
int browse_restore(const uint8_t *controller, void *model, u32 selected,
                   void *playlist);
int browse_order(const uint8_t *controller, void *browser);
void browse_built(const uint8_t *controller, const void *browser);
/* The row of the audiobook whose chapters the list shows, -1 without a copy. */
int32_t browse_audiobook(const uint8_t *controller);

/* Whether On-The-Go is the playlist that is open on the model. */
int rows_on_the_go(void *model);
/* The number of songs of the playlist that is open on the model. */
u32 rows_songs(void *model);

/* The item of row `row` of the model, 0 for the first song of a list. */
void rows_item(u32 list, void *model, int32_t row, struct osos_media_item *item);
/* What was read of the lists counts no more. */
void rows_changed(void);
/* Apple's Playlists `controller` does what it does as it opens. That saves On-The-Go or
 * the Genius playlist after Save Playlist. */
void rows_enter_playlists(uint8_t *controller);

/* The rows above the songs of On-The-Go, of a Genius playlist and above the chapters of
 * an audiobook. */
enum rows_action {
    ROWS_ACTION_NONE,
    ROWS_SAVE,
    ROWS_CLEAR,
    ROWS_RESUME,
    ROWS_REFRESH,
    ROWS_SAVE_GENIUS,
};
enum rows_action rows_action(const struct rv_media_selection *selection, u32 index);
const char *rows_action_title(enum rows_action);
