/* SPDX-License-Identifier: GPL-3.0-only */

/*
 * Play tracks stored anywhere on the disk.
 *
 * Apple's importer keeps a track location in a 36-byte record field. It skips
 * the first 20 characters (":iPod_Control:Music:"), turns ':' into '\', and
 * playback prefixes "iPod_Control\Music\". It also counts UTF-16 units as
 * bytes after converting to UTF-8, so non-ASCII names are truncated.
 *
 * Locations that fit that scheme are left to the native code. For any other
 * location the field instead holds ">" plus the iTunesDB offset of the
 * location MHOD body. When a file is opened, the full path is read back from
 * the iTunesDB, so no per-track memory is kept.
 */

#include "osos.h"
#include "patch.h"
#include "codecs/trace.h"

#define LOCATION_FIELD 0xc0
#define LOCATION_FIELD_BYTES 0x24
#define RECORD_LOCATION_STATE 0x16
#define NATIVE_PREFIX ":iPod_Control:Music:"
#define NATIVE_PREFIX_LEN 20
#define NATIVE_MAX 55
#define MARKER '>' /* not valid in FAT names, so never a native path */

typedef int (*location_store_fn)(void *record, const char *text, uint32_t units);
int cfw_location_path_original(const char *field, struct osos_path *out);

static int native_location(const char *text, uint32_t units)
{
    uint32_t len = 0;
    while (text[len])
        len++;
    if (len != units || len > NATIVE_MAX || len <= NATIVE_PREFIX_LEN)
        return 0;
    for (unsigned i = 0; i < NATIVE_PREFIX_LEN; i++)
        if (text[i] != NATIVE_PREFIX[i])
            return 0;
    return 1;
}

static void put_hex(char *out, uint32_t value)
{
    for (int i = 7; i >= 0; i--) {
        unsigned nibble = value & 15;
        out[i] = (char)(nibble < 10 ? '0' + nibble : 'a' + nibble - 10);
        value >>= 4;
    }
}

static int get_hex(const char *in, uint32_t *value)
{
    uint32_t v = 0;
    for (int i = 0; i < 8; i++) {
        char c = in[i];
        unsigned d = c >= '0' && c <= '9'   ? (unsigned)(c - '0')
                     : c >= 'a' && c <= 'f' ? (unsigned)(c - 'a' + 10)
                                            : 16;
        if (d > 15)
            return 0;
        v = v << 4 | d;
    }
    *value = v;
    return in[8] == 0;
}

/* Replaces the importer's call to the native location store.
 * r0 record, r1 UTF-8 text, r2 UTF-16 unit count, r3 import reader. */
PATCH_ARM int cfw_location_store(void *record, const char *text, uint32_t units,
                                 void *reader)
{
    uint8_t *r = record;
    int already = r && r[RECORD_LOCATION_STATE] == 1;
    int status = ((location_store_fn)OSOS_LOCATION_STORE)(record, text, units);
    if (status || already || !r || !text || native_location(text, units))
        return status;

    /* The importer has just read `units` UTF-16 code units of the string. */
    void *file = *(void **)((uint8_t *)reader + OSOS_ITUNES_READER_FILE_OFFSET);
    uint64_t end;
    if (osos_import_file_position(file, &end) || end < 2u * units + 16u ||
        end > 0xffffffffu)
        return status;
    uint32_t body = (uint32_t)(end - 2u * units - 16u);

    char *field = (char *)r + LOCATION_FIELD;
    field[0] = MARKER;
    put_hex(field + 1, body);
    field[9] = 0;
    return status;
}

static uint32_t utf8_put(char *out, uint32_t at, uint32_t cap, uint32_t cp)
{
    uint8_t b[4];
    uint32_t n;
    if (cp < 0x80) {
        b[0] = (uint8_t)cp;
        n = 1;
    } else if (cp < 0x800) {
        b[0] = (uint8_t)(0xc0 | cp >> 6);
        b[1] = (uint8_t)(0x80 | (cp & 0x3f));
        n = 2;
    } else if (cp < 0x10000) {
        b[0] = (uint8_t)(0xe0 | cp >> 12);
        b[1] = (uint8_t)(0x80 | ((cp >> 6) & 0x3f));
        b[2] = (uint8_t)(0x80 | (cp & 0x3f));
        n = 3;
    } else {
        b[0] = (uint8_t)(0xf0 | cp >> 18);
        b[1] = (uint8_t)(0x80 | ((cp >> 12) & 0x3f));
        b[2] = (uint8_t)(0x80 | ((cp >> 6) & 0x3f));
        b[3] = (uint8_t)(0x80 | (cp & 0x3f));
        n = 4;
    }
    if (at + n >= cap)
        return 0;
    for (uint32_t i = 0; i < n; i++)
        out[at + i] = (char)b[i];
    return n;
}

/* Read the location MHOD body at `body` and write it as a volume path. */
static int load_location(uint32_t body, struct osos_path *out)
{
    void *handle;
    /* `out` doubles as the database path; it is overwritten below. */
    osos_path_init(out, "/iPod_Control/iTunes/iTunesDB");
    if (osos_file_open(out, 1, &handle))
        return -1;

    uint32_t header[4], got = 0;
    uint16_t units[256];
    int ok = !osos_file_seek(handle, body, 0) &&
             !osos_file_read(handle, header, sizeof header, &got) && got == sizeof header &&
             header[0] == 1 && header[1] >= 2 && header[1] <= sizeof units &&
             !osos_file_read(handle, units, header[1], &got) && got == header[1];
    osos_file_close(handle);
    if (!ok)
        return -1;

    uint32_t count = header[1] / 2, len = 0, cap = sizeof out->text;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t cp = units[i];
        if (cp >= 0xd800 && cp < 0xdc00 && i + 1 < count && units[i + 1] >= 0xdc00 &&
            units[i + 1] < 0xe000)
            cp = 0x10000 + ((cp - 0xd800) << 10) + (units[++i] - 0xdc00);
        if (cp == ':')
            cp = '/';
        uint32_t n = utf8_put(out->text, len, cap, cp);
        if (!n)
            return -1;
        len += n;
    }
    out->text[len] = 0;
    out->volume = 0;
    return len ? 0 : -1;
}

/* Replaces the native field-to-path builder (r0 field, r1 output path). */
PATCH_ARM int cfw_location_path(const char *field, struct osos_path *out)
{
    uint32_t body;
    if (field && out && field[0] == MARKER && get_hex(field + 1, &body)) {
        if (!load_location(body, out)) {
            unsigned n = 0;
            while (out->text[n])
                n++;
            trace("path %s (%u bytes)", out->text + (n > 60 ? n - 60 : 0), n);
            return 0;
        }
        trace("path: location at %x could not be read", body);
        trace_flush();
    }
    return cfw_location_path_original(field, out);
}
