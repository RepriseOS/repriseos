# Files

One set of calls reads and writes every file. The start of the name says where the file is.

| Name | Place | Writing |
|---|---|---|
| `presets/rock.bin` | the extension's data folder, `/Reprise/Data/Extensions/<id>/` | yes |
| `cache:covers/a.bin` | the extension's cache folder, `/Reprise/Cache/Extensions/<id>/` | yes |
| `content:Themes/a.rvt` | a folder the manifest lists in `content`, `/Reprise/Themes/` | no |
| `asset:song` | an asset with `compress = false` and `preload = "never"` | no |
| `firmware:` | the booted firmware, `/Reprise/Firmware/reprise.bin` | no |
| `/iPod_Control/iTunes/iTunesDB` | the disk from its root | where `writes` allows it |

Names are UTF-8. `/` and `\` both separate folders. A part cannot be empty and cannot end in a dot or a space. A name has at most 257 bytes with its folder. A disk name cannot reach `/Reprise`.

The cache folder is for files the extension can make again. The user may delete `/Reprise/Cache` at any time. Settings, saves and anything the user made belong in the data folder.

eApp games and apps keep their data in `/Reprise/Data/Games/gamedata_RW/<id>/` and `/Reprise/Data/Apps/appdata_RW/<id>/`. The calls on this page do not reach those folders.

| Call | |
|---|---|
| `rv_file_open(self, name, mode, &file)` | opens a file with `RV_FILE_READ` or `RV_FILE_WRITE` |
| `rv_file_read`, `rv_file_write` | work at the handle's position and move it |
| `rv_file_seek`, `rv_file_size` | set the position, give the size |
| `rv_file_close(self, file)` | closes the handle |
| `rv_file_delete(self, name)` | deletes a file |
| `rv_file_list(self, name, each, arg)` | calls `each(entry, is_folder, arg)` for the entries of a folder until it returns 0 |
| `rv_file_async(self, when, work, done, arg)` | runs file work off the UI task |
| `rv_file_async_cancel(self, arg)` | drops that work |

`RV_FILE_WRITE` creates a missing file and its folders. It keeps the content of an existing file. Seek to the size to append. Delete the file first to replace it.

`rv_file_read` returns `RV_OK` with fewer bytes at the end of the file.

Opening an asset reads no disk. Its first read opens the extension's file.

## Results

| Result | Meaning |
|---|---|
| `RV_NOT_FOUND` | the file or a folder above it is missing |
| `RV_READ_ONLY` | the extension can only read there |
| `RV_CONFLICT` | the file is open elsewhere, or another task uses the handle |
| `RV_DISK_ERROR` | the disk failed or is full |
| `RV_BAD_ARGUMENT` | the name or the handle is not valid |

## Content folders

`content = "Themes"` in the manifest names a folder the listener copies files to. RepriseOS creates `/Reprise/Themes/` when the extension starts. A folder has one owner. A second extension that names it does not start. It shows Conflict in Settings > Extensions.

## Writing outside the data folder

List the files and folders in the manifest:

```toml
capabilities = ["files-write"]
writes = ["/.scrobbler.log", "/playback-v3*"]
```

A folder covers everything inside it. A `*` at the end covers every name with that start.

## The file of a track

`MediaItem_GetPath` gives a path without a separator in front, such as `iPod_Control\Music\F00\ABCD.mp3`. Put a `/` in front of it. Destroy the string with `NativeString_Destroy`.

The location of a track in the iTunesDB has `:` between its parts, as in `:iPod_Control:Music:F00:ABCD.mp3`. Replace each `:` with `/`.

## Work off the UI task

Flash storage stays on while the backlight is on, for up to 30 s after the last input. A call that wakes it takes about half a second. A hard disk sleeps a few seconds after its last use. The next file call waits about two seconds. On the UI task the screen stands still for that time.

`rv_file_async` runs `work(arg)` on a task of the core. `done(arg, result)` then runs on the UI task with the value `work` returned.

```c
static int read_header(void *arg)
{
    struct header *h = arg;
    struct rv_file *file;
    uint32_t got = 0;
    int result = rv_file_open(self, "content:Themes/a.rvt", RV_FILE_READ, &file);
    if (result != RV_OK)
        return result;
    result = rv_file_read(self, file, h->bytes, sizeof h->bytes, &got);
    rv_file_close(self, file);
    return result == RV_OK && got == sizeof h->bytes ? RV_OK : RV_DISK_ERROR;
}

rv_file_async(self, RV_FILE_WHEN_NOW, read_header, header_ready, header);
```

`work` uses file calls and its own memory. It calls nothing of the screen, the player or the settings. All extensions share the task. The task starts with the first work and keeps 20 KiB of the heap from then on.

A handle takes one call at a time. A call of another task on it returns `RV_CONFLICT` meanwhile.

Use `RV_FILE_WHEN_DISK_RUNS` to save data. The work waits until the disk runs for something else. RepriseOS runs it before the iPod sleeps, before disk mode and before a restart. It also runs before the module unloads. A module that unloads during disk mode loses it. A crash loses work that still waits.

A sleep waits up to 10 seconds for work that runs. Longer work adds a line to the extension's log. Disk mode starts only after running work has ended, however long it takes.

`work` and `done` are functions of a loaded module of the extension. A module cannot start work in its entry function.

Call `rv_file_async_cancel` before you free `arg`. With `NULL` it drops the work that was given `NULL`.

## Disk mode

RepriseOS closes every file on the disk when disk mode starts. A call on such a handle returns `RV_DISK_ERROR`. Close it and open the file again. Work of `rv_file_async` waits until disk mode ends.
