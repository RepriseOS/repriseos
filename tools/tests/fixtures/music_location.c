/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
/* Native layout assertions assume 32-bit pointers; this fixture runs on the host. */
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#undef _Static_assert

/* An in-memory iTunesDB and the native routines around the song location field,
 * as they behave in Apple 2.0.5. */
static uint8_t database[4096];
static uint32_t database_bytes;
static char opened[64];
static unsigned opens, closes, allocations, frees, native_paths;
static int fail_open;

struct reader {
    uint8_t buffer[0x40000];
    void *file;
    uint8_t rest[0x100];
};

static uint64_t reader_position;

static int fake_position(void *file, uint64_t *position)
{
    assert(file == &reader_position);
    *position = reader_position;
    return 0;
}

static int fake_open(const struct osos_path *path, uint32_t mode, void **handle)
{
    assert(mode == 1 && path->volume == 0);
    opens++;
    strcpy(opened, path->text);
    if (fail_open)
        return -43;
    static uint32_t cursor;
    cursor = 0;
    *handle = &cursor;
    return 0;
}

static int fake_seek(void *handle, uint64_t offset, int origin)
{
    assert(origin == 0);
    if (offset > database_bytes)
        return -39;
    *(uint32_t *)handle = (uint32_t)offset;
    return 0;
}

static int fake_read(void *handle, void *data, uint32_t bytes, uint32_t *read)
{
    uint32_t *cursor = handle;
    if (bytes > database_bytes - *cursor)
        bytes = database_bytes - *cursor;
    memcpy(data, database + *cursor, bytes);
    *cursor += bytes;
    *read = bytes;
    return 0;
}

static void fake_close(void *handle)
{
    assert(handle);
    closes++;
}

static void *fake_alloc(uint32_t bytes)
{
    allocations++;
    return calloc(1, bytes);
}

static void fake_free(void *allocation)
{
    frees++;
    free(allocation);
}

/* UTF-16 to UTF-8, as the native converter writes file names. */
static int fake_utf16(const uint16_t *counted, char *out, int capacity)
{
    int n = 0;
    for (unsigned i = 0; i < counted[0]; i++) {
        unsigned c = counted[1 + i];
        if (c < 0x80 && n + 1 < capacity)
            out[n++] = (char)c;
        else if (c < 0x800 && n + 2 < capacity) {
            out[n++] = (char)(0xc0 | c >> 6);
            out[n++] = (char)(0x80 | (c & 63));
        } else if (n + 3 < capacity) {
            out[n++] = (char)(0xe0 | c >> 12);
            out[n++] = (char)(0x80 | (c >> 6 & 63));
            out[n++] = (char)(0x80 | (c & 63));
        }
    }
    out[n] = 0;
    return n;
}

struct record {
    uint8_t head[0x16];
    uint8_t kind;
    uint8_t body[0xc0 - 0x17];

    struct {
        char text[36];
        uint8_t in_music, created;
    } location;
};

/* 0x080dc4c8: skips 20 characters unseen and keeps at most 35. */
static int fake_store(void *record, const char *location, int length)
{
    struct record *song = record;
    int n = 0;
    if (length > 0x37)
        length = 0x37;
    for (int i = 0x14; i < length; i++) {
        char c = location[i];
        song->location.text[n++] = c == '\\' ? '_' : c == ':' ? '\\' : c;
    }
    song->location.text[n] = 0;
    song->location.in_music = 1;
    song->location.created = 1;
    song->kind = 1;
    return 0;
}

/* 0x0806066c: Apple's location-to-path conversion. */
struct song_location;

static int fake_location_path(const struct song_location *location,
                              struct osos_path *out)
{
    const char *text = (const char *)location;
    native_paths++;
    out->volume = 0;
    strcpy(out->text, text[0x24] ? "iPod_Control\\Music\\" : "");
    strcat(out->text, text);
    return 0;
}

static void *imported_record;

