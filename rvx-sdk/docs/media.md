# Media items

`rv_media.h` reads a media item, the player's current one and the rows of a song model. The helpers are inline and run on the UI task. To play a list or change the queue see [Player and queue](player.md).

A `struct rv_media_item` stands for a song, a video, a podcast episode or an audiobook. Declare one and let a call fill it:

```c
struct rv_media_item song;
char title[64];
if (rv_player_item(-1, &song) == RV_OK)
    rv_media_item_text(&song, RV_MEDIA_TEXT_TITLE, title, sizeof title);
```

`rv_player_item` is a call of [`rv_player.h`](player.md). There is nothing to prepare and nothing to free. An item can be copied.

Use an item in the callback that got it. A library reload frees the record behind it. `rv_media_item_valid` cannot tell that for an item of the queue or of a list, so do not keep one in a static.

| Call | |
|---|---|
| `rv_media_item_valid(item)` | the call that filled the item found one |
| `rv_media_item_same(a, b)` | the two view the same record; a record slot reused after a library reload does not match |
| `rv_media_item_artwork(item)` | the id of the item's cover for [`rv_cover_get`](#covers), 0 for none |
| `rv_media_item_value(item, slot)` | calls the getter at `slot`, a `MediaItem_*_method` offset such as `MediaItem_duration_method`, and returns its word |
| `rv_media_item_text(item, text, out, capacity)` | copies a text into `out` and returns its length, 0 when empty. `text` is `RV_MEDIA_TEXT_TITLE`, `_ARTIST`, `_ALBUM`, `_GENRE` or `_COMPOSER` |
| `rv_media_item_number(item, number)` | returns a number, 0 when the item has none. See [Numbers](#numbers) |
| `rv_media_item_native_text(item, slot, string)` | the other texts. Calls a getter that fills a NativeString, such as `MediaItem_grouping_method`, and returns its UTF-8, NULL when empty. Free `string` with `NativeString_Destroy` once done with the text |
| `rv_media_item(item)` | the item as the `struct MediaItem *` that Apple's functions take |
| `rv_player_lock()`, `rv_player_unlock(player)` | `lock` takes the MediaPlayer's mutex, which stops the playback task changing the track or list during a read, and returns the player; `unlock` releases it. `lock` returns NULL before the extension's [`ready`](modules.md#the-start). Call `unlock` only with a player |
| `rv_player_playing()` | 1 while the player plays, 0 when it is stopped or paused and before `ready` |
| `rv_player_stop()` | ends playback. Now Playing leaves the menu. Does nothing before `ready` |
| `rv_input_idle_ms()` | milliseconds since the backlight timer last restarted. Every button or wheel input restarts it, on battery and on external power. Playback does not restart it. It counts up to about 71 minutes and then starts again from 0 |
| `rv_button_down(button)` | 1 while a button of the iPod is down. Remotes do not count. Ask in `tick` after a long press, for what repeats while the button stays down |
| `rv_backlight_off()` | turns the backlight off. The next button or touch turns it on. Call it for a release or a long press: the release after a press turns the light on again |
| `rv_player_current(player, item)` | with the player locked: the playing item, invalid when nothing plays |
| `rv_media_model_item(model, row, item)` | row `row` of a song model, the Apple object behind a song list. In a context menu action of a song list, `LibraryModelRef_Get((uint8_t *)ctx->list + MediaListController_model)` returns it. On Now Playing `ctx->list` is NULL |
| `rv_player_position_of(player, item, &ms)` | with the player locked: 1 when `item` views the record that plays, with `ms` its position |
| `rv_controller_push(ctx->controller, screen)` | pushes an Apple screen controller above the one a callback runs in |
| `RV_METHOD(object, offset, type)` (`rv_api.h`) | the method at a vtable offset of the symbols header as a function pointer of `type` |

`rv_input_idle_ms()` with `rv_player_playing()` tells whether the iPod is in use, for work that should wait until it is not.

## Selections

A `struct rv_media_selection` stands for one item, or for the songs of an album, an artist or a list. `rv_player_play` and `rv_queue_insert` take one.

| Where it comes from | |
|---|---|
| `ctx->selection` | in the callbacks of a context menu row: what the menu opened on |
| `rv_media_selection_model(self, list, model, &selection)` | the rows of an Apple list |
| `rv_media_selection_records` | records you collected, see [the library](player.md#the-library) |

`selection->item` is the item when there is one, and NULL for an album or artist. `selection->count(selection, &count)` and `selection->get(selection, index, item)` read all of them. A callback on the UI task needs no lock for them.

```c
static void play_next(const struct rv_context *ctx)
{
    (void)!rv_queue_insert(self, ctx->selection, RV_QUEUE_NEXT, 0, 0, NULL);
}
```

- The first `count` of an album or artist walks the library. Call it from the row's action. `available` runs each time a menu opens.
- The songs of an album or artist end with the next menu. `count` and `get` then return `RV_CONFLICT`.

## Numbers

```c
uint32_t seconds = rv_media_item_number(&song, RV_MEDIA_NUMBER_DURATION_MS) / 1000;
```

An item that is not valid gives 0.

| `RV_MEDIA_NUMBER_` | Value |
|---|---|
| `DURATION_MS` | length in milliseconds |
| `YEAR` | year |
| `TRACK`, `DISC` | track and disc number |
| `RATING` | 20 for each star, up to 100 |
| `PLAY_COUNT`, `SKIP_COUNT` | plays and skips |
| `BITRATE` | kbps |
| `FILE_SIZE` | bytes |
| `CHAPTER_COUNT` | chapters |
| `KINDS` | `MediaKind_Music`, `MediaKind_Podcast`, `MediaKind_Audiobook`, `MediaKind_ITunesU` or a kind of video. Test it with `&`, an item can have several |

## Apple's strings

Some of Apple's calls write a text into a `NativeString`. `rv_native_string_open` prepares one. `rv_native_string_take` copies its text into a buffer, frees it and returns the length.

```c
char artist[128];
struct rv_native_string storage;
struct NativeString *string = rv_native_string_open(&storage);
LibraryBrowser_CopyAlbumArtistSubtitle(model, album, string);
rv_native_string_take(string, artist, sizeof artist);
```

## Rows of a media list on a canvas

A canvas that draws one of Apple's lists gets the texts of its rows and can give a row the behaviour it has there.

| Call | |
|---|---|
| `rv_media_list_get(selection, &info)` | which list it is, its title and the number of rows |
| `rv_media_row(selection, index, &row)` | the two lines of a row, its songs, its cover's id and its kind |
| `rv_media_menu_open(self, selection, index, title)` | opens the context menu Apple's list shows while Select is held, with the rows other extensions add. `title` shows in the title bar |
| `rv_media_menu_prepare`, `rv_media_menu_row`, `rv_media_menu_row_select` | the same context menu [in your own look](#a-context-menu-in-your-own-look) |
| `rv_media_row_select(self, selection, index)` | does what Select does: a song or an episode plays and Now Playing opens, any other row opens its list. Save Playlist and Clear Playlist return to Playlists. After Start Genius the list stays open, without its Save Playlist row. Refresh finds other songs for a Genius playlist |

`selection` is the `ctx->selection` of a screen [in place of one of Apple's lists](interface.md#replacing-apples-screens). `index` counts every row Apple shows from 0, with All Songs, Genius and Save Playlist.

```c
static struct { char title[64], subtitle[64]; } kept[ROWS];
static uint32_t count;

static void read_rows(const struct rv_context *ctx)
{
    struct rv_media_list_info info = {.size = sizeof info};
    if (rv_media_list_get(ctx->selection, &info) != RV_OK)
        return; /* another list is open: keep the rows */
    count = info.count;
    for (uint32_t i = 0; i < ROWS && top + i < count; i++) {
        struct rv_media_row row = {.size = sizeof row};
        if (rv_media_row(ctx->selection, top + i, &row) != RV_OK)
            continue;
        rv_format(kept[i].title, sizeof kept[i].title, "%s", row.title);
        rv_format(kept[i].subtitle, sizeof kept[i].subtitle, "%s", row.subtitle);
    }
}

static void draw(const struct rv_context *ctx, int width, int height)
{
    read_rows(ctx);
    for (uint32_t i = 0; i < ROWS && top + i < count; i++)
        draw_row(i, kept[i].title, kept[i].subtitle, top + i == selected);
}
```

| `row.kind` | |
|---|---|
| `RV_MEDIA_ROW_KIND_ITEM` | a song, episode, audiobook, movie or video |
| `RV_MEDIA_ROW_KIND_GROUP` | an album, artist, genre, composer, podcast, iTunes U collection, TV show or season |
| `RV_MEDIA_ROW_KIND_PLAYLIST`, `_FOLDER` | a playlist or a Genius Mix, a folder of playlists |
| `RV_MEDIA_ROW_KIND_ALL` | All Songs, All Albums, All Artists |
| `RV_MEDIA_ROW_KIND_GENIUS` | Genius at the top of Playlists |
| `RV_MEDIA_ROW_KIND_ACTION` | Save Playlist and Clear Playlist in On-The-Go, Refresh and Save Playlist in a Genius playlist, Resume above the chapters of an audiobook |
| `RV_MEDIA_ROW_KIND_CHAPTER` | a chapter of an audiobook |

- `row.items` is the number of songs, episodes or videos in a row that opens a list. It is 0 where Apple keeps no number.
- `row.unplayed` is 1 for an episode that was not played, and for a podcast or iTunes U collection with one.
- `row.video` is 1 for a video, and for a podcast or iTunes U collection with one.
- Copy or draw a row's texts before you ask for the next row.
- A canvas that slides out draws once more on an empty background. The calls return `RV_CONFLICT` when the next screen has read its list. Draw the rows you kept.

A canvas of its own gets a selection from `rv_media_selection_model`. Its `list` is `RV_MEDIA_LIST_SONGS`, `RV_MEDIA_LIST_ALBUMS` or `RV_MEDIA_LIST_PODCAST_EPISODES`. `model` is a `LibraryModelRef`, such as `(uint8_t *)ctx->list + MediaListController_model` in a context menu action. For songs its browser has the album selected.

```c
static int input(const struct rv_context *ctx, const struct rv_input *in)
{
    struct rv_media_selection rows;
    if (in->button != RV_BUTTON_CENTER ||
        rv_media_selection_model(self, RV_MEDIA_LIST_SONGS, &songs, &rows) != RV_OK)
        return 0;
    if (in->kind == RV_INPUT_KIND_RELEASE)
        rv_media_row_select(self, &rows, selected);
    else if (in->kind == RV_INPUT_KIND_LONG_PRESS)
        rv_media_menu_open(self, &rows, selected, album);
    return 1;
}
```

- The canvas must be on top. Do not make these calls from `.canvas.draw`, `.canvas.covered` or `.canvas.uncovered`.
- Menu returns to the canvas from the context menu and from what Select opened.
- Browse Album and Browse Artist leave for the main menu, and the canvas closes.
- Remove from On-The-Go stops the song when it plays. After the last song Playlists shows.
- The rows can change after `.canvas.uncovered`, as an action of the menu runs then. The canvas draws again. Read the count in the draw.
- After `rv_media_row_select` on an album, the model's browser has that album selected.
- An album's row of `rv_media_selection_model` is not checked: pass one the model has.
- `ctx->controller` of an extension's row is Apple's list, which is not on screen. `rv_ui_push` opens above the canvas.

| Returns | When |
|---|---|
| `RV_OK` | done |
| `RV_UNSUPPORTED` | the selection is neither from `rv_media_selection_model` nor of a screen in place of a list |
| `RV_BAD_ARGUMENT` | no canvas of the extension is on top, or the list lacks the row |
| `RV_NO_MEMORY` | Apple's list cannot be created |
| `RV_NOT_FOUND` | Apple opened no menu for the row |

### A context menu in your own look

`rv_media_menu_prepare(self, selection, index)` builds the context menu of a row and opens nothing. `rv_media_menu_row` reads its rows, also in your draw callback. `rv_media_menu_row_select` chooses one.

```c
if (in->kind == RV_INPUT_KIND_LONG_PRESS)
    menu_open = rv_media_menu_prepare(self, ctx->selection, selected) == RV_OK;

/* in the draw callback */
struct rv_menu_row row = {.size = sizeof row};
for (uint32_t i = 0; rv_media_menu_row(self, i, &row) == RV_OK; i++)
    draw_row(i, row.label);
```

- `rv_media_menu_prepare(self, NULL, RV_MEDIA_MENU_PLAYING)` builds the menu of Now Playing, for a canvas in its place. Start Genius is left out.
- The rows of extensions are in the menu.
- Cancel is left out. Close your menu on the Menu button.
- The rows stay as they were when the menu was built.
- `rv_media_menu_open`, `rv_media_row_select` and the next `rv_media_menu_prepare` end the menu.
- A chosen row can close your canvas. Do nothing with it after `rv_media_menu_row_select`.
- `RV_NOT_FOUND` means that Apple has no menu for the row or that nothing plays.

## Covers

`rv_cover_get(self, row.artwork, size, &bitmap)` gives the cover of a row as a square picture. Call it in the draw callback.

```c
const void *cover;
rv_cover_get(self, kept[i].artwork, 55, &cover);
rv_gfx_bitmap(6, y, cover);
```

- The call never waits for the disk. A cover that is not loaded yet shows as Apple's empty cover. The canvas draws again when it is there.
- `size` is 1 to 240 pixels. Up to 55 pixels the core reads 6 KB of the disk, up to 128 pixels 32 KB, above that 200 KB.
- Ask for every cover on screen in each draw. A draw that covers a part of the canvas may leave out the covers outside `rv_gfx_clip`.
- The core loads the covers of the latest draw first. It does not load a cover that has left the screen.
- Ask for the covers of the next row too when they should be there before the wheel reaches them.
- The picture stays until the draw callback returns. Do not keep the pointer.
- The covers and [photos](photos.md) of one draw have 384 KB together. A cover of 87 pixels takes 15 KB, one of 240 pixels 113 KB. `RV_NO_MEMORY` means that one more does not fit.
- Two seconds after another screen covered the canvas, the core frees the covers that are not on it. It frees the others too when less than 1 MB of the heap is free.
- Two seconds after the canvas closed, the core frees all its covers.
- Keep `row.artwork` with the texts you keep. Read the rows again after the event `library`: the ids can change.
- `rv_media_item_artwork(item)` gives the id for a media item, such as the [song that plays](player.md#state).

| Returns | When | `bitmap` |
|---|---|---|
| `RV_OK` | the cover is there | the cover |
| `RV_NOT_READY` | it loads, or the music library is not there yet | the empty cover |
| `RV_NOT_FOUND` | the row has no cover, or its file cannot be read | the empty cover |
| `RV_NO_MEMORY` | no room beside the other covers of this draw, or on the heap. The canvas does not draw again for it | the empty cover |
| `RV_BAD_CONTEXT` | outside a draw callback of the extension | NULL |
| `RV_BAD_ARGUMENT` | a wrong size | NULL |

`bitmap` is NULL too when there is no memory for the empty cover. `rv_gfx_bitmap` draws nothing then.

## Library reload

`rv_media_library_reload(self)` runs Apple's music reload, the same one that follows disk mode.

- Playback stops.
- The core's loading screen shows the load's progress, titled with the extension's name. It is a [progress screen](ui.md#progress-screens).
- The load ends on the main menu.

| Returns | When |
|---|---|
| `RV_OK` | the reload started |
| `RV_NOT_READY` | a sync, disk mode, a load, a Voice Memos recording or a [slideshow](photos.md#slideshow) of a canvas is in progress, the iPod is locked, or the first screen has yet to open |
| `RV_NO_MEMORY` | the loading screen fails to open |

Call it when the extension's import hooks missed a library that loaded before the extension started. Its hooks then see every record.

`rv_media_library_reload_offer(self, title, detail, later, arg)` asks first. The core's dialog shows "Reload the music library?" under `title`, with `detail` beneath. `detail` may be NULL. Its buttons are Reload and Later, with Later highlighted.

- Reload starts the reload. Its loading screen opens above the dialog under `title`. The load's finish pops both.
- Later calls `later(arg)` and closes the dialog. `later` may be NULL. It must not push or pop a screen.
- Menu closes the dialog without calling `later`.
- Keep `title` and `detail` valid while the dialog is open. When the module or heap block holding them goes, the dialog forgets them and closes if it is on top.

| Returns | When |
|---|---|
| `RV_OK` | the dialog opened |
| `RV_CONFLICT` | the dialog is open |
| `RV_NOT_READY` | the library is busy, a Voice Memos recording or a slideshow of a canvas is open, the iPod is locked, or the first screen has yet to open |
| `RV_NO_MEMORY` | the dialog fails to open |
| `RV_BAD_ARGUMENT` | `title` is NULL |

## Work before the library loads

`rv_media_library_step_set(self, &step)` lets an extension work on the disk before the music library loads. Call it from the entry of the main module. The work runs after a computer gives the disk back, and in a reload the extension starts with `rv_media_library_reload` or `rv_media_library_reload_offer`. It does not run at startup or in a reload of another extension.

```c
static int wanted(enum rv_library_load reason)
{
    return enabled || reason == RV_LIBRARY_LOAD_RELOAD;
}

static const struct rv_library_step step = {
    .size = sizeof step,
    .module = 1,
    .screen = "import",
    .wanted = wanted,
};
rv_media_library_step_set(self, &step);
```

`module` is a [manual module](modules.md). Its service is a `struct rv_library_work`. For each load the core

1. calls `wanted` on the UI task. 0 skips this load.
2. loads the module.
3. opens `screen`, a [progress screen](ui.md#progress-screens) of the main module. NULL opens none.
4. calls `run(reason)` on Apple's loading task. File calls work there. UI calls do not.
5. writes the extension's log and unloads the module.

The library loads afterwards, also when the module fails to load. The screen stays open until the library has loaded, then the core closes it. Set `.progress.keep_awake` on it for work that takes longer than a minute.

The core owns the module. Do not load or unload it with `rv_module_load` and `rv_module_unload`.

The core skips the work when the computer asked for a restart. It also skips it when the computer replaced the package: the new version runs after a restart.

A computer that wants the disk back waits until `run` returns. Call `rv_media_library_step_stop()` between files and return soon once it gives 1. The next load then calls `wanted` with `RV_LIBRARY_LOAD_DISK_MODE`, also when the interrupted work ran in a reload.

| Returns | When |
|---|---|
| `RV_OK` | the step is declared |
| `RV_CONFLICT` | the extension has a step already |
| `RV_NO_MEMORY` | four extensions have a step, or memory is short |
| `RV_BAD_ARGUMENT` | `wanted` is NULL or `module` is not a manual module |
