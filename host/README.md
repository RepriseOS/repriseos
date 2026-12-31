# Reprise host tools

Rust libraries and CLI for iPod firmware and device operations.
See [current hardware support](../README.md).

- `reprise-device`: DFU checks, NOR backups, AES decryption, storage inspection,
  verified file uploads, and bootloader installation.
- `reprise-bundle`: signed downloads, local ZIP loading, IPSW/AUPD preparation,
  and firmware assembly.
- `reprise-cli`: command-line access to device and bundle operations.

Requires Rust, libusb, and pkg-config. Run from `host/`:

```sh
cargo run -- --help
cargo run -- devices
cargo run -- check
cargo run -- nor-dump --output nor.bin
cargo run -- mac-dfu-guard
cargo run -- debug info
cargo run -- firmware inspect --ipsw /path/to/firmware.ipsw
cargo run -- firmware extract --ipsw /path/to/firmware.ipsw --output osos.img1
cargo run -- decrypt --input osos.img1 --output osos-body.bin
cargo test --workspace -j 8
```

Device commands other than `debug` use BootROM DFU. Select an iPod with
`--device BUS:ADDRESS`; use `--json` for machine-readable results.
Decryption outputs the IMG1 body with AES padding. Raw ciphertext accepts
`--skip-bytes`, `--offset`, and `--size`.

On macOS, `AMPDevicesAgent` sends Apple's recovery image to an iPod in BootROM
DFU, which leaves it in recovery mode. The agent and Finder's
`AMPDeviceDiscoveryAgent` skip devices while their `ignore-devices` user default
is true, so DFU commands set it in both domains while they run and put the
previous values back afterwards. The previous values go to `mac-dfu-guard.plist`
under the installer's application support directory, a lock on
`mac-dfu-guard.lock` marks a live session, and a start restores a marker whose
lock is free. A restore only touches keys that are still `true`. The iPod is
unprotected between commands and while it enters DFU, so run
`reprise mac-dfu-guard` in a second terminal first and stop it with Ctrl-C when
done. Only one holder exists at a time; DFU commands refuse to run while the
desktop installer holds the keys.

`reprise debug` talks to an iPod running the Developer Tools extension, over vendor
control requests in normal mode. `reprise debug --help` lists the commands.
Turn on Debugging in Settings > Developer > USB Debug first. The iPod does not answer while
it is off. While Debugging is on, connecting USB does not enter disk mode. Disk
Mode in Settings > Developer > USB Debug, or `reprise debug disk-mode on`, lets a computer
mount the iPod.

`reprise debug mount` mounts the iPod once, and `reprise debug unmount` ejects it.
The iPod keeps its disk after the eject, and Debugging goes on without a restart.
`reprise debug install` copies `reprise.bin`, `loader.bin`, `.rvx` and `.rvt` files
to the iPod and restarts it. With a compatible core the iPod restarts on eject before loading the library.
Themes alone and `--no-restart` keep the normal library reload. These commands run on
macOS and Linux, with one iPod connected. Linux needs `udisksctl` and `busctl`.