static int fake_import_location(void *reader, void *buffer, int kind, int type,
                                void *record);

static int fake_import_library(void *database_object, const struct osos_path *path,
                               void *a, void *b, void *c, void *d, void *e, void *f,
                               void *g)
{
    assert(database_object == (void *)1 && path);
    assert(a == (void *)2 && b == (void *)3 && c == (void *)4 && d == (void *)5);
    assert(e == (void *)6 && f == (void *)7 && g == (void *)8);
    return 0;
}

#define REPRISE_PATCH_H
#define PATCH_ARM
#define osos_file_open fake_open
#define osos_file_read fake_read
#define osos_file_seek fake_seek
#define osos_file_close fake_close
#define osos_import_alloc fake_alloc
#define osos_import_free fake_free
#undef ADDR_BufferedFile_GetPosition
#define ADDR_BufferedFile_GetPosition ((uintptr_t)fake_position)
#undef ADDR_ITunesDB_ImportLibrary
#define ADDR_ITunesDB_ImportLibrary ((uintptr_t)fake_import_library)
#undef ADDR_ITunesDB_ImportLocation
#define ADDR_ITunesDB_ImportLocation ((uintptr_t)fake_import_location)
#undef ADDR_SongRecord_StorePath
#define ADDR_SongRecord_StorePath ((uintptr_t)fake_store)
#undef ADDR_SongRecord_GetFullPath
#define ADDR_SongRecord_GetFullPath ((uintptr_t)fake_location_path)
#undef ADDR_String_ConvertCountedUtf16
#define ADDR_String_ConvertCountedUtf16 ((uintptr_t)fake_utf16)
#include "../../../core/resident/library/music_location.c"

static int swapped_database;

static void put32(uint8_t *at, uint32_t value)
{
    if (swapped_database)
        value = swap32(value);
    memcpy(at, &value, 4);
}

/* 0x080da060 with the store call patched: reads the string header and the string,
 * converts UTF-16 and hands the record the location. */
static int fake_import_location(void *reader_object, void *buffer, int kind, int type,
                                void *record)
{
    struct reader *reader = reader_object;
    assert(buffer == reader && kind == 2 && type == 2 && record == imported_record);
    uint32_t at = (uint32_t)reader_position;
    uint32_t encoding = load32(database + at, swapped_database);
    uint32_t bytes = load32(database + at + 4, swapped_database);
    memcpy(reader->buffer, database + at + 16, bytes);
    if (encoding != 1)
        return reprise_music_store_location(record, (char *)reader->buffer, (int)bytes);

    uint16_t counted[256];
    char text[256];
    if (bytes > 0x1fe)
        bytes = 0x1fe;
    counted[0] = (uint16_t)(bytes / 2);
    memcpy(counted + 1, reader->buffer, bytes);
    if (swapped_database)
        for (unsigned i = 0; i < counted[0]; i++)
            counted[1 + i] = (uint16_t)(counted[1 + i] << 8 | counted[1 + i] >> 8);
    fake_utf16(counted, text, 0xff);
    return reprise_music_store_location(record, text, counted[0]);
}

/* Writes an MHOD 2 at offset and returns the reader position after its header. */
static uint32_t put_location(uint32_t offset, const char *utf8, int encoding)
{
    uint8_t *mhod = database + offset;
    uint32_t bytes = 0;
    if (encoding == 1) {
        for (const unsigned char *p = (const unsigned char *)utf8; *p;) {
            unsigned c = *p++;
            if (c >= 0xe0) {
                c = (c & 15) << 12 | (p[0] & 63) << 6 | (p[1] & 63);
                p += 2;
            } else if (c >= 0xc0)
                c = (c & 31) << 6 | (*p++ & 63);
            uint16_t unit = (uint16_t)c;
            if (swapped_database)
                unit = (uint16_t)(unit << 8 | unit >> 8);
            memcpy(mhod + 0x28 + bytes, &unit, 2);
            bytes += 2;
        }
    } else {
        bytes = (uint32_t)strlen(utf8);
        memcpy(mhod + 0x28, utf8, bytes);
    }
    put32(mhod, MHOD_MAGIC);
    put32(mhod + 4, 0x18);
    put32(mhod + 8, 0x28 + bytes);
    put32(mhod + 12, MHOD_LOCATION);
    put32(mhod + 0x18, (uint32_t)encoding);
    put32(mhod + 0x1c, bytes);
    if (offset + 0x28 + bytes > database_bytes)
        database_bytes = offset + 0x28 + bytes;
    return offset + 0x18;
}

