/* SPDX-License-Identifier: GPL-3.0-only */

/* PCM into the headphone output (rv_pcm.h). Apple's output device calls its
 * fill callback for every 1024 frames it plays, on MeCCAIOTask under the
 * device's lock. While an extension holds the output, the core's callback
 * runs Apple's first, which mixes the player and the menu clicks, then adds
 * the source. A following ring takes 1023 or 1025 frames while it sits off
 * its target level, which keeps a source on another clock in step. Rate and
 * volume reach Apple on the UI task: AudioMixer_SetOutputRate and
 * Volume_Apply keep Apple's limits. */

#include "runtime/internal.h"
#include "osos.h"
#include "resident/patch.h"
#include "rv_api.h"
#include "rv_pcm.h"
#include "osos-2.0.5.h"

enum { TICK_MS = 50, BAND = 256 };

typedef void (*Fill)(u32 frames, void **buffer);

static struct {
    Pkg *owner;
    const struct rv_pcm_source *source;
    void *arg;
    struct rv_timer *timer;
    Fill apple_fill;
    void *mixer;
    u32 apple_volume, apple_rate, latency;
    volatile u32 rate, applied_rate, underruns;
    volatile uint16_t level, applied_level;
    volatile uint8_t muted, applied_muted, filling, playing;
} pcm;

static PATCH_ARM int16_t saturate(int32_t v)
{
    return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v;
}

static PATCH_ARM void add_ring(int16_t *out, u32 frames)
{
    struct rv_pcm_ring *r = pcm.source->ring;
    u32 level = r->head - r->tail, take = frames;
    int follow = (pcm.source->flags & RV_PCM_FLAG_FOLLOW) != 0;
    if (pcm.rate != pcm.applied_rate) {
        r->tail = r->head; /* frames for another rate */
        pcm.filling = follow;
        pcm.playing = 0;
        return;
    }
    if (level < frames + follow) {
        int played = pcm.playing;
        pcm.underruns += played;
        pcm.filling = follow;
        pcm.playing = 0;
        if (!follow || !played)
            return;
        frames = take = level; /* the end of a stream plays out */
    } else {
        if (pcm.filling && level < pcm.latency)
            return;
        pcm.filling = 0;
        pcm.playing = 1;
        if (follow)
            take += (level > pcm.latency + BAND) - (level < pcm.latency - BAND);
    }
    u32 tail = r->tail, mask = r->size - 1;
    if (!pcm.muted)
        for (u32 i = 0; i < frames; i++) {
            /* A block that takes a frame less plays its last one twice. */
            uint32_t f = r->frames[(tail + (i < take ? i : take - 1)) & mask];
            out[2 * i] = saturate(out[2 * i] + (int16_t)f);
            out[2 * i + 1] = saturate(out[2 * i + 1] + (int16_t)(f >> 16));
        }
    r->tail = tail + take;
}

/* MeCCAIOTask, under the output device's lock. */
static PATCH_ARM void fill(u32 frames, void **buffer)
{
    pcm.apple_fill(frames, buffer);
    if (pcm.source->ring) {
        add_ring(*buffer, frames);
    } else if (!pcm.muted) {
        pcm.source->pull(pcm.arg, *buffer, frames,
                         RV_FIELD(pcm.mixer, AudioMixer_output_rate, u32));
        pcm.playing = 1;
    }
}

/* Apple's loudest volume level, which RV_PCM_VOLUME_MAX stands for. */
static u32 ceiling(void *volume)
{
    return RV_METHOD(volume, Volume_ceiling_method, u32 (*)(void *))(volume);
}

/* UI task: rate and volume reach Apple. A track the user starts sets the
 * mixer's rate, and the next tick sets the source's again. Over the player
 * the source follows the player's rate. */