The wire protocol is in the extension's
[PROTOCOL.md](https://github.com/RepriseOS/extensions/blob/main/extensions/developer-tools/PROTOCOL.md).

| Command | Limits |
|---|---|
| `scroll` | injects wheel movements, not exact row counts; it synchronises against Apple's wheel state and refuses firmware other than the pinned image |
| screen parsing, `goto` | describe and navigate the current UI; a screen check and a later input are not atomic. Scrolling Now Playing changes volume |
| `time-site` | stops timing after success or failure; if the stop is not acknowledged the command fails and warns that timing may still be active |

### Performance and diagnostics

With Developer Tools 0.2.4, run `reprise debug metrics --watch` to sample performance,
memory and audio twice a second. The display switches stay as
you set them. Stop with Ctrl-C. The device stops collecting USB metrics after three
seconds without a request. The buffer minimum covers only the samples received.
An idle queue can still contain PCM. Underruns count whole buffers filled with silence.

For battery testing, unplug the cable, select Settings > Developer > Record,
choose the metrics and duration, then select Start. With Location set to Memory,
reconnect after recording and run `reprise debug recording`. Restarting clears
the in-memory result. Disk also saves a JSON summary in
`/Reprise/Data/Extensions/developer-tools/Recordings/`. Read a shared file
offline with `reprise debug recording --file PATH`. The four CPU counts are
samples at levels 0 through 3, fastest first. The timer follows the UI task
and can miss stalls. Unselected groups are omitted or null. The command highlights
intervals with slow frames or underruns. Add `--json` for the full timeline from
either source. Developer Tools 0.2.3 files still open with summary data only.

Starting with 0.2.5 the device stores numeric layout IDs. The CLI adds
`screen` and `peak_screen` for known resources from the matching firmware header,
including when opening older files. Unknown IDs stay numeric. Use the hex ID
to search `symbols/osos-2.0.5.h` in RepriseOS/reversing. Runtime layouts can
change between boots. With the optional SDK 2.74 lookup, Developer Tools
0.2.6 also saves declared extension screens as `package/screen`.

The text report shows game entry, the first available callback time, new section
names and changes in VM location even when there's no slow UI frame. JSON
includes every sampled row. The `game` field is
the Games list title at sample time. With CPU metrics, `game_callback_us` is
the latest game callback duration rounded up to 100 microseconds. It can
repeat across samples and misses intervening callbacks. UI frame counts and
peaks do not measure game rendering. Games do not expose a common level or
scene identifier.

Developer Tools 0.2.7 can also report the latest named `game_section` and
`game_units` supplied by an eApp. Arcade uses VM work units for completed
profiler sections for carts launched after arming a CPU recording. `vm_function`, `vm_offset` and `vm_native` are the sampled
function number, bytecode offset and native API slot (-1 outside a native
call). Use the matching cart build. A short frame may have no VM yield.
Section and location are interval observations, independent of the UI peak.

For recordings from 0.2.4 and later, compare the peak timestamp with the surrounding
samples. A pass that updates the picture and takes over 33.3 ms counts as slow.
An idle screen at zero FPS produces no slow frames. Input, layout, CPU, music
and buffer state help explain a spike, but an interval can include several
actions. An underrun counts one silent buffer, not necessarily an audible glitch.

`reprise debug diagnose` reads task and lock records directly while USB responds.
Reads occur at different times. A saved stack pointer belongs to a switched-out task.
Lock conflicts are cumulative. A single snapshot cannot establish a deadlock.

`reprise debug stress --sequence Music,Artists --repeat 10` opens those submenus
from the main menu and returns there each time. The Hold switch must be off for
the iPod to accept injected keys. Use submenu labels only, since selecting a
setting or an action can change the device. Growth is the change in
heap usage since the initial main menu, including caches. Use `--json` for one
record per iteration with extension allocations, UI stack use and underrun changes.

For a feature test, run `reprise debug stress --script examples/frame-time.steps --repeat 3`
from the host directory. The example expects Frame Time off. It enables the
graph, scrolls, collects metrics and turns the graph off again. The script runs
on the connected iPod. Check its actions before running it. A failure stops at
that step without automatically reverting settings.

Write one step per line. Blank lines and lines beginning with `#` are ignored.
Each iteration starts and ends at the main menu.

| Step | Effect |
|---|---|
| `goto Settings/Developer/Overlay` | Navigate by submenu labels from the main menu |
| `focus Frame Time` | Highlight a list row without activating it |
| `press select` | Send one press of select, menu, play, previous or next |
| `scroll -3` | Inject three wheel movements upward |
| `wait 500` | Wait 500 ms |
| `expect-title Overlay` | Check the title |
| `expect-value Frame Time = On` | Check a visible row value |
| `expect-text Boost` | Check a visible label, preview or canvas string |
| `metrics after scrolling` | Save a named metrics snapshot in the iteration output |

Checks wait up to three seconds for a match. Use `focus` and `press select`
for controls with side effects. Keep `goto` for menus because it retries
navigation when the screen looks unchanged.

The debugger addresses and offsets in
`crates/reprise-device/src/debug/symbols.rs` come from the firmware header.
Regenerate them from the repository root after the header changes, and never
edit them by hand:

```sh
python3 tools/debug_symbols.py rvx-sdk/osos-2.0.5.h
```

Build the upload helper with [`usb-helper/build.py`](../usb-helper/build.py).
`upload` accepts `--helper DIR` or `--bundle DIR --key FILE`; `bundle` provides
`inspect`, `sign`, `fetch`, and `assemble`. Key files contain hex-encoded keys.

Offline input replay uses `REPRISE_ASSEMBLY_ROOT` with preserved 2.0.5 inputs.
ZIP replay additionally takes `REPRISE_TEST_IPSW`, `REPRISE_TEST_PACKAGE`,
`REPRISE_ASSEMBLY_BUILD`, and optionally `REPRISE_TEST_NOR` for another device.
Schema 2 bundles target Classic hardware independently of its original Apple
firmware. OSOS and AUPD come from 2.0.5; NOR supplies the device identity.

GPL-3.0-only; see [COPYING](COPYING). DFU code derives from
[wInd3x](https://github.com/freemyipod/wInd3x) by Serge “q3k” Bazanski;
the helper uses [Rockbox](https://github.com/Rockbox/rockbox) drivers.
