/* SPDX-License-Identifier: GPL-3.0-only */

/* Which JPEGs reach JpegDecoder_Decode. It trusts the file: a long Huffman table, a scan
 * with too many parts or a second frame makes it write outside its heap blocks, and a code
 * no table has makes it read anywhere. So every segment is checked here. */

#include "covers.h"
#include "osos.h"
#include "osos-2.0.5.h"

enum {
    MARKER_SOF0 = 0xc0, /* a baseline JPEG */
    MARKER_DHT = 0xc4,
    MARKER_RST0 = 0xd0,
    MARKER_SOI = 0xd8,
    MARKER_EOI = 0xd9,
    MARKER_SOS = 0xda,
    MARKER_DQT = 0xdb,
    MARKER_DRI = 0xdd,
    MARKER_APP0 = 0xe0,
    MARKER_APP15 = 0xef,
    MARKER_COM = 0xfe,
    SIDE_MAX = 4096,
    HEADERS_MAX = 1024, /* what the decoder has of the file as it reads them */
    PIXELS_MAX = 2 * 1024 * 1024, /* the UI task decodes all of them */
    TABLES = 4,
    DC_BITS_MAX = 11,
};

struct walk {
    uint8_t *jpeg;
    u32 coders;        /* a bit for each Huffman table, those for AC from bit 4 on */
    u32 quant[TABLES]; /* where the 64 bytes of each are, 0 without one */
    u32 headers; /* bytes of the segments the decoder does not leave out */
    u32 parts, interval, blocks;
    uint8_t uses[2]; /* the quantisation table of the luma and of the chroma */
};

/* The code of all ones can be free. A second free one would be a code the decoder looks
 * up outside the table. */
static int coders(struct walk *w, const uint8_t *data, u32 bytes)
{
    while (bytes) {
        u32 values = 0, code = 0, unused = 2;
        if (bytes < 17 || data[0] & 0xec)
            return 0;
        u32 bit = 1u << ((data[0] >> 4) * TABLES + (data[0] & 3));
        for (u32 length = 1; length <= 16; length++) {
            code = 2 * code + data[length];
            values += data[length];
            if (code > 1u << length)
                return 0;
            if (data[length])
                unused = (1u << length) - code;
        }
        if (unused > 1 || values > 256 || bytes < 17 + values || w->coders & bit)
            return 0;
        for (u32 i = 0; !(data[0] >> 4) && i < values; i++)
            if (data[17 + i] > DC_BITS_MAX)
                return 0;
        w->coders |= bit;
        data += 17 + values;
        bytes -= 17 + values;
    }
    return 1;
}

static int quants(struct walk *w, const uint8_t *data, u32 bytes)
{
    for (; bytes; data += 65, bytes -= 65) {
        if (bytes < 65 || data[0] >= TABLES)
            return 0;
        for (u32 i = 1; i <= 64; i++)
            if (!data[i])
                return 0;
        w->quant[data[0]] = (u32)(data + 1 - w->jpeg);
    }
    return 1;
}

/* The chroma has the size of the luma, half its width, or half of both. */
static int frame(struct walk *w, struct cover_job *job, uint8_t *data, u32 bytes)
{
    if (w->parts || bytes < 9 || data[0] != 8 || (data[5] != 1 && data[5] != 3) ||
        bytes != 6 + 3 * (u32)data[5])
        return 0;
    u32 height = (u32)data[1] << 8 | data[2], width = (u32)data[3] << 8 | data[4];
    if (!width || !height || width > SIDE_MAX || height > SIDE_MAX ||
        width * height > PIXELS_MAX)
        return 0;
    w->parts = data[5];
    /* It says nothing for a single part. The decoder would go by it. */
    if (w->parts == 1)
        data[7] = 0x11;
    if (data[7] != 0x11 && data[7] != 0x21 && data[7] != 0x22)
        return 0;
    for (u32 i = 0; i < w->parts; i++)
        if (data[6 + 3 * i] != i + 1 || (i && data[7 + 3 * i] != 0x11) ||
            data[8 + 3 * i] >= TABLES)
            return 0;
    w->uses[0] = data[8];
    w->uses[1] = data[w->parts == 3 ? 11 : 8];
    if (w->parts == 3 && data[14] != data[11])
        return 0;
    u32 across = 8 * (data[7] >> 4), down = 8 * (data[7] & 15u);
    w->blocks = ((width + across - 1) / across) * ((height + down - 1) / down);
    job->jpeg_width = (uint16_t)width;
    job->jpeg_height = (uint16_t)height;
    return 1;
}

