/* SPDX-License-Identifier: GPL-3.0-only */

/*
 * Ogg Vorbis as a block source, on Rockbox's Tremor (fixed point, vorbisfile).
 *
 * Tremor hands out planar 24-bit samples; they are shifted to BLOCK_DEPTH and
 * pcm_from_blocks rounds them to 16 bits. ov_pcm_seek is sample-exact.
 */

#include "codeclib.h"
#include "ivorbisfile.h"
#include "pcm.h"

#define TREMOR_DEPTH 25 /* Tremor full scale is 1 << 24 (measured against ffmpeg) */
#define READ_FRAMES 2048

struct vorbis_source {
    struct block_source base;
    OggVorbis_File vf;
    int opened;
    void *file;
    uint32_t size, pos;
    int32_t *plane[2];
};

static size_t on_read(void *ptr, size_t size, size_t count, void *data)
{
    struct vorbis_source *s = data;
    int got = codec_file_read(s->file, ptr, (uint32_t)(size * count));
    if (got <= 0)
        return 0;
    s->pos += (uint32_t)got;
    return (size_t)got / size;
}

static int on_seek(void *data, ogg_int64_t offset, int whence)
{
    struct vorbis_source *s = data;
    ogg_int64_t to = whence == SEEK_CUR ? s->pos + offset : whence == SEEK_END ? s->size + offset : offset;
    if (to < 0 || to > s->size || codec_file_seek(s->file, (uint32_t)to))
        return -1;
    s->pos = (uint32_t)to;
    return 0;
}

static int on_close(void *data)
{
    (void)data;
    return 0;
}

static long on_tell(void *data)
{
    return (long)((struct vorbis_source *)data)->pos;
}

static int vorbis_next(struct block_source *base, const int32_t *planes[2])
{
    struct vorbis_source *s = (struct vorbis_source *)base;
    for (;;) {
        ogg_int32_t **pcm;
        int section;
        long n = ov_read_fixed(&s->vf, &pcm, READ_FRAMES, &section);
        if (n == 0)
            return 0;
        if (n < 0)
            continue; /* a hole in the stream: Tremor resynchronises on the next call */
        for (uint32_t c = 0; c < base->channels; c++)
            for (long i = 0; i < n; i++)
                s->plane[c][i] = pcm[c][i] * (1 << (BLOCK_DEPTH - TREMOR_DEPTH));
        planes[0] = s->plane[0];
        planes[1] = s->plane[base->channels > 1 ? 1 : 0];
        return (int)n;
    }
}

static int vorbis_seek(struct block_source *base, uint64_t frame)
{
    struct vorbis_source *s = (struct vorbis_source *)base;
    return ov_pcm_seek(&s->vf, (ogg_int64_t)frame) ? -1 : 0;
}

static void vorbis_close(struct block_source *base)
{
    struct vorbis_source *s = (struct vorbis_source *)base;
    if (s->opened)
        ov_clear(&s->vf);
    free(s->plane[0]);
    free(s->plane[1]);
    free(s);
}

static const struct block_source_ops vorbis_ops = {vorbis_next, vorbis_seek, vorbis_close};

struct block_source *vorbis_source_open(void *file)
{
    struct vorbis_source *s = calloc(1, sizeof *s);
    if (!s)
        return 0;
    s->base.ops = &vorbis_ops;
    s->file = file;
    s->size = codec_file_size(file);
    codec_file_seek(file, 0);
    ov_callbacks cb = {on_read, on_seek, on_close, on_tell};
    if (!s->size || ov_open_callbacks(s, &s->vf, NULL, 0, cb) != 0)
        goto fail;
    s->opened = 1;
    vorbis_info *vi = ov_info(&s->vf, -1);
    ogg_int64_t total = ov_pcm_total(&s->vf, -1);
    if (!vi || vi->channels < 1 || total <= 0)
        goto fail;
    s->base.rate = (uint32_t)vi->rate;
    s->base.channels = vi->channels > 1 ? 2 : 1;
    s->base.frames = (uint64_t)total;
    for (uint32_t c = 0; c < s->base.channels; c++)
        if (!(s->plane[c] = malloc(READ_FRAMES * sizeof(int32_t))))
            goto fail;
    return &s->base;
fail:
    vorbis_close(&s->base);
    return 0;
}
