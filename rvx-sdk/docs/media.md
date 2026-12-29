# Media items

`rv_media.h` reads a context menu action's `ctx->item`, the player's current item and the rows of a song model. The helpers are inline and run on the UI task.

A MediaItem is a non-owning view of a library record. `rv_player_current` and `rv_model_item` fill an item the caller provides. Give it `MediaItem_bytes` of the extension's own storage. Destroy it with `MediaItem_Destroy` when done.

| Call | |
|---|---|
| `rv_item_valid(item)` | the item views a record that is still in the library |
| `rv_item_same(a, b)` | the two view the same record; a record slot reused after a library reload does not match |
| `rv_media_item_text(item, text, out, capacity)` | copies a text into `out` and returns its length, 0 when empty. `text` is `RV_MEDIA_TEXT_TITLE`, `_ARTIST`, `_ALBUM`, `_GENRE` or `_COMPOSER` |
| `rv_media_item_number(item, number)` | returns a number, 0 when the item has none. See [Numbers](#numbers) |
| `rv_item_value(item, slot)` | calls the getter at `slot`, a `MediaItem_*_method` offset such as `MediaItem_duration_method`, and returns its word |
| `rv_item_text(item, slot, string)` | calls a getter that fills a NativeString, such as `MediaItem_title_method`, and returns its UTF-8, NULL when empty. Free `string` with `NativeString_Destroy` once done with the text |
| `rv_player_lock()`, `rv_player_unlock(player)` | `lock` takes the MediaPlayer's mutex, which stops the playback task changing the track or list during a read, and returns the player; `unlock` releases it |
| `rv_player_playing()` | 1 while the player plays, 0 when it is stopped or paused |
| `rv_player_stop()` | ends playback. Now Playing leaves the menu |
| `rv_input_idle_ms()` | milliseconds since the backlight timer last restarted. Every button or wheel input restarts it, on battery and on external power. Playback does not restart it. It counts up to about 71 minutes and then starts again from 0 |
| `rv_player_current(player, item)` | with the player locked: the playing item, invalid when nothing plays |
| `rv_model_item(model, row, item)` | row `row` of a song model, the Apple object behind a song list. In a context menu action of a song list, `LibraryModelRef_Get((uint8_t *)ctx->list + MediaListController_model)` returns it. On Now Playing `ctx->list` is NULL |
| `rv_player_position_of(player, item, &ms)` | with the player locked: 1 when `item` views the record that plays, with `ms` its position |
| `rv_controller_push(ctx->controller, screen)` | pushes an Apple screen controller above the one a callback runs in |
| `RV_METHOD(object, offset, type)` (`rv_api.h`) | the method at a vtable offset of the symbols header as a function pointer of `type` |

```c
char title[128];
rv_media_item_text(ctx->item, RV_MEDIA_TEXT_TITLE, title, sizeof title);
uint32_t seconds = rv_media_item_number(ctx->item, RV_MEDIA_NUMBER_DURATION_MS) / 1000;
```

`rv_media_item_text` and `rv_media_item_number` check the item themselves. An item that is not valid gives an empty text and 0.

`rv_input_idle_ms()` with `rv_player_playing()` tells whether the iPod is in use, for work that should wait until it is not.

## Numbers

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

A canvas that draws songs, albums or podcast episodes itself can give a row the behaviour it has in Apple's list (API 2.47).

| Call | |
|---|---|
| `rv_media_list_menu(self, list, model, row, title)` | opens the context menu Apple's list shows while Select is held, with the rows other extensions add. `title` shows in the title bar |
| `rv_media_list_select(self, list, model, row)` | does what Select does: a song or an episode plays and Now Playing opens, an album opens its songs |

`list` is `RV_MEDIA_LIST_SONGS`, `RV_MEDIA_LIST_ALBUMS` or `RV_MEDIA_LIST_PODCAST_EPISODES`. `model` is a `LibraryModelRef`, such as `(uint8_t *)ctx->list + MediaListController_model` in a context menu action. For songs its browser has the album selected.

```c
static int input(const struct rv_context *ctx, const struct rv_input *in)
{
    if (in->button != RV_BUTTON_CENTER)
        return 0;
    if (in->kind == RV_INPUT_RELEASE)
        rv_media_list_select(self, RV_MEDIA_LIST_SONGS, &songs, selected);
    else if (in->kind == RV_INPUT_LONG_PRESS)
        rv_media_list_menu(self, RV_MEDIA_LIST_SONGS, &songs, selected, album);
    return 1;
}
```

- The canvas must be on top. Do not make these calls from `.canvas.draw`, `.canvas.covered` or `.canvas.uncovered`.
- Menu returns to the canvas from the context menu and from what Select opened.
- Browse Album and Browse Artist leave for the main menu, and the canvas closes.
- After `rv_media_list_select` on an album, the model's browser has that album selected.
- An album's row is not checked: pass one the model has.
- `ctx->controller` of an extension's row is Apple's list, which is not on screen. `rv_ui_push` opens above the canvas.

| Returns | When |
|---|---|
| `RV_OK` | done |
| `RV_BAD_ARGUMENT` | no canvas of the extension is on top, the list is unknown, or the model lacks the song or episode |
| `RV_NO_MEMORY` | Apple's list cannot be created |
| `RV_NOT_FOUND` | Apple opened no menu for the row |

## Library reload

`rv_media_library_reload(self)` runs Apple's music reload, the same one that follows disk mode.

- Playback stops.
- The core's loading screen shows the load's progress, titled with the extension's name. It is a [progress screen](ui.md#progress-screens).
- The load ends on the main menu.

| Returns | When |
|---|---|
| `RV_OK` | the reload started |
| `RV_CONFLICT` | a sync, disk mode or a load is in progress |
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
| `RV_CONFLICT` | the dialog is open or the library is busy |
| `RV_NO_MEMORY` | the dialog fails to open |
| `RV_BAD_ARGUMENT` | `title` is NULL |

## Work before the library loads

`rv_media_library_step(self, &step)` lets an extension work on the disk before the music library loads (API 2.39). Call it from the entry of the main module. The work runs after a computer gives the disk back, and in a reload the extension starts with `rv_media_library_reload` or `rv_media_library_reload_offer`. It does not run at startup or in a reload of another extension.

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
rv_media_library_step(self, &step);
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