static int scan(const struct walk *w, const uint8_t *data, u32 bytes)
{
    if (!w->parts || bytes != 4 + 2 * w->parts || data[0] != w->parts)
        return 0;
    const uint8_t *last = data + 1 + 2 * w->parts;
    for (u32 i = 0; i < w->parts; i++) {
        u32 use = data[2 + 2 * i];
        if (data[1 + 2 * i] != i + 1 || use & 0xcc || !(w->coders >> (use >> 4) & 1) ||
            !(w->coders >> (TABLES + (use & 3)) & 1))
            return 0;
    }
    return !last[0] && last[1] == 63 && !last[2] && w->quant[w->uses[0]] &&
           w->quant[w->uses[1]];
}

/* The coded pixels from `at` on, with each restart marker in its turn. Returns the bytes
 * of the JPEG, 0 when it is not whole. */
static u32 coded_end(const struct walk *w, u32 at, u32 end)
{
    u32 restarts = 0;
    for (; at + 1 < end; at++) {
        if (w->jpeg[at] != 0xff)
            continue;
        u32 marker = w->jpeg[++at];
        if (marker == MARKER_EOI)
            return restarts == (w->interval ? (w->blocks - 1) / w->interval : 0) ? at + 1
                                                                                : 0;
        if (marker && (!w->interval || marker != (MARKER_RST0 | (restarts++ & 7))))
            return 0;
    }
    return 0;
}

int cover_jpeg_check(struct cover_job *job)
{
    struct walk w = {.jpeg = (uint8_t *)job->text, .headers = 2};
    u32 at = 2, end = job->jpeg_bytes;
    if (end < 4 || w.jpeg[0] != 0xff || w.jpeg[1] != MARKER_SOI)
        return 0;
    while (at + 4 <= end && w.jpeg[at] == 0xff) {
        uint8_t *marker = w.jpeg + at + 1, *data = marker + 3;
        u32 bytes = (u32)marker[1] << 8 | marker[2];
        if (bytes < 2 || at + 2 + bytes > end)
            return 0;
        int skipped = *marker == MARKER_COM || *marker == MARKER_DQT ||
                      (*marker >= MARKER_APP0 && *marker <= MARKER_APP15);
        w.headers += skipped ? 0 : 2 + bytes;
        at += 2 + bytes;
        bytes -= 2;
        int good = skipped;
        if (*marker == MARKER_SOS) {
            if (w.headers > HEADERS_MAX || !scan(&w, data, bytes))
                return 0;
            job->jpeg_bytes = coded_end(&w, at, end);
            for (u32 i = 0; i < 2; i++)
                job->quant[i] = w.quant[w.uses[i]];
            return job->jpeg_bytes != 0;
        }
        if (*marker == MARKER_SOF0)
            good = frame(&w, job, data, bytes);
        else if (*marker == MARKER_DHT)
            good = coders(&w, data, bytes);
        else if (*marker == MARKER_DRI)
            w.interval = (good = bytes == 2) ? (u32)data[0] << 8 | data[1] : 0;
        else if (*marker == MARKER_DQT) {
            good = quants(&w, data, bytes);
            *marker = MARKER_APP0; /* the decoder skips it, see cover_jpeg_swap_quants */
        }
        if (!good)
            return 0;
    }
    return 0;
}

/* The place in the block of each value of a table: the zigzag order of ITU-T T.81. */
static const uint8_t place[64] = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,  7,  14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

/* JpegDecoder_Cleanup never frees the quantisation tables of a JPEG. One without them is
 * decoded with the standard ones, so `swap`, in the order of a JPEG, changes places with
 * them. A second call changes them back. */
void cover_jpeg_swap_quants(uint8_t swap[2][64])
{
    u32 *const tables[] = {(u32 *)ADDR_JpegStdLuminanceQuant,
                           (u32 *)ADDR_JpegStdChrominanceQuant};
    for (u32 t = 0; t < 2; t++)
        for (u32 i = 0; i < 64; i++) {
            u32 *entry = tables[t] + place[i];
            uint8_t before = (uint8_t)*entry;
            *entry = swap[t][i];
            swap[t][i] = before;
        }
}
