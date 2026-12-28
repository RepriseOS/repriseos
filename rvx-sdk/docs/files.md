# Files

Each extension has a data folder, `/Reprise/Data/Extensions/<id>/`. eApp games and apps keep their data in `/Reprise/Data/Games/gamedata_RW/<id>/` and `/Reprise/Data/Apps/appdata_RW/<id>/`. The calls on this page do not reach those folders. A file name is a path inside the data folder, such as `presets/rock.bin`. A name with a `..` step returns `RV_BAD_ARGUMENT`.

An extension keeps files it can make again in its cache folder, `/Reprise/Cache/Extensions/<id>/`, with `rv_cache_open`. The user may delete `/Reprise/Cache` at any time. Settings, saves and anything the user made belong in the data folder.

For files the listener copies onto the iPod, an extension names a content folder in its manifest, `content = "Themes"` (or a list). It then reads `/Reprise/Themes/` with `rv_content_open` and `rv_content_list`, using names such as `Themes/example.rvt`. RepriseOS creates a missing content folder when the extension starts. Content folders are read-only and have one owner. A second extension naming the same folder fails to start and shows Conflict in Settings > Extensions.

`rv_firmware_open` opens the booted firmware, `/Reprise/Firmware/reprise.bin`, where themes read stock artwork. Handles from `rv_content_open`, `rv_firmware_open` and `rv_asset_open` ([Assets](assets.md)) work with `rv_file_read`, `rv_file_seek` and `rv_file_close`.

`rv_file_open_path` opens any other file of the iPod's volume for reading, see [Files of the volume](#files-of-the-volume). To write outside the data and cache folders, use Apple's file functions in `osos-2.0.5.h`, such as `File_OpenLegacyPath` and `File_WriteLegacyHandle`.

| Call | |
|---|---|
| `rv_file_open(self, name, mode, &file)` | opens a path inside the folder with `RV_FILE_READ` or `RV_FILE_WRITE`. Writing creates a missing file and the folders above it. Writing does not truncate an existing file; delete it first to replace it |
| `rv_file_read`, `rv_file_write`, `rv_file_seek`, `rv_file_close` | work on the handle |
| `rv_file_read_async(self, file, out, bytes, done, arg)` | reads like `rv_file_read` on a task of its own and calls `done(arg, result, got)` on the UI task (API 2.26) |
| `rv_file_delete` | removes a file |
| `rv_folder_list(self, name, each, arg)` | calls `each(entry, is_folder, arg)` for every entry of a folder; `""` lists the data folder itself |
| `rv_cache_open(self, name, mode, &file)` | is `rv_file_open` for the cache folder (API 2.70) |
| `rv_cache_delete(self, name)` | removes a file of the cache folder (API 2.70) |
| `rv_cache_list(self, name, each, arg)` | is `rv_folder_list` for the cache folder (API 2.70) |
| `rv_content_open(self, name, &file)` | opens a file of a content folder for reading |
| `rv_content_list(self, name, each, arg)` | lists a content folder, or a folder inside it |
| `rv_firmware_open(self, &file)` | opens the booted firmware image for reading |
| `rv_file_open_path(self, path, &file)` | opens a file anywhere on the volume for reading (API 2.38) |
| `rv_file_size(self, file, &bytes)` | gives the size of an open file (API 2.38) |

## Files of the volume

`rv_file_open_path` takes a path from the root of the volume, such as `/iPod_Control/iTunes/iTunesDB`. The path is UTF-8. Its parts are separated by `/` or `\`. A separator in front is optional.

The handle works with `rv_file_read`, `rv_file_read_async`, `rv_file_seek` and `rv_file_close`. The core closes it when the extension unloads. `rv_file_write` on it returns `RV_BAD_ARGUMENT`.

The call returns `RV_BAD_ARGUMENT` for:

- an empty path, or one longer than 256 bytes
- an empty part such as in `a//b` or `a/`
- a part that ends in a dot or a space, such as `.`, `..` or `name.`
- a `:` or a control character
- a path under `/Reprise/Data`. An extension reads its own data folder with `rv_file_open`. The data of other extensions is out of reach.

It returns `RV_NOT_FOUND` when the file is missing or does not open.

### The file of a track

`MediaItem_GetPath` (`osos-2.0.5.h`) gives the path of a track's file, such as `iPod_Control\Music\F00\ABCD.mp3`. `rv_file_open_path` takes that text as it is.

```c
uint32_t words[NativeString_bytes / 4];
struct NativeString *text = (struct NativeString *)words;
struct rv_file *file = NULL;
MediaItem_GetPath(text, rv_media_item(item));
int result = rv_file_open_path(self, NativeString_GetUtf8(text), &file);
NativeString_Destroy(text);
```

The location of a track in the iTunesDB has `:` between its parts, as in `:iPod_Control:Music:F00:ABCD.mp3`. Replace each `:` with `/` before the call.

## Reads that keep the screen running

Flash storage stays on while the backlight is on, for up to 30 s after the last input. A read that wakes it takes about half a second. A hard disk sleeps a few seconds after its last access. The next read waits about 2 s while the disk spins up, and `rv_file_read` holds the UI for that time. `rv_file_read_async` reads on a task of its own, so the screen keeps drawing and taking input. `done` runs on the UI task once the data is in the buffer, with the result and the bytes read.

- The buffer, callback context and handle stay in use until `done` runs. One read runs per handle; other calls on the handle return `RV_CONFLICT` meanwhile.
- `rv_file_close` drops a queued read without its callback. It waits for a read already on the disk.
- Unloading a module cancels reads whose `done`, `out` or `arg` points into its image. Close the file before freeing heap storage used by a pending read.
- `done` has to be a function of a loaded module of the extension. The call returns `RV_BAD_ARGUMENT` for any other callback or if `done`, `out` or `arg` points into a module that is loading or unloading.
- When a computer takes the disk, the core finishes the pending reads and closes every open file on the disk. `done` then runs as usual. Later reads and writes on such a handle fail with `RV_NOT_FOUND`, which `rv_file_read_async` passes to `done`. Close the handle and open the file again after disk mode.
- A handle takes one call at a time. A read, write, seek or size call from a second task returns `RV_CONFLICT` meanwhile.
- Other file calls on the UI task wait for the disk while the reader task spins it up. That includes Apple's own reads, such as artwork.
- Up to 8 reads queue across all extensions. A further one returns `RV_CONFLICT`.
- `rv_file_open` and `rv_file_seek` stay synchronous. Opening a file can wake the disk too. `rv_asset_open` reads nothing: the first read opens the package.
- The reader task starts with the first read, or the first Startup or Logging switch the listener changes, and keeps 20 KiB of the heap from then on.
