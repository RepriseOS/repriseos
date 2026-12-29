/* SPDX-License-Identifier: GPL-3.0-only */
/* What a long-press menu opened on, as ctx->selection: one item, or the songs of an
 * album or artist. */

#include "menus.h"
#include "screen.h"
#include "screens.h"

/* The album or artist row the last menu opened on. Its songs are collected at the
 * first count and stay until the row's action returns. When it opened a screen they stay
 * until the last screen with them has closed or the next menu opens. `serial` tells a
 * selection of an earlier menu apart. */
static struct {
    void *controller;
    int32_t row;
    u32 serial;
    const void **records;
    u32 count;
    int result;
    uint8_t collected, collecting, kept;
} group;

static int one_count(const struct rv_media_selection *s, uint32_t *count)
{
    (void)s;
    *count = 1;
    return RV_OK;
}

static void set_record(struct rv_media_item *out, const void *record)
{
    NATIVE_CALL(MediaItem_InitFromRecord)((struct MediaItem *)out, (void *)record, 0);
}

static int one_get(const struct rv_media_selection *s, uint32_t index,
                   struct rv_media_item *out)
{
    set_record(out, NULL);
    if (index)
        return RV_NOT_FOUND;
    set_record(out, RV_FIELD(s->item, MediaItem_record, const void *));
    return RV_OK;
}

const struct rv_media_selection *rvx_selection_item(struct rv_media_selection *out,
                                                    const void *item)
{
    *out = (struct rv_media_selection){
        .size = sizeof *out, .item = item, .count = one_count, .get = one_get};
    return out;
}

/* The songs Add to On-The-Go takes from the browser: the list's rows in their order,
 * or for a shuffled list its shuffle order. */
static int collect(void *browser)
{
    struct MediaList *list = NATIVE_CALL(MediaBrowser_GetCurrentList)(browser);
    if (!list || !RV_FIELD(list, MediaList_root, void *))
        return RV_NOT_FOUND;
    u32 count = NATIVE_CALL(MediaBrowser_CountSongs)(browser);
    struct MediaEntry **rows =
        RV_FIELD(browser, MediaBrowser_songs, struct MediaEntry **);
    int shuffled = RV_FIELD(list, MediaList_flags, uint8_t) & MediaListFlags_Shuffled;
    if (shuffled)
        count =
            RV_FIELD(RV_FIELD(list, MediaList_root, void *), MediaEntry_groups, u32);
    else if (!rows)
        count = 0;
    if (!count)
        return RV_OK;
    group.records = rvx_alloc(NULL, count * sizeof *group.records);
    if (!group.records)
        return RV_NO_MEMORY;
    for (u32 i = 0; i < count; i++) {
        struct MediaEntry *entry =
            shuffled ? NATIVE_CALL(MediaList_GetEntryByOrderIndex)(
                           list, MediaOrderMode_Shuffle,
                           RV_FIELD(browser, MediaBrowser_order_flag, uint8_t) != 0, i)
                     : rows[i];
        const void *record =
            entry ? RV_FIELD(entry, MediaEntry_song_record, const void *) : NULL;
        if (record && (!shuffled || NATIVE_CALL(MediaBrowser_EvaluateEntryFilters)(
                                        browser, entry, list)))
            group.records[group.count++] = record;
    }
    return RV_OK;
}

/* Add to On-The-Go filters the library to the row and hands it over here. Row -1 is
 * the whole of what the browser shows. The answer 0 keeps Apple from marking the row
 * as added. */
u32 rvx_selection_on_the_go(u32 app, u32 row, u32 browser, u32 save, const void *next)
{
    if (!group.collecting)
        return rvx_next(next, app, row, browser, save, 0, 0);
    if (row == UINT32_MAX && browser && !group.records)
        group.result = collect((void *)browser);
    return 0;
}

