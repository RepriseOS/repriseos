# RepriseOS

RepriseOS adds an extension system to Apple's original iPod firmware. This
repository holds the core, the extension SDK, the boot chain and the host tools.

## Compatibility

- iPod Classic 6G, 6.5G and 7G.
- FAT32, or clean, case-insensitive HFS+ on a supported iPod disk layout.

Every build is based on Apple firmware **2.0.5**. The Apple firmware installed
on the iPod can be older.

## Install

Download RepriseOS Installer from [the website](https://repriseos.com/download/)
or [GitHub releases](https://github.com/RepriseOS/installer/releases) and follow
its DFU instructions. It asks for `iPod_38.2.0.5.ipsw`. It downloads everything
else.

Hold a button at startup to choose the system:

| Button | System |
| --- | --- |
| None | RepriseOS |
| Previous | RepriseOS without extensions |
| Menu, or the Hold switch on | Apple OS |
| Play/Pause | Rockbox |

[Boot sequence](docs/boot.md) has the details and what to do after a crash.

<a id="revola-extensions"></a>
<a id="features"></a>

## Extensions

Features such as themes, the equalizer and homebrew are extensions. Browse them
in the [extension catalog](https://repriseos.com/extensions/) and install them
with **Manage extensions** in RepriseOS Installer. Restart the iPod to load them.

To install one by hand, copy its `.rvx` file and the libraries it needs to
`/Reprise/Extensions/`, eject and restart. RepriseOS also loads extensions from
`/Revola/Extensions/`. If both folders hold the same extension, the one in
`/Reprise/Extensions/` loads.

The [RVX SDK](rvx-sdk/README.md) builds new ones. Games and apps use the
[eApp SDK](https://github.com/RepriseOS/eapp-sdk).

## What the core does

- Loads extensions and gives them menus, settings, screens and files.
- Shows a crash screen and saves a report. The next start skips the extension that
  crashed.
- Plays libraries that are too large for Apple's firmware: up to about 80,000 songs
  with artwork on flash storage ([library size](docs/memory.md#library-size)).
- Plays songs stored outside `iPod_Control` ([song locations](docs/music-locations.md)).
- Shows the notices and licences of everything installed in **Settings > RepriseOS Info**.

## Repository layout

| Path | Contents |
| --- | --- |
| `core/` | The core. `resident/` holds the patches that always stay in memory, `runtime/` loads extensions, `apple/` declares Apple's functions |
| [`rvx-sdk/`](rvx-sdk/README.md) | Headers, build tools, examples and guides for extensions |
| `boot/` | What runs before Apple's OS: companion loader, HFS+ reader and Rockbox bootloader patches |
| `usb-helper/` | File transfer and verification while the iPod is in DFU mode |
| [`host/`](host/README.md) | Rust libraries and the `reprise` command-line tool |
| `tools/` | Firmware build, releases and tests |
| `firmware/` | Checksums of the Apple inputs and the default extensions |
| [`docs/`](docs/README.md) | Building, boot, memory and song locations |

Symbols and notes on Apple's firmware are in
[RepriseOS/reversing](https://github.com/RepriseOS/reversing).

## Build

See [Building](docs/build.md).

## Credits

- [Rockbox](https://github.com/Rockbox/rockbox) provides the bootloader,
  dual-boot installer and uninstaller, hardware drivers for the USB helper,
  and audio decoders used by the codec extensions.
- Serge “q3k” Bazanski's [wInd3x](https://github.com/freemyipod/wInd3x)
  is the source of the BootROM exploit, DFU protocol, and payload assembler
  code we ported from Go to Rust in `reprise-device`.
- giek2000's [iPod Classic firmware research](https://github.com/giek2000/ipod-classic-firmware-research)
  helped inspire RepriseOS.
- [Emmanuel Peralta](https://github.com/manz) for reverse engineering the iPod's
  SM1 audio engine and developing [x17](https://github.com/manz/x17), the
  assembler and emulator behind our hardware-accelerated audio playback.
  Check out [Chikuma](https://chikuma.ringum.net/), his clean-room
  reimplementation of the original iPod Classic firmware.

The contributor lists on the Notice pages come from the commit history. A
workflow updates them after each merge.

## Support

♥ [Support on Ko-fi](https://ko-fi.com/lgreitis). Help fund my questionable iPod purchases.