static struct reader *reader;

static void import(struct record *song, uint32_t offset, const char *location,
                   int encoding)
{
    memset(song, 0, sizeof *song);
    imported_record = song;
    reader_position = put_location(offset, location, encoding);
    reader->file = &reader_position;
    *((uint8_t *)reader + ITunesReader_swapped) = (uint8_t)swapped_database;
    assert(!reprise_music_import_location(reader, reader, 2, 2, song));
    assert(!pending.reader);
    assert(song->kind == 1 && song->location.in_music && song->location.created);
}

static void expect_path(struct record *song, const char *path)
{
    struct osos_path out;
    memset(&out, 0x55, sizeof out);
    unsigned before = allocations - frees;
    assert(!reprise_music_location_path((void *)&song->location, &out));
    assert(out.volume == 0);
    assert(!strcmp(out.text, path));
    assert(allocations - frees == before);
}

int main(void)
{
    struct record song;
    reader = calloc(1, sizeof *reader);
    assert(reader);

    struct osos_path db;
    osos_path_init(&db, "iPod_Control\\iTunes\\iTunesDB");
    assert(!reprise_music_import_library((void *)1, &db, (void *)2, (void *)3,
                                         (void *)4, (void *)5, (void *)6, (void *)7,
                                         (void *)8));
    assert(!strcmp(library.text, "iPod_Control\\iTunes\\iTunesDB"));

    /* Stock locations keep Apple's field and path, and never touch the database. */
    import(&song, 0x100, ":iPod_Control:Music:F12:ABCD.mp3", 1);
    assert(!strcmp(song.location.text, "F12\\ABCD.mp3"));
    unsigned before = opens;
    expect_path(&song, "iPod_Control\\Music\\F12\\ABCD.mp3");
    assert(opens == before);
    import(&song, 0x100, ":IPOD_CONTROL:MUSIC:F00:X.m4a", 1);
    expect_path(&song, "iPod_Control\\Music\\F00\\X.m4a");
    assert(opens == before);

    /* Root-relative locations: the field names the database offset and keeps the
     * extension; opening reads the full location back. */
    import(&song, 0x200, ":Music:Bj\xc3\xb6rk:Homogenic:01 Hunter.mp3", 1);
    assert(song.location.text[0] == TAG_LITTLE);
    assert(!strncmp(song.location.text + 1, "00000218", 8));
    assert(!strcmp(song.location.text + 9, "01 Hunter.mp3"));
    expect_path(&song, "Music\\Bj\xc3\xb6rk\\Homogenic\\01 Hunter.mp3");
    assert(!strcmp(opened, "iPod_Control\\iTunes\\iTunesDB"));

    /* Longer than the field: the tail keeps the end of the name. */
    const char *long_location =
        ":Music:A Very Long Artist Name Indeed:An Even Longer Album Title (Deluxe "
        "Edition):07 A Track Whose Title Goes On.flac";
    import(&song, 0x300, long_location, 1);
    size_t stored = strlen(song.location.text);
    assert(stored == LOCATION_TEXT);
    assert(!strcmp(song.location.text + stored - 12, "Goes On.flac"));
    expect_path(&song, "Music\\A Very Long Artist Name Indeed\\An Even Longer Album "
                       "Title (Deluxe Edition)\\07 A Track Whose Title Goes On.flac");

    /* A tail never starts inside a UTF-8 sequence. */
    import(&song, 0x500,
           ":Music:x:\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9"
           "\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9.mp3",
           1);
    assert(((unsigned char)song.location.text[9] & 0xc0) != 0x80);
    assert(strstr(song.location.text, ".mp3"));

    /* A '\' inside a name is not a separator. */
    import(&song, 0x600, ":Music:AC\\DC:Back in Black:01.mp3", 1);
    expect_path(&song, "Music\\AC_DC\\Back in Black\\01.mp3");

    /* UTF-8 strings stay in the reader's buffer without a terminator. */
    memset(reader->buffer, 'Z', 256);
    import(&song, 0x700, ":Music:Artist:Album:Song.mp3", 2);
    expect_path(&song, "Music\\Artist\\Album\\Song.mp3");

    /* Byte-swapped databases. */
    swapped_database = 1;
    import(&song, 0x800, ":Music:Swapped:Album:Song.m4a", 1);
    assert(song.location.text[0] == TAG_SWAPPED);
    expect_path(&song, "Music\\Swapped\\Album\\Song.m4a");
    import(&song, 0x900, ":iPod_Control:Music:F01:Q.mp3", 1);
    expect_path(&song, "iPod_Control\\Music\\F01\\Q.mp3");
    swapped_database = 0;

    /* A rewritten database or a failed open falls back to Apple's conversion and
     * never names another file. */
    import(&song, 0xa00, ":Music:Gone:Album:Song.mp3", 1);
    unsigned closed = closes;
    database[0xa00] ^= 0xff;
    before = native_paths;
    struct osos_path out;
    assert(!reprise_music_location_path((void *)&song.location, &out));
    assert(native_paths == before + 1 && closes == closed + 1);
    assert(!strncmp(out.text, "iPod_Control\\Music\\\x01", 20));
    database[0xa00] ^= 0xff;
    fail_open = 1;
    assert(!reprise_music_location_path((void *)&song.location, &out));
    assert(native_paths == before + 2 && closes == closed + 1);
    fail_open = 0;
    expect_path(&song, "Music\\Gone\\Album\\Song.mp3");

    /* Lookup by path reads a marked candidate only when its file name ends the
     * path being searched for, which the native caller keeps at sp+0x104. */
    import(&song, 0xb00, ":Music:Artist:Album:Wanted.mp3", 1);

    struct {
        struct osos_path out;
        uint8_t gap[LOOKUP_QUERY - sizeof(struct osos_path)];
        struct osos_path query;
    } frame;

    assert((uint8_t *)&frame.query - (uint8_t *)&frame == LOOKUP_QUERY);
    osos_path_init(&frame.query, "Music\\Other\\Album\\Different.mp3");
    before = opens;
    assert(!reprise_music_lookup_path((void *)&song.location, &frame.out));
    assert(opens == before && strcmp(frame.out.text, frame.query.text));
    osos_path_init(&frame.query, "Music\\Artist\\Album\\WANTED.MP3");
    assert(!reprise_music_lookup_path((void *)&song.location, &frame.out));
    assert(opens == before + 1);
    assert(!strcmp(frame.out.text, "Music\\Artist\\Album\\Wanted.mp3"));
    osos_path_init(&frame.query, "iPod_Control\\Music\\F00\\ABCD.mp3");
    import(&song, 0x100, ":iPod_Control:Music:F00:ABCD.mp3", 1);
    assert(!reprise_music_lookup_path((void *)&song.location, &frame.out));
    assert(!strcmp(frame.out.text, frame.query.text) && opens == before + 1);

    /* Only the MHOD 2 handler stores markers; other callers keep Apple's store. */
    memset(&song, 0, sizeof song);
    assert(!reprise_music_store_location(&song, ":Music:Not:Imported.mp3", 23));
    assert(song.location.text[0] != TAG_LITTLE);

    assert(allocations == frees && opens == closes + 1);
    free(reader);
    return 0;
}
