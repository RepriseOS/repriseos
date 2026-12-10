# Build

An app's `Makefile` sets the variables below and includes `$(SDK)/eapp.mk`. `make SDK=/path/to/eapp-sdk` writes the package to `build/<ID>/`.

| Variable | |
|---|---|
| `ID` | The package's folder name, 1 to 32 UTF-8 bytes. Ids share one namespace with extensions |
| `NAME` | What Extras and Settings > RepriseOS Info list, at most 47 UTF-8 bytes |
| `KIND` | `game` or `app`, `game` by default. `eapp-pack --zip` uses it to pick `Reprise/Games/` or `Reprise/Apps/`. The folder you copy the package to decides where it is listed |
| `SOURCES` | C sources, built freestanding without a C library |
| `ICON` | A 55 x 55 8-bit RGB or RGBA PNG |
| `HEAP_KIB` | The app's heap in KiB, 5120 by default. The host treats larger values as 5120 |
| `VERSION` | The manifest's version, 1 to 31 printable ASCII characters |
| `AUTHOR` | Who made the package, at most 63 UTF-8 bytes |
| `REPOSITORY` | An `https://` URL of at most 167 characters where people report problems. One repository can hold several packages |
| `CREDITS` | The package's credits file, `credits.toml` beside the Makefile by default. See [Credits](#credits) |
| `FILES` | Data files copied into the package. Each keeps its relative path, and the app reads it by that path. A name that differs from another file's only in case is taken. The installer's bundle check takes at most 16 files per package, `NOTICE`, `COPYING` and any `COPYING.<name>` included |
| `IMAGES` | PNGs packed as RGB565 pictures. `art/tiles.png` becomes `art/tiles.eimg`. Transparent pixels become the colour key. `images.h` gets `EAPP_IMAGE_TILES`, `EAPP_IMAGE_TILES_WIDTH` and `EAPP_IMAGE_TILES_HEIGHT` |
| `IMAGES_ALPHA` | PNGs packed as RGBA4444 textures for [OpenGL ES](opengl.md) |
| `IMAGE_PACKS` | Pack names. `<name>_IMAGES` and `<name>_IMAGES_ALPHA` list each pack's PNGs. Each pack is written as `<name>.epak`. `images.h` gets `EAPP_PACK_<NAME>` and an `EAPP_PACK_<NAME>_<STEM>` index per entry. It also gets `EAPP_IMAGE_<STEM>_WIDTH` and `EAPP_IMAGE_<STEM>_HEIGHT` per entry |
| `MODULES` | Module names. `<name>_SOURCES` lists each module's sources, packed as `<name>.emod`. See [Modules](modules.md) |
| `NAMES` | A TOML file with the name per language, such as `de_DE = "Hallo"`. The keys are the locales under [Device](device.md). Each name holds at most 47 UTF-8 bytes. Other languages show `NAME`. Needs Python 3.11 |
| `EXTRA_CFLAGS`, `EXTRA_LDFLAGS` | Added to the compile and link flags |
| `LDLIBS` | Libraries linked between the app's objects and the runtime |
| `THUMB` | Set to any value to build the app's and its modules' sources as Thumb code. See [Thumb](#thumb) |
| `ARM_SOURCES` | Sources that stay ARM under `THUMB`. `<name>_ARM_SOURCES` does the same for a module |
| `EAPP_WERROR` | `-Werror` by default. Set to empty to turn off `-Werror` |

A generated source goes into `SOURCES` with its path, such as `gen/tiles.c`. Give it its own rule in the Makefile.

## The package

`eapp-pack` checks the image's header, entries and import list. It writes the package folder with `Manifest.plist`. Packages target the iPod classic and the nano 3G. The nano 3G is untested. `--zip` also writes a ZIP with the folder under `Reprise/Games/<id>/` or `Reprise/Apps/<id>/`. A packaging script of your own can import the Python module `eapp_package.py`.

## Credits

`credits.toml` names the package's copyright holders and licence, and each outside work the package contains. A build without it stops. `eapp-pack` writes two files from it: `NOTICE`, the Notice page, and `COPYING`, the Licence page. Settings > RepriseOS Info shows both. `Manifest.plist`'s `License` is the `[package]` licence.

```toml
[package]
copyright = ["2026 Your Name"]
license = "GPL-3.0-only"

[[part]]
name = "Example Game"
by = "Upstream Author"
source = "github.com/example/games, game.c"
used_for = "the game"
license = "GPL-2.0-or-later"
copyright = ["2014 Upstream Author"]
```

The keys and rules are those of an extension's `credits.toml` in the RVX SDK (`rvx-sdk/docs/credits.md`). For an eApp:

- `[package]` needs `license`: one SPDX id, an id `WITH` an SPDX exception, or `LicenseRef-<Name>` with `license_file`.
- `eapp-pack` adds the runtime every package links as a part: "eApp SDK runtime", MIT, with the copyright line of `LICENSE-MIT`. An MIT package and the runtime share one MIT section. A listed part of that name stops the build.
- A licence text with a paragraph longer than 24,000 bytes moves to a file in the package. When the Licence page passes six parts of 24,000 bytes, the largest texts move first, the package's own last. A moved text is the file `COPYING.<name>`, with its title, names and copyright lines. The Licence page keeps those and adds "Licence text: COPYING.<name>".

`python3 $SDK/credits.py check credits.toml --kind game` runs the checks. `python3 $SDK/credits.py pages credits.toml --kind game --name Hello` prints both pages. Both leave out the runtime part: its name and its MIT section count only when `eapp-pack` builds the package.

## Limits

| Limit | |
|---|---|
| Image | 1 MiB for code, data and bss. [Modules](modules.md) hold more code |
| Heap | `HEAP_KIB`, at most 5120 KiB |
| Open files | 12, data files and newlib descriptors included |
| Open folders | 4. [Files](files.md#folders) gives the depth and entry limits of a recursive listing |
| Sounds | 32 loaded, 8 playing |
| Save store | 4 slots, 100 KiB together |
| File picker | 64 files, labels of 42 characters |
| Text line | 63 glyphs in `eapp_draw_text_wrapped` |

## Thumb

`THUMB := yes` compiles the app's and its modules' C sources as Thumb code. Thumb code is smaller than ARM. Files in `ARM_SOURCES` or `<name>_ARM_SOURCES` stay ARM.

Some host functions return in ARM state. A Thumb caller crashes on that return. Thumb code calls the host through the SDK's functions. Only files in `ARM_SOURCES` may call host imports directly. The OpenGL ES functions are safe to call from Thumb code.

An app with its own link step adds `-mthumb` to its own compile rules. `THUMB` builds the runtime the way Thumb code needs.

## With a C library

The runtime supplies `memcpy`, `memmove`, `memset` and `memcmp`. `eapp_libc.h` declares them.

An app that needs newlib compiles `runtime/newlib_glue.c` with its sources. The app supplies `eapp_libc_write` and `eapp_libc_exit`. The glue maps:

- `malloc` to the app's heap,
- `open`, read only, to package files,
- `write` on the standard streams to `eapp_libc_write`,
- `exit` to `eapp_libc_exit`.

`eapp_libc_exit` must unwind to the current callback.

Do setup in `init`. The runtime skips `atexit` handlers, `.init_array`, C++ static constructors and constructor attributes.

To link such an app:

1. Leave `SOURCES` empty.
2. Write your own rule for `$(OUT)/$(ID).elf` with `EAPP_ARCH_FLAGS`, `EAPP_CFLAGS`, `EAPP_LDFLAGS`, `$(EAPP_STARTUP)` and `$(EAPP_RUNTIME)`. Link `-lgcc` and your libraries.
3. With modules, also link `$(OUT)/modules.ld`. `EAPP_LDFLAGS` carries `--build-id=md5` when `MODULES` is set.
4. Keep a library you build once, such as newlib, outside `$(OUT)`. `make clean` removes `$(OUT)`.

The app ships newlib's object code and notices.

`eapp.mk` turns that ELF into the image and the package. It links and packs the modules too.
