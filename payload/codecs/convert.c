/* SPDX-License-Identifier: GPL-3.0-only */

/*
 * Lossless sources to 16-bit PCM: halve the sample rate (once or twice) until
 * it is at most 48 kHz, then round to 16 bits.
 *
 * Rate halving uses half-band FIR filters (decimate_taps.h): every other tap is
 * zero and the rest are symmetric, so the 119-tap filter costs 30 multiplies
 * per output sample. Work is done a block at a time per channel over a linear
 * history buffer. A seek restarts the filters with enough input before the
 * target to fill them, so seeking and playing through give identical output.
 */

#include "codeclib.h"
#include "decimate_taps.h"
#include "pcm.h"

#define MAX_STAGES 2
#define CHUNK 1024 /* input frames per filter pass */

struct halfband {
    const int32_t *taps;
    uint32_t sides, length; /* nonzero taps per side; full filter length */
    int32_t *buf[2];        /* per channel: length - 1 history, then CHUNK new */
    uint32_t phase;         /* inputs since reset, mod 2 */
};

struct converter {
    struct pcm_source base;
    struct block_source *in;
    uint32_t channels, stages;
    struct halfband stage[MAX_STAGES];
    const int32_t *planes[2];
    uint32_t in_avail, in_at;   /* unread input frames in planes */
    int32_t *mid[2], *last[2];  /* stage outputs */
    const int32_t *out[2];
    uint32_t out_avail, out_at; /* converted frames ready to round */
    uint32_t discard;           /* outputs to drop after a seek */
    uint32_t produced;          /* output frames so far */
};

static int16_t to16(int32_t x)
{
    x = (x + (1 << (BLOCK_DEPTH - 17))) >> (BLOCK_DEPTH - 16);
    return (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x);
}

static void stage_reset(struct halfband *h, uint32_t channels)
{
    for (uint32_t c = 0; c < channels; c++)
        memset(h->buf[c], 0, (h->length - 1) * sizeof *h->buf[c]);
    h->phase = 0;
}

/* Filter n (<= CHUNK) frames; an output follows every second input. */
static uint32_t stage_run(struct halfband *h, uint32_t channels, const int32_t *const in[2],
                          uint32_t n, int32_t *const out[2])
{
    uint32_t history = h->length - 1, centre = history / 2, count = 0;
    for (uint32_t c = 0; c < channels; c++) {
        int32_t *b = h->buf[c], *o = out[c];
        const int32_t *taps = h->taps;
        memcpy(b + history, in[c], n * sizeof *b);
        count = 0;
        for (uint32_t i = 1 - h->phase; i < n; i += 2) {
            const int32_t *w = b + i + centre; /* window b[i .. i + history] */
            int64_t acc = (int64_t)w[0] << 23; /* centre tap 1/2 in Q24 */
            const int32_t *lo = w - 1, *hi = w + 1;
            for (uint32_t k = 0; k < h->sides; k++, lo -= 2, hi += 2)
                acc += (int64_t)taps[k] * (*lo + *hi);
            o[count++] = (int32_t)((acc + (1 << 23)) >> 24);
        }
        memmove(b, b + n, history * sizeof *b);
    }
    h->phase = (h->phase + n) & 1;
    return count;
}

/* Run the next input chunk through the stages; 0 at the end of the input. */
static int refill(struct converter *v)
{
    if (v->in_at == v->in_avail) {
        int n = v->in->ops->next(v->in, v->planes);
        if (n <= 0)
            return 0;
        v->in_avail = (uint32_t)n;
        v->in_at = 0;
    }
    uint32_t n = v->in_avail - v->in_at;
    if (n > CHUNK)
        n = CHUNK;
    const int32_t *src[2] = {v->planes[0] + v->in_at, v->planes[1] + v->in_at};
    v->in_at += n;
    v->out_at = 0;
    if (!v->stages) {
        v->out[0] = src[0];
        v->out[1] = src[1];
        v->out_avail = n;
        return 1;
    }
    uint32_t m = stage_run(&v->stage[0], v->channels, src, n, v->stages == 1 ? v->last : v->mid);
    if (v->stages == 2) {
        const int32_t *mid[2] = {v->mid[0], v->mid[1]};
        m = stage_run(&v->stage[1], v->channels, mid, m, v->last);
    }
    v->out[0] = v->last[0];
    v->out[1] = v->last[1];
    v->out_avail = m;
    return 1;
}

