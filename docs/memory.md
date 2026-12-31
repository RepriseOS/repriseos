# Memory

The runtime adjusts Apple's memory policy at boot, before the extensions start.
The rules apply when Previous is held at start too.
The code is in `core/runtime/memory/`. The comments in its files have the
reasoning. `storage.c` tells flash adapters from Apple's hard disks by the ATA
IDENTIFY data.

| Rule | What it does |
| --- | --- |
| Cache budget | Sizes the block cache after the library import as max(heap total - import cost - reserve, floor): 14/14 MiB on a hard disk as Apple does, 24/6 MiB on flash. Also releases the four sorted orders the import builds and never reads, 4 bytes per track each, and the shuffle order of every music playlist, 4 bytes per song in it |
| Read-ahead floor | Below a 14 MiB cache the media player's read-ahead minimum becomes max(cache - 8 MiB, 2 MiB), so a game's 8 MiB still fits beside it |
| Showcase budgets | The main-menu showcases (the pane covers of Music, Videos, Podcasts and Photos) keep their blocks to themselves. After Apple splits its 12 blocks over them, their budgets shrink to the cache minus the read-ahead and 2 MiB, largest first and at least one block each, which leaves blocks for a screen with its own artwork client, such as Genius Mixes. From a 10 MiB cache up, and on hard disks, the budgets stay Apple's |
| Pool slots | Fixed-pool slots round to 8 bytes instead of 16; ArtworkDB thumbnail records take 40 bytes instead of 48 |
| Game blocks | When the eApp block manager asks for a game's blocks, the cache first grows so the request fits beside what the other clients keep, as far as the heap allows with 1 MiB left; after the release the unassigned blocks above the import size go back to the heap |
| Game end | After a game that played its own tracks, Play resumes the music the player holds. The App and Now Playing take the player's current item when the game ends |
| Position scan | List positions come from scanning the order instead of Apple's address index beside it, 8 bytes per entry and as large as the library for a play-all queue |
| Artwork sharing | While the ArtworkDB loads, an image whose thumbnail chain matches one already loaded shares that chain and its thumbnails and image record go back to their pools; tracks that named the dropped image get the first image's id |
| Import cleanup | A song whose private extension record is empty goes back to the shared one, 48 bytes per track |
| Fixed pools | Allocating and freeing a record remember the last useful chunk of a long pool. Apple walks the whole chunk list |
| Playlist import | Adding tracks to one playlist clears its cached orders once. Apple clears them for every track |
| Play all | Filling an empty playing list clears its cached orders and notifies once, at the first track, and clears them again at the end. Apple does both for every track |
| Search and lists | The arrays of the Search screen exist only while it is open. Leaving a list frees the empty row arrays |

Separately, sixty constant words written by the recipe
(`core/resident/library/trackcount.c`) widen the track count of a media-list node
to 32 bits, so libraries over 65,535 tracks import. The word starts at
`MediaEntry_groups`. The container count moves to the unused upper half of
`MediaEntry_flags`. The symbols header keeps Apple's layout.

## Library size

