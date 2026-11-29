/* SPDX-License-Identifier: GPL-3.0-only */

/*
 * FLAC as a block source, on Rockbox's libffmpegFLAC.
 *
 * Frames are decoded from a buffer that always holds at least one whole frame
 * (STREAMINFO's maximum frame size). Seeking bisects the file on frame headers
 * (sync code, then a CRC-8 checked header carrying the frame's first sample),
 * then decodes forward and drops samples up to the exact target.
 */

#include "codeclib.h"
#include "decoder.h"
#include "pcm.h"

#define CHUNK 32768      /* file read size: few, large disk requests */
#define DEFAULT_MAX_FRAME 65536
#define LINEAR_SCAN 65536
#define PROBE 4096

struct flac_source {
    struct block_source base;
    void *file;
    uint32_t size;
    FLACContext fc;
    uint32_t first_frame;  /* file offset of the first audio frame */
    uint32_t max_frame;
    uint8_t *buf;          /* file bytes [buf_offset, buf_offset + len) */
    uint32_t cap, len, pos, buf_offset;
    int eof;
    uint64_t target;       /* drop decoded samples before this one */
    uint8_t probe[PROBE];
};

static void yield_nothing(void)
{
}

/* ---------------------------------------------------------------- frame headers */
static uint8_t crc8(const uint8_t *p, uint32_t n)
{
    uint8_t crc = 0;
    while (n--) {
        crc ^= *p++;
        for (int i = 0; i < 8; i++)
            crc = (uint8_t)(crc & 0x80 ? crc << 1 ^ 0x07 : crc << 1);
    }
    return crc;
}

/* Parse a frame header at p (n bytes available); 0 if it is not a valid one. */
static int frame_header(const struct flac_source *s, const uint8_t *p, uint32_t n,
                        uint64_t *first, uint32_t *samples)
{
    if (n < 16 || p[0] != 0xff || (p[1] & 0xfe) != 0xf8)
        return 0;
    unsigned bs = p[2] >> 4, sr = p[2] & 15, ch = p[3] >> 4, ss = (p[3] >> 1) & 7;
    if (bs == 0 || sr == 15 || ch >= 11 || ss == 3 || ss == 7 || (p[3] & 1))
        return 0;
    if ((ch < 8 ? ch + 1 : 2) != (unsigned)s->fc.channels)
        return 0;
    /* UTF-8-style coded frame or sample number */
    uint32_t i = 4;
    uint64_t v = p[i];
    int extra = 0;
    if (v >= 0xfe)
        return 0;
    if (v & 0x80) {
        uint8_t mask = 0x40;
        while (v & mask) {
            extra++;
            mask >>= 1;
        }
        if (!extra)
            return 0;
        v &= mask - 1;
    }
    for (int k = 0; k < extra; k++) {
        uint8_t b = p[++i];
        if ((b & 0xc0) != 0x80)
            return 0;
        v = v << 6 | (b & 0x3f);
    }
    i++;
    uint32_t blocksize;
    if (bs == 1)
        blocksize = 192;
    else if (bs <= 5)
        blocksize = 576u << (bs - 2);
    else if (bs == 6)
        blocksize = p[i++] + 1u;
    else if (bs == 7) {
        blocksize = (p[i] << 8 | p[i + 1]) + 1u;
        i += 2;
    } else
        blocksize = 256u << (bs - 8);
    if (sr == 12)
        i++;
    else if (sr == 13 || sr == 14)
        i += 2;
    if (crc8(p, i) != p[i])
        return 0;
    if (blocksize > (uint32_t)s->fc.max_blocksize)
        return 0;
    int variable = p[1] & 1;
    *first = variable ? v : v * (uint64_t)s->fc.min_blocksize;
    *samples = blocksize;
    return 1;
}

static int read_at(struct flac_source *s, uint32_t offset, uint8_t *buf, uint32_t bytes)
{
    if (offset >= s->size || codec_file_seek(s->file, offset))
        return 0;
    int got = codec_file_read(s->file, buf, bytes);
    return got > 0 ? got : 0;
}

