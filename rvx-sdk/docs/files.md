# Files

Each extension has a data folder, `/Reprise/Data/Extensions/<id>/`. eApp games and apps keep their data in `/Reprise/Data/Games/gamedata_RW/<id>/` and `/Reprise/Data/Apps/appdata_RW/<id>/`. The calls on this page do not reach those folders. A file name is a path inside the data folder, such as `presets/rock.bin`. A name with a `..` step returns `RV_BAD_ARGUMENT`.

For files the listener copies onto the iPod, an extension names a content folder in its manifest, `content = "Themes"` (or a list). It then reads `/Reprise/Themes/` with `rv_content_open` and `rv_content_list`, using names such as `Themes/example.rvt`. Content folders are read-only and have one owner. A second extension naming the same folder fails to start and shows Conflict in Settings > Extensions.

`rv_firmware_open` opens the booted firmware, `/Reprise/Firmware/reprise.bin`, where themes read stock artwork. Handles from `rv_content_open`, `rv_firmware_open` and `rv_asset_open` ([Assets](assets.md)) work with `rv_file_read`, `rv_file_seek` and `rv_file_close`.

For anything else on the disk, use Apple's file functions in `osos-2.0.5.h`, such as `File_OpenLegacyPath` and `File_ReadLegacyHandle`.

| Call | |
|---|---|
| `rv_file_open(self, name, mode, &file)` | opens a path inside the folder with `RV_FILE_READ` or `RV_FILE_WRITE`. Writing creates a missing file and the folders above it. Writing does not truncate an existing file; delete it first to replace it |
| `rv_file_read`, `rv_file_write`, `rv_file_seek`, `rv_file_close` | work on the handle |
| `rv_file_read_async(self, file, out, bytes, done, arg)` | reads like `rv_file_read` on a task of its own and calls `done(arg, result, got)` on the UI task (API 2.26) |
| `rv_file_delete` | removes a file |
| `rv_folder_list(self, name, each, arg)` | calls `each(entry, is_folder, arg)` for every entry of a folder; `""` lists the data folder itself |
| `rv_content_open(self, name, &file)` | opens a file of a content folder for reading |
| `rv_content_list(self, name, each, arg)` | lists a content folder, or a folder inside it |
| `rv_firmware_open(self, &file)` | opens the booted firmware image for reading |

## Reads that keep the screen running

A hard disk sleeps a few seconds after its last access. The next read waits about 2 s while the disk spins up, and `rv_file_read` holds the UI for that time. `rv_file_read_async` reads on a task of its own, so the screen keeps drawing and taking input. `done` runs on the UI task once the data is in the buffer, with the result and the bytes read.

- The buffer, callback context and handle stay in use until `done` runs. One read runs per handle; other calls on the handle return `RV_CONFLICT` meanwhile.
- `rv_file_close` drops a queued read without its callback. It waits for a read already on the disk.
- Unloading a module cancels reads whose `done`, `out` or `arg` points into its image. Close the file before freeing heap storage used by a pending read.
- `done` has to be a function of a loaded module of the extension. The call returns `RV_BAD_ARGUMENT` for any other callback or if `done`, `out` or `arg` points into a module that is loading or unloading.
- Other file calls on the UI task wait for the disk while the reader task spins it up. That includes Apple's own reads, such as artwork.
- Up to 8 reads queue across all extensions. A further one returns `RV_CONFLICT`.
- `rv_file_open` and `rv_file_seek` stay synchronous. Opening a file can wake the disk too.
- The reader task starts with the first read and keeps 20 KiB of the heap from then on.