static void tick(void *arg)
{
    (void)arg;
    u32 now = RV_FIELD(pcm.mixer, AudioMixer_output_rate, u32);
    if (pcm.source->flags & RV_PCM_FLAG_OVER_PLAYER) {
        pcm.rate = pcm.applied_rate = now;
        return;
    }
    u32 rate = pcm.rate;
    pcm.applied_rate = now;
    if (rate != now) {
        u32 set = rate;
        NATIVE_CALL(AudioMixer_SetOutputRate)(pcm.mixer, &set);
        pcm.applied_rate = RV_FIELD(pcm.mixer, AudioMixer_output_rate, u32);
    }
    u32 level = pcm.level;
    uint8_t muted = pcm.muted;
    if (level != pcm.applied_level || muted != pcm.applied_muted) {
        pcm.applied_level = level;
        pcm.applied_muted = muted;
        void *volume = NATIVE_CALL(Volume_Get)();
        NATIVE_CALL(Volume_Apply)(volume, level * ceiling(volume) / RV_PCM_VOLUME_MAX, 0);
    }
}

/* The headphone output's class. Audio to a USB accessory goes out through
 * another, which keeps its fill callback elsewhere. */
static int headphones(void *output)
{
    return (u32)RV_METHOD(output, AudioOutputDevice_stop_method, int (*)(void *)) ==
           ADDR_AudioOutputDevice_Stop;
}

static int owns(rv_extension_handle self)
{
    return self && pcm.owner == (Pkg *)self;
}

static int rate_ok(u32 rate)
{
    return rate == 44100 || rate == 48000;
}

int rv_pcm_open(rv_extension_handle self, const struct rv_pcm_source *source, void *arg)
{
    Pkg *p = (Pkg *)self;
    const struct rv_pcm_ring *ring = source ? source->ring : NULL;
    u32 latency = !ring ? 0 : source->latency_frames ? source->latency_frames : ring->size / 2;
    if (!p || !source || source->struct_size < sizeof *source || source->reserved ||
        !ring == !source->pull ||
        (source->rate &&
         (!rate_ok(source->rate) || (source->flags & RV_PCM_FLAG_OVER_PLAYER))) ||
        (ring && (!ring->frames || ring->size < RV_PCM_BLOCK_FRAMES ||
                  (ring->size & (ring->size - 1)))) ||
        ((source->flags & RV_PCM_FLAG_FOLLOW) &&
         (!ring || latency < 2 * BAND ||
          latency + RV_PCM_BLOCK_FRAMES + BAND > ring->size)))
        return BAD_ARGUMENT;
    if (source->flags & ~(RV_PCM_FLAG_OVER_PLAYER | RV_PCM_FLAG_FOLLOW))
        return RV_UNSUPPORTED;
    if (pcm.owner)
        return pcm.owner == p ? CONFLICT : ALREADY_BOUND;
    if (!rvx_ready())
        return RV_NOT_READY;
    void *output = NATIVE_CALL(AudioOutputDevice_Get)();
    if (!headphones(output))
        return CONFLICT;
    pcm.timer = rv_timer_repeat(self, TICK_MS, tick, NULL);
    if (!pcm.timer)
        return NO_MEMORY;
    pcm.owner = p;
    pcm.source = source;
    pcm.arg = arg;
    pcm.latency = latency;
    pcm.underruns = 0;
    pcm.filling = (source->flags & RV_PCM_FLAG_FOLLOW) != 0;
    pcm.playing = 0;
    void *mixer = pcm.mixer = NATIVE_CALL(AudioMixer_Get)();
    pcm.apple_rate = pcm.rate = pcm.applied_rate = RV_FIELD(mixer, AudioMixer_output_rate, u32);
    if (source->rate)
        pcm.rate = source->rate; /* the next tick applies it */
    void *volume = NATIVE_CALL(Volume_Get)();
    u32 top = ceiling(volume);
    pcm.apple_volume = RV_FIELD(volume, Volume_current, u32);
    pcm.level = pcm.applied_level =
        top && pcm.apple_volume < top ? pcm.apple_volume * RV_PCM_VOLUME_MAX / top
                                      : RV_PCM_VOLUME_MAX;
    pcm.muted = pcm.applied_muted = 0;
    if (!(source->flags & RV_PCM_FLAG_OVER_PLAYER)) {
        void *player = NATIVE_CALL(MediaPlayer_GetInstance)();
        if (player && NATIVE_CALL(MediaPlayer_IsPlaying)(player))
            NATIVE_CALL(MediaPlayer_Pause)(player);
        NATIVE_CALL(AudioMixer_SetSoundCheckGain)(mixer, 0);
    }
    pcm.apple_fill = RV_FIELD(output, AudioOutputDevice_fill_callback, Fill);
    __asm__ volatile("" ::: "memory");
    RV_FIELD(output, AudioOutputDevice_fill_callback, void *) = (void *)fill;
    return OK;
}

