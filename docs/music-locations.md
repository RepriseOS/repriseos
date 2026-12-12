# Song locations outside iPod_Control

Addresses are for Apple 2.0.5, which every supported Classic runs.

Apple's firmware plays a track only when its iTunesDB location starts with
`:iPod_Control:Music:`. A track at `:Music:Artist:Album:Track.mp3` lists and
opens Now Playing, then stays at 0:00. The runtime lets such tracks play
without keeping their paths in memory.

## Native behaviour

There is no prefix comparison. The importer keeps a song's location in a
36-byte field at record `+0xc0`, and the store throws away the first 20
characters, the length of `:iPod_Control:Music:`, without reading them.

| Address | Behaviour |
| --- | --- |
| `0x0808ae0c` | `ITunesDB_ImportTrackDataset` dispatches MHOD 2 to `0x080da060`. The 24-byte MHOD header has been read. |
| `0x080da060` | Reads the 16-byte string header and up to `0x1fe` bytes. Converts UTF-16 with `0x0803be14` to at most 255 bytes, then calls `0x080dc4c8` at `0x080da144`, its only caller. |
| `0x080dc4c8` | Skips characters 0–19, copies at most 35 more with `:` → `\` and `\` → `_`, and sets `+0xe4`, "relative to `iPod_Control\Music\`". |
| `0x0806066c` | Turns the field into a native path: `"iPod_Control\Music\" + text` when `+0xe4` is set, otherwise `text` from the volume root. It holds the firmware's only copy of the Music prefix. |

So `:Music:Artist:Album:Track.mp3` opens `iPod_Control\Music\lbum\Track.mp3`.
The `..` traversal fails the same way. Without `+0xe4` the converter
already resolves from the volume root, using the same path type and file
open as stock tracks, but 35 characters cannot hold a typical path.

## The hook

`payload/music_location.c` stores a marker in place of such a location:
a tag byte (1, or 2 for a byte-swapped database), the iTunesDB offset of
the location string in eight hex digits, then as much of the file name as
fits, ending with the extension. Opening the song reads the location back
from the iTunesDB.

| Patch point | Hook |
| --- | --- |
| `0x0805d95c`, the only call to `ITunesDB_ImportLibrary` | Records which library file was imported. |
| `0x0808ae0c`, the only call to `0x080da060` | Records the reader's position (`BufferedFile_GetPosition` on reader `+0x40000`) and byte order (`+0x400e3`). |
| `0x080da144`, the only call to `0x080dc4c8` | A location starting with `:iPod_Control:Music:` (any case) goes to Apple unchanged. Any other location goes to Apple as that prefix plus the marker, so the native store still sets the record's kind, flags and `.aa` handling. |
| `0x080482a8`, `0x080cc3e0`, `0x080d804c`, `0x080d8088`: the other calls to `0x0806066c` | A marker opens the library file, seeks to the offset and requires an MHOD 2 header before it. It then converts the string as the importer does, maps the separators and returns a path from the volume root. Anything else, or a failed read, goes to Apple's conversion. |
| `0x080da228`, in `0x080da1ac` | Find-song-by-path converts every `'FILE'` record of a database when a song is copied between databases. It keeps the path it searches for at `sp+0x104`. A marked candidate is read back only when its stored file name ends that path. |

Why this is safe:

- **Stock tracks:** a location under `:iPod_Control:Music:` takes Apple's
  code unchanged, and opening it costs one byte comparison.
- **Memory:** no per-track state. The hooks keep the library path (260
  bytes) and the pending import position.
- **Same file object:** playback receives the same native path type and file
  open as stock tracks. The converter has no other callers and no pointer to
  it is stored.
- **Stale offsets:** the library reloads after disk mode. If the iTunesDB
  changed without a reload, the MHOD check fails, and the track names a
  missing file as it would in stock firmware.
- **Cost per open:** each open of a marked track reads 40 bytes plus the
  string from the iTunesDB, and needs a 0x200-byte heap allocation for as
  long as the read lasts.

Limits:

- **Length:** a location is at most 255 UTF-16 units, Apple's import limit,
  and its native form at most 255 bytes.
- **Matching:** code that compares the stored name, rather than opening it,
  sees the marker.
