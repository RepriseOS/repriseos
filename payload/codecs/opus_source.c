/* SPDX-License-Identifier: GPL-3.0-only */

/*
 * Ogg Opus as a PCM source, on Rockbox's fixed-point libopus and libogg.
 *
 * Positions are Ogg granules (48 kHz samples). Output frame 0 is the first
 * audio granule plus the header's pre-skip; the last page's granule trims the
 * end. Seeking bisects the file for the page that ends before the target
 * minus 80 ms of pre-roll, then decodes and discards up to the exact frame.
 */

#include "codeclib.h"
#include "ogg/ogg.h"
#include "opus.h"
#include "opus_header.h"
#include "pcm.h"
#include "trace.h"

#define RATE 48000
#define PREROLL 3840          /* 80 ms: lets the decoder converge after a seek */
#define MAX_PACKET 5760       /* 120 ms per channel */
#define CHUNK 16384           /* sequential read size: few, large disk requests */
#define PAGE_HEADER_MAX (27 + 255)
#define TAIL_SCAN 65536       /* the last page is within this many bytes */
#define LINEAR_SCAN 65536     /* bisection hands over to a forward scan here */

struct opus_source {
    struct pcm_source base;
    void *file;
    uint32_t size;
    uint32_t serial;
    OpusHeader head;
    OpusDecoder *decoder;
    ogg_sync_state sync;
    ogg_stream_state stream;
    uint32_t data_start;      /* first audio page */
    int64_t first_granule;    /* granule of the first audio sample */
    int64_t end_granule;      /* granule after the last sample */
    int64_t granule;          /* granule of the next decoded sample; -1 unknown */
    int64_t wanted;           /* discard decoded samples before this granule */
    int16_t *pcm;             /* one decoded packet */
    uint32_t pcm_at, pcm_end; /* unread part of it, in frames */
    uint32_t read_pos;        /* file offset of the next sequential read (diagnostics) */
    long last_pageno;
    uint8_t scratch[PAGE_HEADER_MAX + CHUNK];
};

struct page {
    uint32_t offset, length, serial;
    int64_t granule;
    int segments;
    const uint8_t *lacing;
};

