# Manifest

`manifest.toml` names the extension, its modules and its assets. The docstring of `manifest.py` in the SDK gives the full format with every rule.

| Key | |
|---|---|
| `id` | `[a-z][a-z0-9_-]{0,31}`; the file name before `.rvx`; the core stores the extension's settings under it. `reprise`, `core`, `rv` and ids starting with `rv-` or `rv_` are reserved |
| `name`, `description` | what Settings > Extensions shows; the description is one plain sentence. A [language file](translations.md) translates both under `["@manifest"]` |
| `version`, `author`, `license` | shown on the extension's page; `license` is `GPL-3.0-only`, see [Credits](#credits) |
| `repository` | an `https://` URL of at most 167 characters where listeners report problems; the crash screen shows it when the extension crashes |
| `api` | the oldest core API major.minor the extension runs on, see [Versions](modules.md#versions) |
| `category` | where Settings > Extensions lists it: `effects`, `media`, `codecs`, `display`, `system` or `other`; not for a library |
| `library` | optional: `true` for a library, which other extensions call and Settings > Extensions lists under Libraries; see [Libraries](modules.md#libraries) |
| `stability` | optional: `alpha`, `beta` or `stable`, the author's word |
| `note` | optional: one line under the version, such as "Ported from Rockbox" |
| `content` | optional: a folder under `/Reprise/` the extension reads, or a list of up to four. A name is a capital letter and 1 to 15 lower-case letters or digits, such as `Themes`. `Extensions`, `Data`, `Settings`, `Firmware`, `Crashes`, `Logs` and `Cache` are the core's. RepriseOS creates a missing folder when the extension starts. One extension owns a folder: a second extension that names it fails to start |
| `capabilities` | what the extension uses of the iPod, see [Capabilities](#capabilities) |
| `memory` | optional: the most memory the extension should hold, such as `256k` or `1m`, see [Memory](#memory) |
| `writes` | optional: up to eight files and folders on the disk the extension writes to, such as `/iPod_Control/iTunes`. A `*` at the end stands for the rest of a name, as in `/playback-v3*`. See [Files](files.md#writing-outside-the-data-folder) |
| `[libraries]` | optional: two lists, `required` and `optional`, of the library ids whose functions the modules call; at most four ids in all; see [Libraries](modules.md#libraries) |
| `exports` | a library's functions, by C name |
| `[[module]]` | one table per module, at most 15. The first is `name = "main"`, `trigger = "always"`. Leave that table out when it has no other key. Each other one has a unique `name` (`[a-z0-9_-]+`), a `trigger` of `screen` or `manual`, for `screen` a `screens` list of the screen ids that load it, and optionally `preload`, see [Triggers](modules.md#triggers), and `events`, see [Events](events.md) |
| `[[asset]]` | `name`, `file`, and optionally `kind`, `preload` and `compress`, see [Assets](assets.md) |
| `[[site]]` | a raw hook site, see [Raw sites](raw-sites.md) |

Extensions lists a category it has no row for under Other.

```toml
id = "balance"
name = "Balance"
description = "Shift the sound towards the left or right ear in decibel steps, or play one ear only."
version = "0.1.0"
author = "Your Name"
license = "GPL-3.0-only"
repository = "https://github.com/RepriseOS/extensions"
api = "3.0"
category = "effects"

[[module]]
name = "main"
trigger = "always"

[[module]]
name = "editor"
trigger = "screen"
screens = ["editor"]

[[asset]]
name = "settings-balance"
file = "assets/settings-balance.png"
kind = "icon"
```

## Capabilities

`capabilities` lists what the extension uses of the iPod. The packer compares the list with the calls the modules make. When the two differ it stops and prints the right list. Every extension can read the calendars, contacts, photos and files on the iPod. This needs no capability.

| Capability | An extension needs it for |
|---|---|
| `interface` | `rv_interface_set`, `rv_interface_lock_set`, `rv_interface_recording_set`, `rv_stock_screen_replace`, `rv_menu_row` and `rv_menu_row_select` |
| `player` | `rv_player_`, `rv_queue_` and `rv_radio_`. The inline helpers of `rv_media.h` need none |
| `stock-settings` | `rv_stock_setting_`, `rv_stock_menu_item_` and `rv_stock_date_time_set` |
| `alarms` | `rv_alarm_` and `rv_sleep_timer_` |
| `usb` | `rv_usb_` |
| `accessory` | `rv_accessory_` |
| `pcm` | `rv_pcm_` |
| `look` | the colours and the selection bar of the pages extensions draw, `rv_ui_look_set` |
| `manage-extensions` | `reprise_extension_logging_set`, `reprise_extension_smooth_motion_set`, `reprise_extension_startup_set` and `reprise_restart`. The last two answer only the extension `extension-management` |
| `raw-sites` | a `[[site]]` |
| `files-write` | `writes` |
| `background` | work that goes on while the screen is dark. The `minute` event comes in the dark with it, see [Events](events.md#in-the-dark). Repeating timers run in the dark in any case. Declare it for them too. The packer takes the author's word for it |
| `smooth-motion` | a canvas with `tick_ms` under 33, see [Canvases](ui.md#canvases). The extension's page gets a Smooth Motion switch. The packer takes the author's word for it |

## Memory

`memory = "256k"` helps to find a leak. When the extension holds more, RepriseOS writes a warning to its [log](logging.md), once after each start of the iPod:

```
W used 270 KB of memory, the manifest says 256 KB
```

- The extension runs on and still gets memory.
- The extension needs the Logging switch, and it has to be on. A full log buffer drops the warning like any other line.
- The count holds the loaded modules, `rv_alloc`, assets, open files, timers, settings and the log's buffer. Memory from Apple's functions is not in it.
- Set it a little above the most the extension holds in use. Open every screen before you read the number.
- `reprise_extension` gives the memory an extension holds now and the most it held.

## Credits

`credits.toml` beside the manifest names the extension's copyright holders and the outside works it contains. The packer writes the Notice and Licence pages from it; see [Credits](credits.md). An extension is GPL-3.0-only. Every module links the SDK's `rv_libc.c` and `rv_canvas.c`. Every module runs as part of the core. Both files and the core are GPL-3.0-only.
