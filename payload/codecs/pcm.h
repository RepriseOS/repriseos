/* SPDX-License-Identifier: GPL-3.0-only */

/*
 * Decoded audio sources: open a compressed file and pull 16-bit interleaved
 * PCM from it, with sample-accurate seeking.
 */

#ifndef CFW_CODECS_PCM_H
#define CFW_CODECS_PCM_H

#include <stdint.h>

struct pcm_info {
    uint32_t rate;
    uint32_t channels;
    uint32_t frames; /* total length */
};

/* ------------------------------------------------ used by the virtual WAV */
struct pcm_stream;

/* Nonzero when `path` has an extension decoded here. */
int pcm_handles(const char *path);
struct pcm_stream *pcm_open(const char *path, struct pcm_info *info);
/* Up to `frames` frames into `out`; returns the count, 0 at the end, <0 on error. */
int pcm_read(struct pcm_stream *stream, int16_t *out, uint32_t frames);
/* The next pcm_read starts exactly at `frame`. */
int pcm_seek(struct pcm_stream *stream, uint32_t frame);
void pcm_close(struct pcm_stream *stream);

/* ------------------------------------------------ implemented by decoders */
struct pcm_source;

struct pcm_source_ops {
    int (*read)(struct pcm_source *source, int16_t *out, uint32_t frames);
    int (*seek)(struct pcm_source *source, uint32_t frame);
    void (*close)(struct pcm_source *source);
};

struct pcm_source {
    const struct pcm_source_ops *ops;
    struct pcm_info info;
};

/* Largest number of frames a decoder may need to emit per read call. */
#define PCM_MIN_READ 5760

struct pcm_source *opus_source_open(void *file);

/* Native file access for decoders (offsets from the start of the file). */
int codec_file_read(void *file, void *data, uint32_t bytes);
int codec_file_seek(void *file, uint32_t offset);
uint32_t codec_file_size(void *file);

#endif