static uint32_t le32(const uint8_t *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

static int64_t le64(const uint8_t *p)
{
    return (int64_t)((uint64_t)le32(p) | (uint64_t)le32(p + 4) << 32);
}

/* Parse a page header at buf[0..avail); 0 if it is not one. */
static int parse_page(const uint8_t *buf, uint32_t avail, uint32_t offset, struct page *pg)
{
    if (avail < 27 || buf[0] != 'O' || buf[1] != 'g' || buf[2] != 'g' || buf[3] != 'S' ||
        buf[4] != 0)
        return 0;
    int segments = buf[26];
    if (avail < 27u + segments)
        return 0;
    uint32_t body = 0;
    for (int i = 0; i < segments; i++)
        body += buf[27 + i];
    pg->offset = offset;
    pg->length = 27 + segments + body;
    pg->serial = le32(buf + 14);
    pg->granule = le64(buf + 6);
    pg->segments = segments;
    pg->lacing = buf + 27;
    return 1;
}

static int read_at(struct opus_source *s, uint32_t offset, void *buf, uint32_t bytes)
{
    if (offset >= s->size || codec_file_seek(s->file, offset))
        return 0;
    int got = codec_file_read(s->file, buf, bytes);
    return got > 0 ? got : 0;
}

/* The page header at `offset`, into s->scratch. */
static int page_at(struct opus_source *s, uint32_t offset, struct page *pg)
{
    int got = read_at(s, offset, s->scratch, PAGE_HEADER_MAX);
    return parse_page(s->scratch, (uint32_t)got, offset, pg) && pg->serial == s->serial;
}

/* The first page of our stream starting in [from, limit) that ends a packet. */
static int page_after(struct opus_source *s, uint32_t from, uint32_t limit, struct page *pg)
{
    while (from < limit) {
        int got = read_at(s, from, s->scratch, sizeof s->scratch);
        if (got < 27)
            return 0;
        /* Only look where a whole header fits, unless this is the end of the file. */
        int scan = got == (int)sizeof s->scratch ? CHUNK : got - 26;
        for (int i = 0; i < scan && from + i < limit; i++) {
            if (s->scratch[i] != 'O' || s->scratch[i + 1] != 'g')
                continue;
            if (parse_page(s->scratch + i, (uint32_t)(got - i), from + i, pg) &&
                pg->serial == s->serial && pg->granule >= 0)
                return 1;
        }
        if (got < (int)sizeof s->scratch)
            return 0;
        from += CHUNK;
    }
    return 0;
}

/* Granule of the first sample of the first packet that starts on this page. */
static int64_t page_start_granule(const uint8_t *header, const uint8_t *body)
{
    int64_t granule = le64(header + 6);
    if (granule < 0)
        return -1;
    int segments = header[26], i = 0;
    const uint8_t *lacing = header + 27;
    uint32_t at = 0;
    if (header[5] & 1) { /* continued: libogg drops the fragment after a reset */
        while (i < segments) {
            int v = lacing[i++];
            at += v;
            if (v < 255)
                break;
        }
    }
    int64_t samples = 0;
    uint32_t start = at, length = 0;
    for (; i < segments; i++) {
        length += lacing[i];
        if (lacing[i] < 255) {
            int n = length ? opus_packet_get_nb_samples(body + start, (opus_int32)length, RATE)
                           : 0;
            if (n > 0)
                samples += n;
            start += length;
            length = 0;
        }
    }
    return granule - samples;
}

/* ---------------------------------------------------------------- streaming */
static void restart(struct opus_source *s, uint32_t offset, int64_t granule)
{
    codec_file_seek(s->file, offset);
    s->read_pos = offset;
    s->last_pageno = -1;
    ogg_sync_reset(&s->sync);
    ogg_stream_reset(&s->stream);
    opus_decoder_ctl(s->decoder, OPUS_RESET_STATE);
    s->granule = granule;
    s->pcm_at = s->pcm_end = 0;
}

static int next_packet(struct opus_source *s, ogg_packet *op)
{
    for (;;) {
        int r = ogg_stream_packetout(&s->stream, op);
        if (r == 1)
            return 1;
        if (r < 0) {
            /* a gap; the next call returns the packet after it */
            opus_gaps++;
            trace("opus: gap in the stream at granule %u", (uint32_t)s->granule);
            continue;
        }
        ogg_page og;
        for (;;) {
            r = ogg_sync_pageout(&s->sync, &og);
            if (r == 1)
                break;
            if (r < 0)
                trace("opus: sync skipped %d bytes (read up to %u)", -r, s->read_pos);
            if (r == 0) {
                char *buf = ogg_sync_buffer(&s->sync, CHUNK);
                int got = buf ? codec_file_read(s->file, buf, CHUNK) : -1;
                if (got <= 0)
                    return 0;
                s->read_pos += (uint32_t)got;
                ogg_sync_wrote(&s->sync, got);
            }
        }
        if ((uint32_t)ogg_page_serialno(&og) != s->serial)
            continue;
        long pageno = ogg_page_pageno(&og);
        if (s->last_pageno >= 0 && pageno != s->last_pageno + 1)
            trace("opus: page %d follows page %d (read up to %u)", (int)pageno,
                  (int)s->last_pageno, s->read_pos);
        s->last_pageno = pageno;
        if (s->granule < 0) {
            /* After a seek, start on a page that pins down the timeline. */
            int64_t start = page_start_granule(og.header, og.body);
            if (start < 0)
                continue;
            s->granule = start;
        }
        ogg_stream_pagein(&s->stream, &og);
    }
}

uint32_t opus_gaps, opus_decode_errors, opus_read_mismatches; /* since boot, for File Info */

static int opus_read(struct pcm_source *base, int16_t *out, uint32_t frames)
{
    struct opus_source *s = (struct opus_source *)base;
    uint32_t channels = base->info.channels, done = 0;
    while (done < frames) {
        if (s->pcm_at < s->pcm_end) {
            uint32_t n = s->pcm_end - s->pcm_at;
            if (n > frames - done)
                n = frames - done;
            memcpy(out + done * channels, s->pcm + s->pcm_at * channels,
                   n * channels * sizeof *out);
            s->pcm_at += n;
            done += n;
            continue;
        }
        if (s->granule >= s->end_granule)
            break;
        ogg_packet op;
        if (!next_packet(s, &op))
            break;
        int n = opus_decode(s->decoder, op.packet, op.bytes, s->pcm, MAX_PACKET, 0);
        if (n <= 0) {
            /* damaged packet: skip it */
            opus_decode_errors++;
            trace("opus: packet of %d bytes at granule %u failed (%d)", (int)op.bytes,
                  (uint32_t)s->granule, n);
            continue;
        }
        int64_t at = s->granule, from = 0, to = n;
        s->granule += n;
        if (at < s->wanted)
            from = s->wanted - at < n ? s->wanted - at : n;
        if (at + n > s->end_granule)
            to = s->end_granule - at > from ? s->end_granule - at : from;
        s->pcm_at = (uint32_t)from;
        s->pcm_end = (uint32_t)to;
    }
    return (int)done;
}

/* Offset of the page following the last page that ends at or before `granule`. */
static uint32_t seek_offset(struct opus_source *s, int64_t granule)
{
    uint32_t lo = s->data_start, hi = s->size;
    struct page pg;
    while (hi - lo > LINEAR_SCAN) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (!page_after(s, mid, hi, &pg))
            hi = mid;
        else if (pg.granule <= granule)
            lo = pg.offset;
        else
            hi = mid;
    }
    uint32_t result = s->data_start;
    for (uint32_t at = lo; at < s->size && page_at(s, at, &pg); at += pg.length) {
        if (pg.granule < 0)
            continue;
        if (pg.granule > granule)
            break;
        result = at + pg.length;
    }
    return result;
}