With artwork for every track, Apple's firmware stops playing at about 35,000
tracks. The import and the 14 MiB cache leave no heap for the screens. With these
rules a library of 50,000 such tracks plays on flash storage with 14.0 MB of heap
free. Larger libraries use the [library pager](#library-pager):

| Tracks | Free heap on the main menu | Lowest free heap |
| --- | --- | --- |
| 70,000, estimated | 14.1 MB | 8.3 MB |
| 80,000 | 10.5 MB | 4.0 MB |

The lowest value comes from a test that plays all songs shuffled and opens Songs,
Artists, Albums and Cover Flow. The estimated limit for such use is about 85,000
tracks. These numbers come from the emulator with 64 MB of RAM and flash storage.
The libraries have the sorted orders iTunes writes. Without them 80,000 tracks
leave 2.8 MB at the lowest point.

## Library pager

A library of more than 65,524 tracks on flash storage keeps part of its data in
`/Reprise/Cache/Core/library.swap`: the title strings, the large sorted orders and
the ArtworkDB's thumbnail records. Their addresses lie in a 32 MiB window that
Apple's memory map leaves empty. 32 pages of 4 KiB are in memory at a time,
more during a sort. An access to another page loads it from the file
(`core/runtime/libraries/pager/`). A smaller library and a hard disk load as
before, and the pager's code stays on the disk.

Apple's importer skips the sorted orders iTunes wrote for a list of more than
65,524 tracks. A paging library reads them, so its lists open without a sort
of the titles.

A page takes about 20 ms to load on an iPod. The titles therefore lie in the
file in the order of the Songs list: the rows of one screen share a page. The
import copies them to that order when all titles fit in the heap at once. A
list that scrolls loads eight pages in one read, and a sort up to 64.

A sort reads the titles in random order. For that time the pager takes up to
6.4 MB more heap for pages and stops while 1 MiB is free. A library without a
stored title order sorts its titles at the end of the import when all of them
fit in that room. Otherwise the first list that needs the order sorts them,
which can take very long.

In the emulator a library of 80,000 tracks with artwork for every track plays
from Songs with 5.5 MB of heap free. 7.5 MB of its data are in the file.

| Flash writes | When |
| --- | --- |
| 32 MiB of zeros | Once, when the file is made. It keeps its size |
| The moved data, once | Each library import: a start, or the end of disk mode |
| The titles in list order | An import after a change to the titles. The same titles write nothing |
| A changed page | When it leaves memory. Browsing and playback change none |

The file is made only when 16 MiB of the disk stay free behind it. Without that
room the library loads without the pager.

The file closes before Apple flushes a volume, which happens before disk mode
and before a restart. A page that fails to load ends on the error screen.
After such a crash the next start loads the library without the pager, once.

## Boot code

Functions marked `RVX_BOOT` (`core/runtime/internal.h`) run only until the menu
starts. The linker places them behind the rest of the runtime. `rvx_boot_end`
gives their memory back to the heap at the UI's first message. The build fails
when any other function refers to them, or an overlay or a library does.

## What an extension keeps

The runtime keeps one heap block for each installed extension besides its loaded
modules (`core/runtime/loader/inspect.c`). It holds the module catalog, the texts
of the manifest and the raw hook sites. Extensions with the same author, licence,
repository, version or notice share that text.

A hook site gets its chain at the first bind (`core/runtime/hooks/hooks.c`). The
chain stays until the restart. Chains and bindings share blocks, so many of them
cost one heap header.

## Core overlays

The screens of Settings > RepriseOS Info are a core overlay. An overlay is a
module in the asset trailer of `reprise.bin`, built from the files of
`core/runtime/overlays/<name>/`. It holds the screens named `<name>` and
`<name>.*`. The runtime loads it when one of them opens and frees it once none
is open (`core/runtime/loader/overlay.c`). The build links it against the runtime
and writes two lists of word offsets. One adds the overlay's address, the other
the runtime's. The Info row and its pane stay in the runtime. The overlay
keeps 9,436 bytes of the runtime off the heap while Info is closed.

## Core libraries

Functions of the SDK that few extensions import are core libraries. A library
is a module in the asset trailer like an overlay, built from the files of
`core/runtime/libraries/<name>/`. Its exports are the functions of
`rvx-sdk/core.toml` those files define. The runtime reads it while the first
extension that imports one of them loads (`core/runtime/loader/library.c`). It
stays until the restart, unless no extension that imports from it started. The
read happens at boot or behind the read of the importing module. A hard disk that
sleeps starts for it when that module comes from the module cache. Two libraries can also load later: `log`, described
below, and `medialist`, when an extension puts its screen in place of a
media list. An extension sees no difference.

`pages` also loads when an extension binds a canvas to one of Apple's screens
(`RV_BINDINGS`). It then stays until the restart. While such a canvas draws a list of
the library or Search, it keeps the last rows it read in a block of about 5 KB. A canvas keeps the icons `rv_indicator_get` loaded
until it closes, each at most 448 bytes and a header.

An open page of a note keeps a copy of its text, title and links until it closes. The iPod
reads the first 4 KB of a note. Notes opened from a link each keep their own.

No extension imports from `indicators`. It loads at boot when a started
extension declares Now Playing indicators.

`log` holds the extension log behind `rv_log_write`, `rv_log_start` and
`rv_log_flush`. It loads when the Logging switch of an extension is on: at
boot, or when the switch turns on, which reads the disk.

`pager` holds the library pager. It loads when a library that pages starts to
import. Its pages and tables take 230 KB of heap more.

`trial` holds the trial start of an interface. It loads at boot when an extension
with the capability `interface` starts, and when Previous is held at boot after an
interface ran.

| Library | Functions | Bytes in memory when loaded |
| --- | --- | --- |
| `accessory` | `rv_accessory_*` | 11,336 |
| `alarms` | `rv_alarm_*` | 2,304 |
| `battery` | `rv_battery_get`, and the `battery` event | 1,576 |
| `calendar` | `rv_calendar_*` | 3,700 |
| `clocks` | `rv_clock_*`, `rv_stopwatch_*` | 1,644 |
| `contacts` | `rv_contact_count`, `rv_contact_field` | 668 |
| `covers` | `rv_cover_get`, `rv_photo_album_*`, `rv_photo_picture_get`, `rv_contact_photo_get` | 8,244 |
| `events` | `rv_event_*`, and the events a manifest lists | 5,680 |
| `indicators` | none: the indicators an extension declares | 2,452 |
| `log` | none: the extension log | 2,728 |
| `medialist` | `rv_media_selection_model`, `rv_media_list_get`, `rv_media_row`, `rv_media_menu_*`, `rv_media_row_select` | 10,132 |
| `moves` | none: `RV_TRANSITION_COVER` to `RV_TRANSITION_DRAWN` and `transition_over` | 2,036 |
| `pager` | none: the library pager | 7,508 |
| `pages` | `rv_interface_set`, `rv_interface_lock_set`, `rv_interface_recording_set`, `rv_recording_*`, `rv_page_*`, `rv_disk_usage_get`, `rv_context_view`, `rv_view_*`, `rv_interface_disable`, `rv_indicator_get`, `rv_stock_screen_open`, `rv_calendar_day_open`, `rv_photo_slideshow_open` | 42,152 |
| `pcm` | `rv_pcm_*` | 1,712 |
| `player` | `rv_player_*`, `rv_queue_*`, `rv_media_records_get`, `rv_media_record_item`, `rv_media_selection_records` | 7,856 |
| `radio` | `rv_radio_*` | 1,884 |
| `settings` | `rv_stock_*` | 3,036 |
| `titlebar` | `rv_gfx_title_bar` | 1,476 |
| `transitions` | `rv_move_*` | 14,744 |
| `trial` | none: the trial start of an interface | 1,644 |
| `usb` | `rv_usb_capabilities`, `rv_usb_open`, `rv_usb_close`, `rv_usb_submit` | 6,780 |

`covers` holds up to 384 KB of covers and photos while a canvas shows them, one empty cover
per size, and 21 KB more while it loads. Two seconds after another screen covered
the canvas only the pictures on it stay, at most 150 KB for a screen where none
overlap. They go too when less than 1 MB of the heap is free. After the canvas
closed none stays.

The photo of a contact takes its text beside that while it loads, at most 128 KB. For the
moment it is decoded it takes up to 360 KB more, 170 KB for a square one, and about 70 KB for
the tables of Apple's decoder. With less free it is decoded smaller.

A drawn move between two canvases keeps a copy of one canvas and a second bitmap while it
runs, 563 KB together with a title bar and 614 KB on full-screen canvases.

With none of them loaded the runtime keeps about 76 KB off the heap. The
picker and the disk holder (`rv_usb_watch`, `rv_usb_select`,
`rv_usb_disk_hold`) stay in the runtime.
