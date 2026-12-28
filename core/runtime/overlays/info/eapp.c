/* SPDX-License-Identifier: GPL-3.0-only */

/* Finds a file in a single-file eApp package (.eapp), an uncompressed ZIP. The
 * offsets are those of the ZIP specification, APPNOTE.TXT 4.3.7, 4.3.12 and
 * 4.3.16. */

#include "info.h"

#define END_BYTES 22
#define ENTRY_BYTES 46
#define LOCAL_BYTES 30
#define DIRECTORY_MOST (256u << 10)

static u32 half(const uint8_t *p)
{
    return p[0] | (u32)p[1] << 8;
}

static u32 word(const uint8_t *p)
{
    return half(p) | half(p + 2) << 16;
}

static int read_at(void *file, u32 at, void *out, u32 n)
{
    u32 got = 0;
    return !osos_file_seek(file, at, 0) && !osos_file_read(file, out, n, &got) &&
           got == n;
}

static uint8_t small(uint8_t c)
{
    return c >= 'A' && c <= 'Z' ? (uint8_t)(c + 32) : c;
}

static int is_name(const uint8_t *entry, u32 bytes, const char *name)
{
    u32 i = 0;
    while (i < bytes && name[i] && small(entry[i]) == small((uint8_t)name[i]))
        i++;
    return i == bytes && !name[i];
}

/* The entry `name` of the directory `list`; NULL without one or when any file
 * is compressed or encrypted, which Homebrew leaves out as well. */
static const uint8_t *find(const uint8_t *list, u32 bytes, const char *name)
{
    const uint8_t *found = NULL;
    for (u32 at = 0; bytes - at >= ENTRY_BYTES;) {
        const uint8_t *entry = list + at;
        const u32 name_bytes = half(entry + 28);
        const u32 size =
            ENTRY_BYTES + name_bytes + half(entry + 30) + half(entry + 32);
        if (word(entry) != 0x02014b50u || size > bytes - at)
            return NULL;
        if (half(entry + 10) || half(entry + 8) & 1 ||
            word(entry + 20) != word(entry + 24))
            return NULL;
        if (!found && is_name(entry + ENTRY_BYTES, name_bytes, name))
            found = entry;
        at += size;
    }
    return found;
}

int info_eapp_find(void *file, const char *name, u32 *bytes)
{
    uint8_t end[END_BYTES], local[LOCAL_BYTES];
    u32 size = 0, at = 0;
    if (osos_file_size(file, &size) || size < END_BYTES ||
        !read_at(file, size - END_BYTES, end, sizeof end) ||
        word(end) != 0x06054b50u || half(end + 20))
        return 0;
    const u32 list_bytes = word(end + 12), list_at = word(end + 16);
    size -= END_BYTES;
    if (!list_bytes || list_bytes > DIRECTORY_MOST || list_at > size ||
        list_bytes != size - list_at)
        return 0;
    uint8_t *list = rvx_alloc(NULL, list_bytes);
    if (!list)
        return 0;
    const uint8_t *entry =
        read_at(file, list_at, list, list_bytes) ? find(list, list_bytes, name) : NULL;
    if (entry) {
        *bytes = word(entry + 24);
        at = word(entry + 42);
    }
    rvx_free(NULL, list);
    if (!entry || at >= list_at || list_at - at < LOCAL_BYTES ||
        !read_at(file, at, local, sizeof local) || word(local) != 0x04034b50u)
        return 0;
    const u32 before = LOCAL_BYTES + half(local + 26) + half(local + 28);
    return before <= list_at - at && *bytes <= list_at - at - before &&
           !osos_file_seek(file, at + before, 0);
}
