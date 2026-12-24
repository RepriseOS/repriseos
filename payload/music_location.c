/* SPDX-License-Identifier: GPL-3.0-only */
#include "osos.h"
#include "patch.h"

/* Plays tracks whose iTunesDB location is outside :iPod_Control:Music:.
 *
 * Apple's importer keeps a song's location in a 36-byte field at MediaRecord_path. It
 * drops the first 20 characters without comparing them (the length of
 * ":iPod_Control:Music:"), keeps the next 35 and sets the +0xe4 flag that makes
 * the converter at ADDR_SongRecord_GetFullPath prepend "iPod_Control\Music\". Any
 * other location becomes a wrong 35-character path.
 *
 * Holding full paths in RAM would cost tens of bytes per track. Instead, such a
 * field holds a marker: a tag byte, the 32-bit iTunesDB offset of the location
 * string and as much of the file name as fits, extension last. Opening the song
 * reads the location back from the iTunesDB the library was imported from.
 * Locations under :iPod_Control:Music: take Apple's code unchanged. */

#define MUSIC_PREFIX ":iPod_Control:Music:"
#define MUSIC_PREFIX_LENGTH 20
#define LOCATION_TEXT 35
#define TAG_LITTLE 1
#define TAG_SWAPPED 2
#define OFFSET_DIGITS 8
#define TAIL_TEXT (LOCATION_TEXT - 1 - OFFSET_DIGITS)
#define MHOD_HEADER 0x18
#define STRING_HEADER 0x10
/* The importer's own limit: 0x1fe bytes, 255 UTF-16 units. */
#define STRING_BYTES 0x1fe
#define NATIVE_TEXT 0xff
#define MHOD_MAGIC 0x646f686d /* "mhod" */
#define MHOD_LOCATION 2

/* The importer reads the library through a buffered file at ITunesReader_file and
 * marks a byte-swapped (big-endian) database at +0x400e3. */
#define READER_FILE ITunesReader_file
#define READER_SWAPPED 0x400e3

struct song_location {
    char text[36];
    uint8_t in_music;
};

typedef int (*import_library_fn)(void *, const struct osos_path *, void *, void *,
                                 void *, void *, void *, void *, void *);
typedef int (*import_location_fn)(void *, void *, int, int, void *);
typedef int (*store_location_fn)(void *, const char *, int);
typedef int (*location_path_fn)(const struct song_location *, struct osos_path *);

/* Written only by the import task. */
static struct osos_path library;

static struct {
    void *reader;
    uint32_t offset;
    uint8_t tag;
} pending;

static uint32_t swap32(uint32_t value)
{
    return value << 24 | (value & 0xff00) << 8 | (value >> 8 & 0xff00) | value >> 24;
}

static uint32_t load32(const uint8_t *bytes, int swapped)
{
    uint32_t value =
        bytes[0] | bytes[1] << 8 | bytes[2] << 16 | (uint32_t)bytes[3] << 24;
    return swapped ? swap32(value) : value;
}

static int in_music(const char *location, int length)
{
    const char *prefix = MUSIC_PREFIX;
    if (length < MUSIC_PREFIX_LENGTH)
        return 0;
    for (int i = 0; i < MUSIC_PREFIX_LENGTH; i++) {
        unsigned a = (unsigned char)location[i], b = (unsigned char)prefix[i];
        if (a != b && (a | 32) != (b | 32))
            return 0;
    }
    return 1;
}

static int native_length(const char *text, int limit)
{
    int length = 0;
    while (length < limit && text[length])
        length++;
    return length;
}

/* Location strings use ':' between components; native paths use '\'. A '\' inside
 * a name cannot be a separator, so Apple stores it as '_'. */
static void native_separators(char *text)
{
    for (; *text; text++) {
        if (*text == '\\')
            *text = '_';
        else if (*text == ':')
            *text = '\\';
    }
}

/* Marker: tag, offset in hex, then the end of the file name. The tail keeps the
 * extension in place for code that looks at the stored name, such as the .aa test
 * in the native store. A tail starts on a UTF-8 character boundary. */
