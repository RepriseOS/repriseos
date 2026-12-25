# Building

## Requirements

- Python 3.11 or newer, Git, Make, Perl and a host C compiler.
- Rockbox's `arm-elf-eabi-` GCC 9.5.0.
- Cargo, libusb and pkg-config for the Rust tools.

macOS needs the Xcode Command Line Tools. Linux needs the libusb development
headers.

## Firmware

```sh
python3.11 tools/setup.py
cargo build --manifest-path host/Cargo.toml --release -j 8
python3.11 tools/import_inputs.py --ipsw /path/to/iPod_38.2.0.5.ipsw \
  --osos /path/to/osos.bin --aupd /path/to/aupd-body.bin \
  --out /path/to/new-inputs
python3.11 tools/build.py --inputs /path/to/new-inputs --nor /path/to/device-nor.bin \
  --cross-prefix /path/to/bin/arm-elf-eabi-
```

`tools/setup.py` puts the pinned dependencies in `vendor/`. The checksums of the
Apple inputs are in [`firmware/apple.json`](../firmware/apple.json). Results go to
`build/`, intermediate files to `.build/`.

The default target is `all`. It builds `reprise.bin`, `loader.bin` and the
bootloader files.

| Target | Result | Needs Apple inputs |
| --- | --- | --- |
| `osos` | `reprise.bin` | yes |
| `loader` | `loader.bin` | yes, and the iPod's NOR |
| `osos-recipe`, `loader-recipe` | JSON recipe and compiled data | no |
| `bootloader` | Rockbox bootloader, its installer and its uninstaller | no |

`loader.bin` contains the identity of one iPod. Never copy it to another one.

`reprise.bin` and `loader.bin` can be replaced in disk mode, in
`/Reprise/Firmware/`. If the two files are at the top level of the disk, run
RepriseOS Installer once first. It replaces the bootloader.

## Release bundle

```sh
python3.11 tools/release.py --cross-prefix /path/to/bin/arm-elf-eabi- --jobs 8
```

This writes `build/releases/classic/repriseos.zip` and the RVX SDK archive. It
needs no Apple firmware. The bundle holds compiled patches, recipes, the
bootloader installer and uninstaller, the USB helper and the list of default
extensions. It needs RepriseOS Installer 0.4.0 or newer. RepriseOS Installer combines it with the
Apple firmware and the iPod's own NOR.

Published releases carry a signed manifest. A local bundle is checked by hash and
compatibility only.

## Tests

```sh
python3.11 -m unittest discover -s patching/tests
python3.11 -m unittest discover -s tools/tests
python3.11 -m unittest discover -s usb-helper/tests -p '*test.py'
cargo test --locked --manifest-path host/Cargo.toml -j 8
```
