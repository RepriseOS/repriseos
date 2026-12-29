/* SPDX-License-Identifier: GPL-3.0-only */

/* PCM into the headphone output, see docs/pcm.md. One extension
 * holds the output at a time. Apple's output device asks for
 * RV_PCM_BLOCK_FRAMES frames at a time on MeCCAIOTask. The core runs Apple's
 * fill first, which carries the player and the menu clicks, then adds the
 * source: a ring the core drains, or a pull callback. Frames are interleaved
 * stereo signed 16-bit at the output's rate, the left sample in the low half
 * of a ring frame. They join after the audio effects (docs/audio.md).
 *
 * A pull callback runs on the audio task. Screen and player services belong
 * on the UI task: the callback hands that work over with rv_ui_post. */

#ifndef RV_PCM_H
#define RV_PCM_H
#include "rv_api.h"

enum { RV_PCM_BLOCK_FRAMES = 1024, RV_PCM_VOLUME_MAX = 256 };

/* A ring of frames. One producer moves `head`, one consumer moves `tail`;
 * both run free and wrap at 2^32. `size` is a power of two and
 * at least RV_PCM_BLOCK_FRAMES. */
struct rv_pcm_ring {
    uint32_t *frames;
    uint32_t size;
    volatile uint32_t head, tail;
};

static inline uint32_t rv_pcm_ring_level(const struct rv_pcm_ring *ring)
{
    return ring->head - ring->tail;
}

/* Adds up to `count` frames and returns how many fitted. */
static inline uint32_t rv_pcm_ring_write(struct rv_pcm_ring *ring, const uint32_t *frames,
                                         uint32_t count)
{
    uint32_t head = ring->head, room = ring->size - (head - ring->tail);
    if (count > room)
        count = room;
    for (uint32_t i = 0; i < count; i++)
        ring->frames[(head + i) & (ring->size - 1)] = frames[i];
    __asm__ volatile("" ::: "memory"); /* the frames land before `head` moves */
    ring->head = head + count;
    return count;
}

enum rv_pcm_flag {
    /* Play over the player: no pause, the player's rate and the user's
     * volume. rv_pcm_rate_set and rv_pcm_volume_set return RV_CONFLICT. */
    RV_PCM_FLAG_OVER_PLAYER = 1u << 0,
    /* A ring filled on another clock, such as a USB host's. The core lets it
     * fill to `latency_frames` before it plays, then takes one frame more or
     * less per block to hold it there. A ring without the flag plays exactly
     * RV_PCM_BLOCK_FRAMES per block. */
    RV_PCM_FLAG_FOLLOW = 1u << 1,
};

/* Exactly one of `ring` and `pull`. The source stays valid until
 * rv_pcm_close. */
struct rv_pcm_source {
    uint32_t struct_size; /* sizeof(struct rv_pcm_source) */
    uint8_t flags;        /* rv_pcm_flag bits */
    uint8_t reserved;     /* 0 */
    /* RV_PCM_FLAG_FOLLOW's level: from 512 frames to the ring's size less
     * RV_PCM_BLOCK_FRAMES + 256. 0 takes half the ring, which needs a ring of
     * at least 4096 frames. */
    uint16_t latency_frames;
    struct rv_pcm_ring *ring;
    /* Under the output device's lock, on MeCCAIOTask or on the task that
     * restarts the output: adds `frames` frames at `rate` into `pcm`, which
     * holds Apple's output, and keeps what is there (rv_saturate16 of
     * rv_audio.h). No waits, no heap and no core service but rv_ui_post. Build
     * it RV_ARM. */
    void (*pull)(void *arg, int16_t *pcm, uint32_t frames, uint32_t rate);
    /* The rate the output opens at: 44100 or 48000, as rv_pcm_rate_set sets it.
     * 0 keeps the output's rate, which the last track left: for a `pull` and
     * for a ring rendered at rv_pcm_status' rate. 0 with RV_PCM_FLAG_OVER_PLAYER. */
    uint32_t rate;
};

/* The output as the core last played it. The caller sets struct_size, and
 * rv_pcm_status writes at most that many bytes. */
struct rv_pcm_status {
    uint32_t struct_size; /* sizeof(struct rv_pcm_status) */
    uint32_t rate;        /* in Hz */
    uint16_t volume;      /* as rv_pcm_volume_set set it */
    uint8_t muted;
    uint8_t playing;      /* 1 while a ring plays, or once `pull` ran; mute keeps it */
    uint32_t level;       /* frames in the ring; 0 for a pull */
    uint32_t underruns;   /* times the ring ran short while playing */
};

/* Takes the output. Without RV_PCM_FLAG_OVER_PLAYER the player pauses, Sound
 * Check goes to 0 dB until the next track and Apple's analog volume follows
 * rv_pcm_volume_set. A track the user starts meanwhile mixes in, and the core
 * sets its rate back. RV_ALREADY_BOUND while another extension holds the
 * output, RV_CONFLICT while this one does or while the audio goes to a USB
 * accessory, RV_NOT_READY before `ready`, RV_UNSUPPORTED for an unknown flag, RV_BAD_ARGUMENT for a bad
 * source, RV_NO_MEMORY without the heap for the core's timer. UI task. */
int (rv_pcm_open)(rv_extension_handle self, const struct rv_pcm_source *source, void *arg);
/* Gives the output back. The output device stops around the swap, so `pull`
 * has returned. Apple's rate and volume come back, and the player stays
 * paused. The core closes the output when the module that holds the
 * source, its ring, `pull` or `arg` unloads. UI task. */
void (rv_pcm_close)(rv_extension_handle self);
/* 44100 or 48000, else RV_BAD_ARGUMENT. Any task: the core applies it on the
 * UI task within 100 ms and drops a ring's frames until then. RV_NOT_BOUND
 * without the output. */
int (rv_pcm_rate_set)(rv_extension_handle self, uint32_t rate);
/* `level` from 0, silent, to RV_PCM_VOLUME_MAX, Apple's loudest volume, in
 * even steps of Apple's volume level; a larger level is the loudest. Apple's
 * volume curve, the Volume Limit and the paused track's volume adjustment
 * apply. The output opens at Apple's volume. `muted` silences the source
 * and keeps the clicks. RV_NOT_BOUND without the output. Any task: applied on
 * the UI task within 100 ms. */
int (rv_pcm_volume_set)(rv_extension_handle self, uint32_t level, int muted);
/* RV_NOT_BOUND without the output. Any task. */
int (rv_pcm_status)(rv_extension_handle self, struct rv_pcm_status *status);

#endif