static int encode_marker(char *out, uint8_t tag, uint32_t offset, const char *location,
                         int length)
{
    static const char hex[] = "0123456789abcdef";
    int start = length, n = 0;
    while (start > 0 && location[start - 1] != ':')
        start--;
    if (length - start > TAIL_TEXT)
        start = length - TAIL_TEXT;
    while (start < length && ((unsigned char)location[start] & 0xc0) == 0x80)
        start++;

    out[n++] = (char)tag;
    for (int shift = 28; shift >= 0; shift -= 4)
        out[n++] = hex[offset >> shift & 15];
    while (start < length)
        out[n++] = location[start++];
    out[n] = 0;
    return n;
}

static int decode_marker(const struct song_location *location, uint8_t *tag,
                         uint32_t *offset)
{
    uint8_t first = (uint8_t)location->text[0];
    uint32_t value = 0;
    if (first != TAG_LITTLE && first != TAG_SWAPPED)
        return 0;
    for (int i = 1; i <= OFFSET_DIGITS; i++) {
        unsigned c = (unsigned char)location->text[i];
        if (c >= '0' && c <= '9')
            value = value << 4 | (c - '0');
        else if (c >= 'a' && c <= 'f')
            value = value << 4 | (c - 'a' + 10);
        else
            return 0;
    }
    *tag = first;
    *offset = value;
    return 1;
}

/* Records which library file the importer reads. ITunesDB_ImportLibrary has this
 * one caller; it receives five stack arguments. */
static __attribute__((noinline)) void remember_library(const struct osos_path *path)
{
    if (path) {
        library.volume = path->volume;
        int i = 0;
        for (; i < (int)sizeof(library.text) - 1 && path->text[i]; i++)
            library.text[i] = path->text[i];
        library.text[i] = 0;
    }
}

PATCH_ARM int cfw_music_import_library(void *database, const struct osos_path *path,
                                       void *a, void *b, void *c, void *d, void *e,
                                       void *f, void *g)
{
    remember_library(path);
    return ((import_library_fn)ADDR_ITunesDB_ImportLibrary)(database, path, a, b, c, d,
                                                             e, f, g);
}

/* MHOD 2. The 24-byte MHOD header is already consumed, so the reader stands on the
 * location string's 16-byte header. */
static __attribute__((noinline)) void begin_location(void *reader)
{
    /* The position getter stores with strd, so it needs an 8-byte-aligned target. */
    uint64_t position;
    void *file = *(void **)((uint8_t *)reader + READER_FILE);
    pending.reader = 0;
    if (!((int (*)(void *, uint64_t *))ADDR_BufferedFile_GetPosition)(file, &position) &&
        position <= UINT32_MAX) {
        pending.reader = reader;
        pending.offset = (uint32_t)position;
        pending.tag = *((uint8_t *)reader + READER_SWAPPED) ? TAG_SWAPPED : TAG_LITTLE;
    }
}

PATCH_ARM int cfw_music_import_location(void *reader, void *buffer, int kind, int type,
                                        void *record)
{
    begin_location(reader);
    int status = ((import_location_fn)ADDR_ITunesDB_ImportLocation)(
        reader, buffer, kind, type, record);
    pending.reader = 0;
    return status;
}

/* The location is converted text and NUL-terminated, except for a UTF-8 string,
 * which stays in the reader's buffer with length bytes and no terminator. */
static __attribute__((noinline)) int store_location(void *record, const char *location,
                                                    int length)
{
    store_location_fn store = (store_location_fn)ADDR_SongRecord_StorePath;
    int bytes =
        location == pending.reader ? length : native_length(location, NATIVE_TEXT);
    if (!pending.reader || !location || in_music(location, bytes))
        return store(record, location, length);

    char marker[MUSIC_PREFIX_LENGTH + LOCATION_TEXT + 1];
    int n = 0;
    for (; n < MUSIC_PREFIX_LENGTH; n++)
        marker[n] = MUSIC_PREFIX[n];
    n += encode_marker(marker + n, pending.tag, pending.offset, location, bytes);
    return store(record, marker, n);
}

PATCH_ARM int cfw_music_store_location(void *record, const char *location, int length)
{
    return store_location(record, location, length);
}

static int read_exact(void *file, void *data, uint32_t bytes)
{
    uint32_t read;
    return !osos_file_read(file, data, bytes, &read) && read == bytes;
}

/* Reads the location string at offset and writes its native path. The MHOD header
 * before it must still describe a location, so a library rewritten without a reload
 * fails here instead of opening another file. */