static int opus_seek(struct pcm_source *base, uint32_t frame)
{
    struct opus_source *s = (struct opus_source *)base;
    int64_t target = s->first_granule + s->head.preskip + frame;
    if (target > s->end_granule)
        target = s->end_granule;
    int64_t from = target - PREROLL;
    if (from <= s->first_granule) {
        restart(s, s->data_start, s->first_granule);
    } else {
        uint32_t offset = seek_offset(s, from);
        restart(s, offset, offset == s->data_start ? s->first_granule : -1);
    }
    s->wanted = target;
    return 0;
}

static void opus_close(struct pcm_source *base)
{
    struct opus_source *s = (struct opus_source *)base;
    free(s->decoder);
    ogg_stream_clear(&s->stream);
    ogg_sync_clear(&s->sync);
    free(s->pcm);
    free(s);
}

static const struct pcm_source_ops opus_ops = {opus_read, opus_seek, opus_close};

/* ---------------------------------------------------------------- open */
/* Granule of the last page of our stream, searching backwards from the end. */
static int64_t last_granule(struct opus_source *s, uint32_t floor)
{
    uint32_t end = s->size;
    while (end > floor && s->size - end < TAIL_SCAN) {
        uint32_t from = end > CHUNK + floor ? end - CHUNK : floor;
        uint32_t want = end - from + PAGE_HEADER_MAX;
        if (want > sizeof s->scratch)
            want = sizeof s->scratch;
        int got = read_at(s, from, s->scratch, want);
        for (int i = (int)(end - from) - 1; i >= 0; i--) {
            struct page pg;
            if (s->scratch[i] == 'O' && i + 27 <= got &&
                parse_page(s->scratch + i, (uint32_t)(got - i), from + (uint32_t)i, &pg) &&
                pg.serial == s->serial && pg.granule >= 0)
                return pg.granule;
        }
        end = from;
    }
    return -1;
}

/* Read the whole page at `at` (header and body) into a new allocation. */
static uint8_t *load_page(struct opus_source *s, uint32_t at, struct page *pg)
{
    int got = read_at(s, at, s->scratch, PAGE_HEADER_MAX);
    if (!parse_page(s->scratch, (uint32_t)got, at, pg))
        return 0;
    uint8_t *page = malloc(pg->length);
    if (page && read_at(s, at, page, pg->length) != (int)pg->length) {
        free(page);
        return 0;
    }
    if (page)
        pg->lacing = page + 27;
    return page;
}

/* Read the identification header and find the first audio page. */
static int parse_headers(struct opus_source *s)
{
    struct page pg;
    uint8_t *page = load_page(s, 0, &pg);
    if (!page)
        return 0;
    int ok = 0;
    if (!(page[5] & 2) || pg.segments < 1)
        goto out;
    s->serial = pg.serial;
    uint32_t first = 0;
    for (int i = 0; i < pg.segments; i++) {
        first += pg.lacing[i];
        if (pg.lacing[i] < 255)
            break;
    }
    if (!opus_header_parse(page + 27 + pg.segments, (int)first, &s->head) ||
        s->head.channels < 1 || s->head.channels > 2 || s->head.channel_mapping != 0)
        goto out;
    free(page);
    page = 0;

    /* The comment header follows; audio starts on the page after it ends. */
    uint32_t at = pg.length;
    for (;;) {
        if (!page_at(s, at, &pg))
            goto out;
        at += pg.length;
        if (pg.segments && pg.lacing[pg.segments - 1] < 255)
            break;
    }
    s->data_start = at;

    /* The first audio page fixes the start of the timeline. */
    page = load_page(s, at, &pg);
    if (!page)
        goto out;
    int64_t start = page_start_granule(page, page + 27 + pg.segments);
    s->first_granule = start > 0 ? start : 0;

    /* The last page ends it. */
    s->end_granule = last_granule(s, at);
    ok = s->end_granule > s->first_granule + s->head.preskip;
out:
    free(page);
    return ok;
}

struct pcm_source *opus_source_open(void *file)
{
    struct opus_source *s = calloc(1, sizeof *s);
    if (!s)
        return 0;
    s->base.ops = &opus_ops;
    s->file = file;
    s->size = codec_file_size(file);
    ogg_sync_init(&s->sync);
    ogg_stream_init(&s->stream, 0);
    if (!s->size || !parse_headers(s))
        goto fail;
    ogg_stream_reset_serialno(&s->stream, (int)s->serial);
    /* Not opus_decoder_create: Rockbox's returns one shared static state. */
    s->decoder = malloc((size_t)opus_decoder_get_size(s->head.channels));
    s->pcm = malloc(MAX_PACKET * s->head.channels * sizeof *s->pcm);
    if (!s->decoder || !s->pcm || opus_decoder_init(s->decoder, RATE, s->head.channels))
        goto fail;
    opus_decoder_ctl(s->decoder, OPUS_SET_GAIN(s->head.gain));
    s->base.info.rate = RATE;
    s->base.info.channels = (uint32_t)s->head.channels;
    s->base.info.frames = (uint32_t)(s->end_granule - s->first_granule - s->head.preskip);
    restart(s, s->data_start, s->first_granule);
    s->wanted = s->first_granule + s->head.preskip;
    return &s->base;
fail:
    opus_close(&s->base);
    return 0;
}
