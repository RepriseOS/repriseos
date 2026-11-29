/* SPDX-License-Identifier: GPL-3.0-only */

/*
 * WAV files the native reader rejects (24/32-bit, above 48 kHz, more than two
 * channels, WAVE_FORMAT_EXTENSIBLE) as a block source. Integer PCM only; the
 * first two channels are kept.
 */

#include "codeclib.h"
#include "pcm.h"

#define BLOCK_FRAMES 2048

struct wav_format {
    uint32_t channels, rate, bits, align;
    int extensible;
    uint32_t data, bytes; /* data chunk offset and length */
};

struct wav_source {
    struct block_source base;
    void *file;
    struct wav_format fmt;
    uint64_t next;          /* next frame to read */
    uint8_t *raw;
    int32_t *plane[2];
};

static uint32_t le(const uint8_t *p, int n)
{
    uint32_t v = 0;
    for (int i = n - 1; i >= 0; i--)
        v = v << 8 | p[i];
    return v;
}

/* Walk the RIFF/WAVE chunks from the file (tags and other chunks before the
 * audio can be any size); 1 if it is usable integer PCM. */
static int parse(void *file, struct wav_format *f)
{
    uint8_t h[40];
    uint32_t size = codec_file_size(file);
    if (codec_file_seek(file, 0) || codec_file_read(file, h, 12) != 12 ||
        le(h, 4) != 0x46464952 || le(h + 8, 4) != 0x45564157) /* RIFF, WAVE */
        return 0;
    int have_fmt = 0;
    for (uint32_t at = 12; at + 8 <= size;) {
        if (codec_file_seek(file, at) || codec_file_read(file, h, 8) != 8)
            return 0;
        uint32_t id = le(h, 4), chunk = le(h + 4, 4);
        if (id == 0x20746d66 && chunk >= 16) { /* "fmt " */
            uint32_t want = chunk < sizeof h ? chunk : sizeof h;
            if (codec_file_read(file, h, want) != (int)want)
                return 0;
            uint32_t tag = le(h, 2);
            f->channels = le(h + 2, 2);
            f->rate = le(h + 4, 4);
            f->align = le(h + 12, 2);
            f->bits = le(h + 14, 2);
            f->extensible = tag == 0xfffe;
            if (f->extensible && want >= 26)
                tag = le(h + 24, 2); /* sub-format GUID starts with the format tag */
            if (tag != 1)
                return 0;
            have_fmt = 1;
        } else if (id == 0x61746164) { /* "data" */
            f->data = at + 8;
            f->bytes = chunk;
            break;
        }
        if (chunk > size - at - 8)
            return 0; /* runs past the end before any audio */
        at += 8 + chunk + (chunk & 1);
    }
    return have_fmt && f->data && f->channels >= 1 && f->channels <= 8 && f->rate >= 8000 &&
           f->rate <= 384000 && (f->bits == 8 || f->bits == 16 || f->bits == 24 || f->bits == 32) &&
           f->align == f->channels * (f->bits / 8);
}

int wav_needs_decoder(void *file)
{
    struct wav_format f = {0};
    return parse(file, &f) &&
           (f.bits != 16 || f.rate > 48000 || f.channels > 2 || f.extensible);
}

static int wav_next(struct block_source *base, const int32_t *planes[2])
{
    struct wav_source *s = (struct wav_source *)base;
    if (s->next >= base->frames)
        return 0;
    uint64_t left = base->frames - s->next;
    uint32_t frames = left < BLOCK_FRAMES ? (uint32_t)left : BLOCK_FRAMES;
    int got = codec_file_read(s->file, s->raw, frames * s->fmt.align);
    if (got < (int)s->fmt.align)
        return 0;
    frames = (uint32_t)got / s->fmt.align;
    if ((uint32_t)got % s->fmt.align) /* keep reads on frame boundaries */
        codec_file_seek(s->file, s->fmt.data + (uint32_t)((s->next + frames) * s->fmt.align));
    uint32_t bytes = s->fmt.bits / 8;
    for (uint32_t i = 0; i < frames; i++) {
        const uint8_t *f = s->raw + i * s->fmt.align;
        for (uint32_t c = 0; c < base->channels; c++) {
            const uint8_t *p = f + c * bytes;
            int32_t v;
            switch (bytes) {
            case 1:
                v = ((int32_t)p[0] - 128) << (BLOCK_DEPTH - 8);
                break;
            case 2:
                v = (int16_t)(p[0] | p[1] << 8) * (1 << (BLOCK_DEPTH - 16));
                break;
            case 3:
                v = (int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24) >>
                    (32 - BLOCK_DEPTH);
                break;
            default:
                v = (int32_t)le(p, 4) >> (32 - BLOCK_DEPTH);
                break;
            }
            s->plane[c][i] = v;
        }
    }
    s->next += frames;
    planes[0] = s->plane[0];
    planes[1] = s->plane[base->channels > 1 ? 1 : 0];
    return (int)frames;
}

static int wav_seek(struct block_source *base, uint64_t frame)
{
    struct wav_source *s = (struct wav_source *)base;
    if (frame > base->frames)
        frame = base->frames;
    s->next = frame;
    return codec_file_seek(s->file, s->fmt.data + (uint32_t)(frame * s->fmt.align));
}

static void wav_close(struct block_source *base)
{
    struct wav_source *s = (struct wav_source *)base;
    free(s->raw);
    free(s->plane[0]);
    free(s->plane[1]);
    free(s);
}

static const struct block_source_ops wav_ops = {wav_next, wav_seek, wav_close};

struct block_source *wav_source_open(void *file)
{
    struct wav_source *s = calloc(1, sizeof *s);
    if (!s)
        return 0;
    s->base.ops = &wav_ops;
    s->file = file;
    if (!parse(file, &s->fmt))
        goto fail;
    uint32_t size = codec_file_size(file);
    if (s->fmt.data >= size)
        goto fail;
    if (s->fmt.bytes > size - s->fmt.data)
        s->fmt.bytes = size - s->fmt.data; /* truncated or streamed (size 0xffffffff) */
    s->base.rate = s->fmt.rate;
    s->base.channels = s->fmt.channels > 1 ? 2 : 1;
    s->base.frames = s->fmt.bytes / s->fmt.align;
    s->raw = malloc(BLOCK_FRAMES * s->fmt.align);
    for (uint32_t c = 0; c < s->base.channels; c++)
        s->plane[c] = malloc(BLOCK_FRAMES * sizeof(int32_t));
    if (!s->raw || !s->plane[0] || (s->base.channels > 1 && !s->plane[1]))
        goto fail;
    wav_seek(&s->base, 0);
    return &s->base;
fail:
    wav_close(&s->base);
    return 0;
}
