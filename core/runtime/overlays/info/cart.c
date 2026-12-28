/* SPDX-License-Identifier: GPL-3.0-only */

/* What a PodBox Arcade game (.pbg) says about itself. The file is chunks: a tag
 * of four letters, the payload's size, the payload and its CRC-32, numbers
 * little-endian. PBG1 comes first and holds the game's id. META holds texts, each
 * a tag byte and a 16-bit length before it. */

#include "info.h"

#define CHUNK_HEADER 8
#define CHUNK_CRC 4
#define CHUNKS_MOST 64 /* META is the second chunk of what the compiler writes */
#define ID_AT 12
#define ID_BYTES 8
enum { TEXT_NAME = 1, TEXT_AUTHOR = 2, TEXT_VERSION = 3 };

static int read_at(void *file, u32 at, void *out, u32 n)
{
    u32 got = 0;
    return !osos_file_seek(file, at, 0) && !osos_file_read(file, out, n, &got) &&
           got == n;
}

static u32 number(const uint8_t *p, u32 bytes)
{
    u32 value = 0;
    while (bytes--)
        value = value << 8 | p[bytes];
    return value;
}

static int tagged(const uint8_t *head, const char *tag)
{
    return head[0] == tag[0] && head[1] == tag[1] && head[2] == tag[2] &&
           head[3] == tag[3];
}

/* One text of `bytes` bytes at `at` into `out`; a control character becomes a
 * space. */
static int read_field(void *file, u32 at, u32 bytes, char *out, u32 size)
{
    /* One byte more than the longest field takes, so that info_copy_field is
     * the one to cut a long text and does so after a whole character. */
    char text[sizeof((struct meta *)0)->author + 1];
    u32 n = bytes < sizeof text - 1 ? bytes : sizeof text - 1;
    if (!read_at(file, at, text, n))
        return 0;
    text[n] = 0;
    for (u32 i = 0; i < n; i++)
        if ((uint8_t)text[i] < ' ' || text[i] == 0x7f)
            text[i] = ' ';
    info_copy_field(out, size, text);
    return 1;
}

static int read_texts(void *file, u32 at, u32 bytes, struct meta *m)
{
    while (bytes >= 3) {
        uint8_t head[3];
        if (!read_at(file, at, head, sizeof head))
            return 0;
        u32 n = number(head + 1, 2);
        at += sizeof head;
        bytes -= sizeof head;
        if (n > bytes)
            return 0;
        if ((head[0] == TEXT_NAME &&
             !read_field(file, at, n, m->name, sizeof m->name)) ||
            (head[0] == TEXT_AUTHOR &&
             !read_field(file, at, n, m->author, sizeof m->author)) ||
            (head[0] == TEXT_VERSION &&
             !read_field(file, at, n, m->version, sizeof m->version)))
            return 0;
        at += n;
        bytes -= n;
    }
    return 1;
}

int info_cart_meta(void *file, struct meta *m, char id[INFO_CART_ID])
{
    static const char digits[] = "0123456789abcdef";
    uint8_t head[CHUNK_HEADER], number_of[ID_BYTES];
    u32 size = 0, at = 0;
    if (osos_file_size(file, &size))
        return 0;
    for (u32 i = 0; i < CHUNKS_MOST; i++) {
        if (size - at < CHUNK_HEADER + CHUNK_CRC ||
            !read_at(file, at, head, sizeof head))
            return i != 0;
        u32 bytes = number(head + 4, 4);
        at += CHUNK_HEADER;
        if (bytes > size - at - CHUNK_CRC)
            return i != 0;
        if (!i) {
            if (!tagged(head, "PBG1") || bytes < ID_AT + ID_BYTES ||
                !read_at(file, at + ID_AT, number_of, sizeof number_of))
                return 0;
            for (u32 k = 0; k < INFO_CART_ID - 1; k++)
                id[k] = digits[number_of[k / 2] >> (k & 1 ? 0 : 4) & 15];
            id[INFO_CART_ID - 1] = 0;
        } else if (tagged(head, "META")) {
            read_texts(file, at, bytes, m);
            return 1;
        }
        at += bytes + CHUNK_CRC;
    }
    return 1;
}