void rv_pcm_close(rv_extension_handle self)
{
    if (!owns(self))
        return;
    void *output = NATIVE_CALL(AudioOutputDevice_Get)();
    /* A switch to a USB accessory's output puts Apple's callback back. */
    if (headphones(output)) {
        NATIVE_CALL(AudioOutputDevice_Stop)(output);
        RV_FIELD(output, AudioOutputDevice_fill_callback, void *) = (void *)pcm.apple_fill;
        NATIVE_CALL(AudioOutputDevice_Start)(output);
    }
    rv_timer_stop(self, &pcm.timer);
    if (!(pcm.source->flags & RV_PCM_FLAG_OVER_PLAYER)) {
        u32 rate = pcm.apple_rate;
        if (RV_FIELD(pcm.mixer, AudioMixer_output_rate, u32) != rate)
            NATIVE_CALL(AudioMixer_SetOutputRate)(pcm.mixer, &rate);
        NATIVE_CALL(Volume_Apply)(NATIVE_CALL(Volume_Get)(), pcm.apple_volume, 0);
    }
    pcm.owner = NULL;
    pcm.source = NULL;
    pcm.timer = NULL;
}

int rv_pcm_rate_set(rv_extension_handle self, uint32_t rate)
{
    if (!owns(self))
        return NOT_BOUND;
    if (pcm.source->flags & RV_PCM_FLAG_OVER_PLAYER)
        return CONFLICT;
    if (!rate_ok(rate))
        return BAD_ARGUMENT;
    pcm.rate = rate;
    return OK;
}

int rv_pcm_volume_set(rv_extension_handle self, uint32_t level, int muted)
{
    if (!owns(self))
        return NOT_BOUND;
    if (pcm.source->flags & RV_PCM_FLAG_OVER_PLAYER)
        return CONFLICT;
    pcm.level = (uint16_t)(level < RV_PCM_VOLUME_MAX ? level : RV_PCM_VOLUME_MAX);
    pcm.muted = muted != 0;
    return OK;
}

/* Writes the caller's struct_size bytes, at most the whole status. */
int rv_pcm_status(rv_extension_handle self, struct rv_pcm_status *out)
{
    if (!out)
        return BAD_ARGUMENT;
    if (!owns(self))
        return NOT_BOUND;
    struct rv_pcm_ring *r = pcm.source->ring;
    const struct rv_pcm_status status = {out->struct_size,
                                         pcm.applied_rate,
                                         pcm.level,
                                         pcm.muted,
                                         pcm.playing,
                                         r ? r->head - r->tail : 0,
                                         pcm.underruns};
    u32 bytes = status.struct_size < sizeof status ? status.struct_size : sizeof status;
    for (u32 i = 0; i < bytes; i++)
        ((uint8_t *)out)[i] = ((const uint8_t *)&status)[i];
    return OK;
}

/* Closes the output when `m` holds its source, its ring, its pull or its
 * argument. */
static void forget(Pkg *p, const struct rvx_module *m)
{
    if (pcm.owner != p)
        return;
    const void *refs[] = {pcm.source, pcm.source->ring, (const void *)pcm.source->pull,
                          pcm.arg};
    int inside = m == p->modules;
    for (u32 i = 0; i < 4; i++)
        inside |= refs[i] && (uintptr_t)refs[i] - (uintptr_t)m->image < m->size;
    if (inside)
        rv_pcm_close((rv_extension_handle)p);
}

static int idle(void)
{
    return !pcm.owner;
}

const struct rvx_library rvx_library __attribute__((used, section(".rvx.overlay"))) = {
    RVX_LIBRARY_MAGIC, rvx_library_exports, forget, idle, NULL};