/* Whether the menu's list is open. A screen that keeps the selection can outlast it. */
static int list_open(void)
{
    void *c = rvx_top_controller();
    while (c && c != group.controller)
        c = RV_FIELD(c, ScreenController_below, void *);
    const struct rvx_media_list_calls *held = rvx_media_list_library();
    if (c || (held && held->holds(group.controller)))
        return 1;
    for (const struct frame *f = rvx_top; f; f = f->parent)
        if (f->stock_controller == group.controller)
            return 1;
    return 0;
}

static int group_count(const struct rv_media_selection *s, uint32_t *count)
{
    if (s->value != group.serial)
        return RV_CONFLICT;
    if (!group.collected) {
        if (!list_open())
            return RV_CONFLICT;
        typedef void (*Add)(void *, int32_t);
        group.result = RV_NOT_FOUND;
        group.collected = group.collecting = 1;
        RV_FIELD(RV_FIELD(group.controller, 0, void **),
                 MediaListController_add_to_on_the_go_method, Add)
        (group.controller, group.row);
        group.collecting = 0;
    }
    *count = group.count;
    return group.result;
}

static int group_get(const struct rv_media_selection *s, uint32_t index,
                     struct rv_media_item *out)
{
    set_record(out, NULL);
    if (s->value != group.serial)
        return RV_CONFLICT;
    if (index >= group.count)
        return RV_NOT_FOUND;
    set_record(out, group.records[index]);
    return RV_OK;
}

void rvx_selection_reset(void)
{
    if (group.records)
        rvx_free(NULL, group.records);
    group.records = NULL;
    group.controller = NULL;
    group.count = group.collected = group.kept = 0;
    group.serial++;
}

static int is_group(const struct rv_media_selection *s)
{
    return s && s->count == group_count && s->value == group.serial;
}

void rvx_selection_keep(const struct rv_media_selection *s)
{
    if (is_group(s))
        group.kept = 1;
}

static int on_a_screen(void)
{
    for (const struct frame *f = rvx_top; f; f = f->parent)
        if (is_group(f->ctx.selection))
            return 1;
    for (const struct frame *f = rvx_closing; f; f = f->parent)
        if (is_group(f->ctx.selection))
            return 1;
    return 0;
}

void rvx_selection_left(const struct rv_media_selection *s)
{
    if (is_group(s) && !on_a_screen())
        rvx_selection_reset();
}

void rvx_selection_unopened(const struct rv_media_selection *s)
{
    if (is_group(s) && !on_a_screen())
        group.kept = 0;
}

void rvx_selection_done(void)
{
    if (!group.kept)
        rvx_selection_reset();
}

const struct rv_media_selection *rvx_selection_group(struct rv_media_selection *out,
                                                     void *controller, int32_t row)
{
    group.controller = controller;
    group.row = row;
    *out = (struct rv_media_selection){.size = sizeof *out,
                                       .value = group.serial,
                                       .count = group_count,
                                       .get = group_get};
    return out;
}

int rvx_plays(uint32_t kinds)
{
    if (!kinds)
        return 1;
    void *app = *(void **)ADDR_App;
    if (!rvx_ready() || !app ||
        RV_FIELD(app, App_disk_mode_state, uint8_t) != DiskModeState_Idle)
        return 0;
    uint8_t *player = NATIVE_CALL(MediaPlayer_GetInstance)();
    uint32_t playing = 0;
    NATIVE_CALL(Mutex_Lock)(player + MediaPlayer_mutex);
    if (RV_FIELD(player, MediaPlayer_current_track, void *)) {
        uint32_t storage[MediaItem_bytes / 4];
        struct MediaItem *item = (struct MediaItem *)storage;
        NATIVE_CALL(MediaItem_InitFromRecord)(item, NULL, 0);
        NATIVE_CALL(MediaPlayer_GetCurrentItem)(player, item);
        const uint8_t *record = RV_FIELD(item, MediaItem_record, const uint8_t *);
        if (record)
            playing = RV_FIELD(record, MediaRecord_media_kind, uint32_t);
        if (record && !playing)
            playing = MediaKind_Music;
        NATIVE_CALL(MediaItem_Destroy)(item);
    }
    NATIVE_CALL(Mutex_Unlock)(player + MediaPlayer_mutex);
    return (kinds & playing) != 0;
}