static __attribute__((noinline)) int resolve(struct osos_path *out, uint8_t tag,
                                             uint32_t offset)
{
    int swapped = tag == TAG_SWAPPED, status = 0;
    uint8_t header[MHOD_HEADER + STRING_HEADER];
    void *file;
    if (offset < MHOD_HEADER || osos_file_open(&library, 1, &file))
        return 0;

    /* Counted UTF-16 for the native converter: a 16-bit count, then the units. */
    uint16_t *text = osos_import_alloc(2 + STRING_BYTES);
    if (!text || osos_file_seek(file, offset - MHOD_HEADER, 0) ||
        !read_exact(file, header, sizeof(header)) ||
        load32(header, swapped) != MHOD_MAGIC ||
        load32(header + 12, swapped) != MHOD_LOCATION)
        goto done;

    uint32_t encoding = load32(header + MHOD_HEADER, swapped);
    uint32_t bytes = load32(header + MHOD_HEADER + 4, swapped);
    if (bytes > STRING_BYTES)
        bytes = STRING_BYTES;
    if (!read_exact(file, text + 1, bytes))
        goto done;

    char *native = out->text;
    if (encoding == 1) {
        if (swapped)
            for (uint32_t i = 0; i < bytes / 2; i++)
                text[1 + i] = (uint16_t)(text[1 + i] << 8 | text[1 + i] >> 8);
        text[0] = (uint16_t)(bytes / 2);
        typedef int (*convert_fn)(const uint16_t *, char *, int);
        ((convert_fn)ADDR_String_ConvertCountedUtf16)(text, native, NATIVE_TEXT);
    } else {
        const char *utf8 = (const char *)(text + 1);
        uint32_t i = 0;
        for (; i < bytes && i < NATIVE_TEXT && utf8[i]; i++)
            native[i] = utf8[i];
        native[i] = 0;
    }

    /* The location is root-relative: ":Music:Artist:Album:Track.mp3". */
    int skip = native[0] == ':';
    if (skip) {
        int i = 0;
        for (; native[i + 1]; i++)
            native[i] = native[i + 1];
        native[i] = 0;
    }
    native_separators(native);
    out->volume = 0;
    status = native[0] != 0;
done:
    if (text)
        osos_import_free(text);
    osos_file_close(file);
    return status;
}

/* Every native caller of ADDR_SongRecord_GetFullPath goes through this hook. A field
 * without a marker, or one whose location can no longer be read, takes Apple's
 * conversion, which then names a missing file as stock firmware would. */
static __attribute__((noinline)) int location_path(const struct song_location *location,
                                                   struct osos_path *out)
{
    uint8_t tag;
    uint32_t offset;
    if (location && out && decode_marker(location, &tag, &offset) &&
        resolve(out, tag, offset))
        return 0;
    return ((location_path_fn)ADDR_SongRecord_GetFullPath)(location, out);
}

PATCH_ARM int cfw_music_location_path(const struct song_location *location,
                                      struct osos_path *out)
{
    return location_path(location, out);
}

/* TrackData_FindSongByPath (0x080da1ac) converts every candidate's location to
 * compare it with the path it looks for, which it keeps at sp+0x104, beside the
 * output at sp. A marked candidate is read back only when its stored file name
 * ends that path, so a search never reads the iTunesDB once per track. */
#define LOOKUP_QUERY 0x104

static __attribute__((noinline)) int lookup_path(const struct song_location *location,
                                                 struct osos_path *out)
{
    uint8_t tag;
    uint32_t offset;
    if (location && out && decode_marker(location, &tag, &offset)) {
        const char *query =
            ((const struct osos_path *)((uint8_t *)out + LOOKUP_QUERY))->text;
        const char *tail = location->text + 1 + OFFSET_DIGITS;
        int q = native_length(query, sizeof(out->text)),
            t = native_length(tail, TAIL_TEXT);
        if (t > q)
            return ((location_path_fn)ADDR_SongRecord_GetFullPath)(location, out);
        for (int i = 0; i < t; i++) {
            unsigned a = (unsigned char)query[q - t + i], b = (unsigned char)tail[i];
            if (a != b && ((a | 32) != (b | 32) || (a | 32) < 'a' || (a | 32) > 'z'))
                return ((location_path_fn)ADDR_SongRecord_GetFullPath)(location, out);
        }
    }
    return location_path(location, out);
}

PATCH_ARM int cfw_music_lookup_path(const struct song_location *location,
                                    struct osos_path *out)
{
    return lookup_path(location, out);
}