/* The first frame starting in [from, limit). */
static int frame_after(struct flac_source *s, uint32_t from, uint32_t limit,
                       uint32_t *offset, uint64_t *first, uint32_t *samples)
{
    while (from < limit) {
        int got = read_at(s, from, s->probe, PROBE);
        if (got < 16)
            return 0;
        int scan = got == PROBE ? PROBE - 32 : got - 15;
        for (int i = 0; i < scan && from + i < limit; i++) {
            if (s->probe[i] == 0xff &&
                frame_header(s, s->probe + i, (uint32_t)(got - i), first, samples)) {
                *offset = from + (uint32_t)i;
                return 1;
            }
        }
        if (got < PROBE)
            return 0;
        from += (uint32_t)scan;
    }
    return 0;
}

/* ---------------------------------------------------------------- streaming */
static void restart(struct flac_source *s, uint32_t offset)
{
    s->buf_offset = offset;
    s->len = s->pos = 0;
    s->eof = 0;
    codec_file_seek(s->file, offset);
}

/* Make at least `need` bytes available from s->pos, or as many as remain. */
static void fill(struct flac_source *s, uint32_t need)
{
    if (s->len - s->pos >= need || s->eof)
        return;
    memmove(s->buf, s->buf + s->pos, s->len - s->pos);
    s->buf_offset += s->pos;
    s->len -= s->pos;
    s->pos = 0;
    while (s->len < s->cap && !s->eof) {
        uint32_t want = s->cap - s->len < CHUNK ? s->cap - s->len : CHUNK;
        int got = codec_file_read(s->file, s->buf + s->len, want);
        if (got <= 0)
            s->eof = 1;
        else
            s->len += (uint32_t)got;
        if (s->len - s->pos >= need)
            break;
    }
}

static int flac_next(struct block_source *base, const int32_t *planes[2])
{
    struct flac_source *s = (struct flac_source *)base;
    for (;;) {
        fill(s, s->max_frame);
        uint32_t avail = s->len - s->pos;
        if (avail < MIN_FRAME_SIZE)
            return 0;
        if (flac_decode_frame(&s->fc, s->buf + s->pos, (int)avail, yield_nothing) < 0 ||
            s->fc.framesize <= 0) {
            /* Damaged: resynchronise on the next frame header. */
            uint64_t first;
            uint32_t samples, i = 1;
            for (; i + 16 <= avail; i++)
                if (s->buf[s->pos + i] == 0xff &&
                    frame_header(s, s->buf + s->pos + i, avail - i, &first, &samples))
                    break;
            s->pos += i < avail ? i : avail;
            continue;
        }
        s->pos += (uint32_t)s->fc.framesize;
        uint64_t first = s->fc.samplenumber;
        uint32_t count = (uint32_t)s->fc.blocksize, skip = 0;
        if (first + count <= s->target)
            continue;
        if (first < s->target)
            skip = (uint32_t)(s->target - first);
        if (first + count > base->frames)
            count = first >= base->frames ? 0 : (uint32_t)(base->frames - first);
        if (count <= skip)
            return 0;
        s->target = 0;
        planes[0] = s->fc.decoded[0] + skip;
        planes[1] = s->fc.decoded[base->channels > 1 ? 1 : 0] + skip;
        return (int)(count - skip);
    }
}

static int flac_seek(struct block_source *base, uint64_t frame)
{
    struct flac_source *s = (struct flac_source *)base;
    uint32_t lo = s->first_frame, hi = s->size, at;
    uint64_t first;
    uint32_t samples;
    while (hi - lo > LINEAR_SCAN) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (!frame_after(s, mid, hi, &at, &first, &samples) || first > frame)
            hi = mid;
        else
            lo = at;
    }
    restart(s, lo);
    s->target = frame;
    return 0;
}

static void flac_close(struct block_source *base)
{
    struct flac_source *s = (struct flac_source *)base;
    for (int c = 0; c < MAX_CHANNELS; c++)
        free(s->fc.decoded[c]);
    free(s->buf);
    free(s);
}

static const struct block_source_ops flac_ops = {flac_next, flac_seek, flac_close};

