# Song locations outside iPod_Control

Apple's firmware plays a track only when its iTunesDB location starts with
`:iPod_Control:Music:`. A track at `:Music:Artist:Album:Track.mp3` lists and
opens Now Playing, then stays at 0:00. The runtime lets such tracks play
without keeping their paths in memory.

## Native behaviour

There is no prefix comparison. The importer keeps a song's location in a
36-byte field at `MediaRecord_path`, and the store throws away the first 20
characters, the length of `:iPod_Control:Music:`, without reading them.

| Function | Behaviour |
| --- | --- |
| `ITunesDB_ImportTrackDataset` | Hands an MHOD of type 2 to `ITunesDB_ImportLocation`. The 24-byte MHOD header has been read. |
| `ITunesDB_ImportLocation` | Reads the 16-byte string header and up to `0x1fe` bytes. Converts UTF-16 to at most 255 bytes, then calls `SongRecord_StorePath`, which has no other caller. |
| `SongRecord_StorePath` | Skips characters 0–19, copies at most 35 more with `:` → `\` and `\` → `_`, and sets `MediaRecord_path_in_music`. |
| `SongRecord_GetFullPath` | Turns the field into a native path: `"iPod_Control\Music\" + text` when the flag is set, otherwise `text` from the volume root. It holds the firmware's only copy of the Music prefix. |

So `:Music:Artist:Album:Track.mp3` opens `iPod_Control\Music\lbum\Track.mp3`.
The `..` traversal fails the same way. Without the flag the converter
already resolves from the volume root, using the same path type and file
open as stock tracks, but 35 characters cannot hold a typical path.

## The hook

The symbols header lists each site with the prefix `SITE_`.

`core/resident/library/music_location.c` stores a marker in place of such a
location: a tag byte (1, or 2 for a byte-swapped database), the iTunesDB offset of
the location string in eight hex digits, then as much of the file name as fits,
ending with the extension. Opening the song reads the location back from the
iTunesDB.

| Site | Hook |
| --- | --- |
| `ITunesDB_ImportLibrary_call` | Records which library file was imported. |
| `ITunesDB_ImportLocation_call` | Records the reader's position and byte order. |
| `SongRecord_StorePath_call` | A location starting with `:iPod_Control:Music:` (any case) goes to Apple unchanged. Any other location goes to Apple as that prefix plus the marker, so the native store still sets the record's kind, flags and `.aa` handling. |
| `SongRecord_GetFullPath_VoiceMemo_call`, `SongRecord_GetFullPath_CreateFileRecord_call`, `SongRecord_GetFullPath_ItemFile_call`, `SongRecord_GetFullPath_ItemMfil_call` | A marker opens the library file, seeks to the offset and requires an MHOD 2 header before it. It then converts the string as the importer does, maps the separators and returns a path from the volume root. Anything else, or a failed read, goes to Apple's conversion. |
| `SongRecord_GetFullPath_Lookup_call`, in `TrackData_FindSongByPath` | `TrackData_FindSongByPath` converts every song of a database when a song is copied between databases. A marked song is read back only when its stored file name ends the path searched for. |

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