static int convert_read(struct pcm_source *base, int16_t *out, uint32_t frames)
{
    struct converter *v = (struct converter *)base;
    uint32_t done = 0, channels = v->channels;
    while (done < frames && v->produced < base->info.frames) {
        if (v->out_at == v->out_avail) {
            if (!refill(v))
                break;
            continue;
        }
        uint32_t n = v->out_avail - v->out_at;
        if (v->discard) {
            if (n > v->discard)
                n = v->discard;
            v->discard -= n;
            v->out_at += n;
            continue;
        }
        if (n > frames - done)
            n = frames - done;
        if (n > base->info.frames - v->produced)
            n = base->info.frames - v->produced;
        const int32_t *l = v->out[0] + v->out_at, *r = v->out[1] + v->out_at;
        int16_t *o = out + done * channels;
        if (channels == 2)
            for (uint32_t i = 0; i < n; i++) {
                o[2 * i] = to16(l[i]);
                o[2 * i + 1] = to16(r[i]);
            }
        else
            for (uint32_t i = 0; i < n; i++)
                o[i] = to16(l[i]);
        v->out_at += n;
        done += n;
        v->produced += n;
    }
    return (int)done;
}

static int convert_seek(struct pcm_source *base, uint32_t frame)
{
    struct converter *v = (struct converter *)base;
    uint32_t factor = 1u << v->stages;
    uint64_t start = (uint64_t)frame * factor;
    /* Enough input to fill every stage, kept a multiple of the factor so the
     * output phase matches playing from the beginning. */
    uint64_t pre = v->stages ? (uint64_t)factor * (HALFBAND_LENGTH + HALFBAND_WIDE_LENGTH) : 0;
    if (pre > start)
        pre = start;
    int r = v->in->ops->seek(v->in, start - pre);
    for (uint32_t s = 0; s < v->stages; s++)
        stage_reset(&v->stage[s], v->channels);
    v->in_avail = v->in_at = v->out_avail = v->out_at = 0;
    v->discard = (uint32_t)(pre / factor);
    v->produced = frame;
    return r;
}

static void convert_close(struct pcm_source *base)
{
    struct converter *v = (struct converter *)base;
    if (v->in)
        v->in->ops->close(v->in);
    for (uint32_t c = 0; c < 2; c++)
        for (uint32_t s = 0; s < MAX_STAGES; s++)
            free(v->stage[s].buf[c]);
    free(v->mid[0]);
    free(v->last[0]);
    if (v->mid[1] != v->mid[0]) /* mono aliases channel 1 to channel 0 */
        free(v->mid[1]);
    if (v->last[1] != v->last[0])
        free(v->last[1]);
    free(v);
}

static const struct pcm_source_ops convert_ops = {convert_read, convert_seek, convert_close};

struct pcm_source *pcm_from_blocks(struct block_source *in)
{
    if (!in)
        return 0;
    struct converter *v = calloc(1, sizeof *v);
    if (!v) {
        in->ops->close(in);
        return 0;
    }
    v->base.ops = &convert_ops;
    v->in = in;
    v->channels = in->channels;
    uint32_t rate = in->rate;
    uint64_t frames = in->frames;
    while (rate > 48000 && v->stages < MAX_STAGES) {
        v->stages++;
        rate /= 2;
        frames /= 2;
    }
    /* With two stages the first only needs to be wide; the last is the sharp one. */
    for (uint32_t s = 0; s < v->stages; s++) {
        struct halfband *h = &v->stage[s];
        int sharp = s == v->stages - 1;
        h->taps = sharp ? halfband_taps : halfband_wide_taps;
        h->length = sharp ? HALFBAND_LENGTH : HALFBAND_WIDE_LENGTH;
        h->sides = (h->length + 1) / 4;
        for (uint32_t c = 0; c < v->channels; c++)
            if (!(h->buf[c] = malloc((h->length - 1 + CHUNK) * sizeof(int32_t))))
                goto fail;
        stage_reset(h, v->channels);
    }
    for (uint32_t c = 0; v->stages && c < v->channels; c++)
        if (!(v->last[c] = malloc(CHUNK / 2 * sizeof(int32_t))) ||
            (v->stages == 2 && !(v->mid[c] = malloc(CHUNK / 2 * sizeof(int32_t)))))
            goto fail;
    if (v->channels == 1) { /* stage_run only touches channel 0 */
        v->last[1] = v->last[0];
        v->mid[1] = v->mid[0];
    }
    if (rate > 48000 || frames > 0xffffffffu)
        goto fail;
    v->base.info.rate = rate;
    v->base.info.channels = v->channels;
    v->base.info.frames = (uint32_t)frames;
    return &v->base;
fail:
    convert_close(&v->base);
    return 0;
}
