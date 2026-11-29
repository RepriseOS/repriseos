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

/* Decode ahead on a worker thread (pump.c). pump_attach returns 0 when the
 * worker is unavailable; callers then decode inline with pcm_read/pcm_seek. */
struct pump;
struct pump *pump_attach(struct pcm_stream *stream, uint32_t channels, uint32_t frames,
                         uint32_t rate);
uint32_t pump_read(struct pump *pump, uint32_t frame, int16_t *out, uint32_t frames);
/* Around file access and allocation: run the decode worker at its own
 * priority instead of below the UI (no effect on other tasks). */
void pump_io_enter(void);
void pump_io_leave(void);
/* Returns 0 if the worker was still inside the stream: it then closes the
 * pcm stream itself, and the caller must not. */
int pump_detach(struct pump *pump);

/* Decoder counters since boot (pump.c), for File Info. */
struct pump_stats {
    uint32_t decode_us, decoded_ms;      /* time spent decoding, audio produced */
    uint32_t long_waits, max_wait_ms;    /* reader waits of 100 ms or more; longest */
    uint32_t timeouts;                   /* reads that gave up */
    uint32_t seeks_forward, seeks_back;  /* reads outside the ring */
    uint32_t level_samples[4];           /* CPU level seen while a stream is open */
    int32_t min_lead_ms;                 /* lowest estimated Apple buffer (5 s in) */
    uint32_t boosts;                     /* times the worker was raised above the UI */
};
extern struct pump_stats pump_stats;
extern uint32_t opus_gaps, opus_decode_errors, opus_read_mismatches;
uint32_t pump_cpu_level(void);
uint32_t pump_cpu_requests(void);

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

/* ------------------------------------------------ lossless sources
 * Decoders that produce planar 32-bit samples scaled to 29 bits (28 + sign),
 * as Rockbox's FLAC decoder does, at their native rate. pcm_from_blocks wraps
 * one as a pcm_source: it halves the rate until it is at most 48 kHz and
 * rounds to 16 bits. */
#define BLOCK_DEPTH 29

struct block_source;

struct block_source_ops {
    /* The next run of frames: planes[0] and planes[1] (the same for mono) stay
     * valid until the next call. Returns the count, 0 at the end, <0 on error. */
    int (*next)(struct block_source *source, const int32_t *planes[2]);
    /* The next call to `next` starts exactly at `frame`. */
    int (*seek)(struct block_source *source, uint64_t frame);
    void (*close)(struct block_source *source);
};

struct block_source {
    const struct block_source_ops *ops;
    uint32_t rate, channels; /* channels is 1 or 2 */
    uint64_t frames;
};

struct pcm_source *pcm_from_blocks(struct block_source *source);
struct block_source *flac_source_open(void *file);
struct block_source *wav_source_open(void *file);
struct block_source *vorbis_source_open(void *file);
/* Nonzero when an open WAV file holds audio the native WAV reader cannot
 * play: more than 16 bits, above 48 kHz, more than two channels, or
 * WAVE_FORMAT_EXTENSIBLE. */
int wav_needs_decoder(void *file);

/* Native file access for decoders (offsets from the start of the file). */
int codec_file_read(void *file, void *data, uint32_t bytes);
int codec_file_seek(void *file, uint32_t offset);
uint32_t codec_file_size(void *file);

#endif
