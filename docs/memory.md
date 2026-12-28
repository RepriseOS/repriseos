# Memory

The runtime adjusts Apple's memory policy at boot, before the extensions start.
The rules apply when Previous is held at start too.
The code is in `core/runtime/memory/`. The comments in its files have the
reasoning. `storage.c` tells flash adapters from Apple's hard disks by the ATA
IDENTIFY data.

| Rule | What it does |
| --- | --- |
| Cache budget | Sizes the block cache after the library import as max(heap total - import cost - reserve, floor): 14/14 MiB on a hard disk as Apple does, 24/6 MiB on flash. Also releases the four sorted orders the import builds and never reads, 4 bytes per track each |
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
free, and one of 70,000 such tracks with 3.6 MB free. These numbers come from the
emulator with 64 MB of RAM.

## Boot code

Functions marked `RVX_BOOT` (`core/runtime/internal.h`) run only while the
extensions start. The linker places them behind the rest of the runtime.
`cfw_rvx_boot` gives their memory back to the heap at its end. The build fails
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
keeps 9,268 bytes of the runtime off the heap while Info is closed.

## Core libraries

Functions of the SDK that few extensions import are core libraries. A library
is a module in the asset trailer like an overlay, built from the files of
`core/runtime/libraries/<name>/`. Its exports are the functions of
`rvx-sdk/core.toml` those files define. The runtime reads it while the first
extension that imports one of them loads (`core/runtime/loader/library.c`). It
stays until the restart, unless no extension that imports from it started. The
read happens at boot or behind the read of the importing module, so a hard disk
never spins up for it. `log` is the exception described below. An extension
sees no difference.

No extension imports from `indicators`. It loads at boot when a started
extension declares Now Playing indicators.

`log` holds the extension log behind `rv_log_write`, `rv_log_start` and
`rv_log_flush`. It loads when the Logging switch of an extension is on: at
boot, or when the switch turns on, which reads the disk.

| Library | Functions | Bytes in memory when loaded |
| --- | --- | --- |
| `accessory` | `rv_accessory_*` | 11,328 |
| `alarms` | `rv_alarm_*` | 1,848 |
| `indicators` | none: the indicators an extension declares | 2,448 |
| `log` | none: the extension log | 2,724 |
| `medialist` | `rv_media_list_menu`, `rv_media_list_select` | 1,508 |
| `pcm` | `rv_pcm_*` | 1,700 |
| `settings` | `rv_stock_*` | 2,816 |
| `usb` | `rv_usb_capabilities`, `rv_usb_open`, `rv_usb_close`, `rv_usb_submit` | 6,780 |

With none of them loaded the runtime keeps about 28 KB off the heap. The
picker and the disk holder (`rv_usb_watch`, `rv_usb_select`,
`rv_usb_hold_disk`) stay in the runtime.