/* ---------------------------------------------------------------- open */
static uint32_t be(const uint8_t *p, int n)
{
    uint32_t v = 0;
    while (n--)
        v = v << 8 | *p++;
    return v;
}

static int parse_metadata(struct flac_source *s)
{
    uint8_t *h = s->probe;
    uint32_t at = 0;
    if (read_at(s, 0, h, 10) != 10)
        return 0;
    if (h[0] == 'I' && h[1] == 'D' && h[2] == '3') /* ID3v2 in front of the stream */
        at = 10 + ((h[6] & 0x7f) << 21 | (h[7] & 0x7f) << 14 | (h[8] & 0x7f) << 7 | (h[9] & 0x7f));
    if (read_at(s, at, h, 4) != 4 || h[0] != 'f' || h[1] != 'L' || h[2] != 'a' || h[3] != 'C')
        return 0;
    at += 4;
    int have_info = 0;
    for (;;) {
        if (read_at(s, at, h, 4 + 34) < 4)
            return 0;
        int last = h[0] & 0x80, type = h[0] & 0x7f;
        uint32_t length = be(h + 1, 3);
        if (type == 0 && length >= 34) {
            const uint8_t *i = h + 4;
            s->fc.min_blocksize = (int)be(i, 2);
            s->fc.max_blocksize = (int)be(i + 2, 2);
            s->fc.min_framesize = (int)be(i + 4, 3);
            s->fc.max_framesize = (int)be(i + 7, 3);
            s->fc.samplerate = (int)(be(i + 10, 3) >> 4);
            s->fc.channels = (int)((i[12] >> 1) & 7) + 1;
            s->fc.bps = (int)(((i[12] & 1) << 4 | i[13] >> 4) + 1);
            uint64_t total = (uint64_t)(i[13] & 15) << 32 | be(i + 14, 4);
            s->base.frames = total;
            have_info = 1;
        }
        at += 4 + length;
        if (last)
            break;
    }
    s->first_frame = at;
    return have_info && s->fc.max_blocksize >= 16 && s->fc.max_blocksize <= 65535 &&
           s->fc.samplerate > 0 && s->fc.bps >= 4 && s->fc.bps <= 28;
}

/* Total length from the last frame header, for streams that do not record it. */
static uint64_t scan_length(struct flac_source *s)
{
    uint32_t from = s->size > LINEAR_SCAN * 4 ? s->size - LINEAR_SCAN * 4 : s->first_frame;
    if (from < s->first_frame)
        from = s->first_frame;
    uint64_t end = 0, first;
    uint32_t at, samples;
    while (frame_after(s, from, s->size, &at, &first, &samples)) {
        end = first + samples;
        from = at + 1;
    }
    return end;
}

struct block_source *flac_source_open(void *file)
{
    struct flac_source *s = calloc(1, sizeof *s);
    if (!s)
        return 0;
    s->base.ops = &flac_ops;
    s->file = file;
    s->size = codec_file_size(file);
    if (!s->size || !parse_metadata(s))
        goto fail;
    if (!s->base.frames)
        s->base.frames = scan_length(s);
    if (!s->base.frames)
        goto fail;
    s->max_frame = s->fc.max_framesize > 0 ? (uint32_t)s->fc.max_framesize + 16 : DEFAULT_MAX_FRAME;
    s->cap = s->max_frame + CHUNK;
    s->buf = malloc(s->cap);
    for (int c = 0; c < s->fc.channels && c < MAX_CHANNELS; c++)
        if (!(s->fc.decoded[c] = malloc((size_t)s->fc.max_blocksize * sizeof(int32_t))))
            goto fail;
    if (s->fc.channels == 1 && !(s->fc.decoded[1] = malloc((size_t)s->fc.max_blocksize * 4)))
        goto fail; /* the decoder also writes a second plane for mono */
    if (!s->buf)
        goto fail;
    s->base.rate = (uint32_t)s->fc.samplerate;
    s->base.channels = s->fc.channels > 1 ? 2 : 1;
    restart(s, s->first_frame);
    return &s->base;
fail:
    flac_close(&s->base);
    return 0;
}
