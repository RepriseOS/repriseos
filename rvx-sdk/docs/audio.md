# Audio effects

An audio effect filters the output PCM at `RV_SITE_AudioOutputQueue_Get_call`, after Apple's EQ, for everything the iPod plays. Bind with `RV_HOOK_FILTER_AT` at the effect's stage priority from `rv_audio.h`. The priority fixes the order of the effects. Filters run lowest priority first. An effect that belongs between two stages binds at a value between them. The filter runs on the pump task, the task that sends the PCM to the output.

| Stage | Priority |
|---|---|
| `RV_AUDIO_STAGE_CROSSFEED` | 100 |
| `RV_AUDIO_STAGE_TONE` | 200 |
| `RV_AUDIO_STAGE_BASS_ENHANCEMENT` | 300 |
| `RV_AUDIO_STAGE_FATIGUE_REDUCTION` | 400 |
| `RV_AUDIO_STAGE_SURROUND` | 500 |
| `RV_AUDIO_STAGE_CHANNELS` | 600 |
| `RV_AUDIO_STAGE_COMPRESSOR` | 700 |
| `RV_AUDIO_STAGE_BALANCE` | 800 |
| `RV_AUDIO_STAGE_DITHER` | 900 |

```c
static const struct rv_hook hooks[] = {
    RV_HOOK_FILTER_AT(RV_SITE_AudioOutputQueue_Get_call, on_output, RV_AUDIO_STAGE_COMPRESSOR),
};
```

When `rv_audio_stereo16` returns 1, the buffer holds interleaved 16-bit stereo at the output sample rate. The effect processes it in place. Pass any other buffer on unchanged. An effect set to Off should pass the buffer through without per-sample work. Build per-sample loops as ARM; see [ARM](modules.md#arm).

## Shared helpers

`rv_audio.h` holds the shared helpers as inline functions. The `dsp` library of the extensions repository holds the limiter, the fade behind it, the filter designs and the double-precision maths. An effect lists `dsp` under `[libraries] required` and includes `dsp.h`. See [Libraries](modules.md#libraries).

| Call | |
|---|---|
| `rv_audio_stereo16(context, frames, min_rate, max_rate, &rate)` | 1 when `frames` is above 0 and the output behind the site's third argument is 16-bit stereo at a rate from `min_rate` to `max_rate`, with `rate` that rate |
| `rv_fracmul(a, b)` | a times b, both Q31 |
| `rv_saturate16(sample)` | clamped to S16 |
| `struct rv_handoff`, `rv_handoff_publish(&handoff, &next, set, bytes)`, `rv_handoff_pending(&handoff)`, `rv_handoff_take(&handoff, &playing, &next, bytes)` | a set of values passed from the UI task to the pump task; call `publish` on the UI task; on the pump task, call `take` when `pending` is 1; `take` copies one whole set, even when a publish lands during the copy |
| `struct rv_fade`, `rv_fade_start(&fade, lead)`, `rv_fade_run(&fade, run, &playing, &fading, samples, frames)` | a fade from the old state to the new; `run` processes one state over a buffer in place; `rv_fade_run` runs `playing` and, during a fade, `fading` on a copy, and mixes the two |
| `rv_fade_switching(&fade)` | 1 while a fade between a pass-through state and a running one lasts, see below |
| `struct rv_effect`, `rv_effect_publish(&effect, &next, set, bytes)`, `rv_effect_pending(&effect, rate)`, `rv_effect_taken(&effect, rate, lead)` | what an effect keeps beside its two states: the handoff, the fade and the rate that plays; `pending` is 1 when a set waits and no on/off fade lasts, or the rate changed; `taken` runs after a take. At an unchanged rate it starts the fade with `lead` frames. At a new rate it ends the fade |

For a handoff of its own, an extension masks interrupts with `rv_irq_save` and `rv_irq_restore` for a few instructions.

```c
static uint32_t on_output(uint32_t samples, uint32_t frames, uint32_t context, const void *next)
{
    uint32_t rate;
    if (rv_audio_stereo16((const void *)context, frames, 0, UINT32_MAX, &rate))
        effect_process((int16_t *)samples, frames, rate);
    return rv_hook_next(next, samples, frames, context, 0, 0, 0);
}
```

## Changing a set while audio plays

Switching sets at a buffer edge clicks. Keep the old state as a second instance.

1. Copy `playing` into `fading`.
2. Take the new set into `playing` with `rv_handoff_take`.
3. Call `rv_effect_taken`. Without a `struct rv_effect`, call `rv_fade_start`.

`rv_fade_run` then blends old into new over `RV_FADE_FRAMES` (128, about 3 ms at 44.1 kHz), in chunks of `RV_FADE_CHUNK_FRAMES`. It takes `run` as an `rv_fade_run_fn`, `void (*)(void *state, int16_t *samples, uint32_t frames)`, which processes one state, a set plus its history, in place.

A new state that must fill first, such as a look-ahead delay line, passes its length as `lead`. For those frames only the old state is heard. A set published during a fade restarts it from the current output.

A sample rate change comes with a new track. Skip the fade then: clear the state's history and end the fade. `rv_effect_taken` ends the fade. The effect clears its own state.

## Keeping peaks under full scale

A precut equal to an effect's largest gain lets peaks through. Phase shifts can line peaks up.

An effect that can go over full scale writes int32 output at the S16 scale. It passes that output to a `dsp_limiter` in place of saturating. The limiter adds 32 frames of latency. A zeroed limiter is at rest.

- The gain ramps down linearly over the 32 frames before an over.
- It holds until the last over has played.
- It returns to unity with a time constant of 4,096 frames, about 90 ms at 44.1 kHz.
- Both channels share the gain.
- At unity, samples pass unchanged, 32 frames late.
- Input above +24 dB is clamped first.

With fades, call `dsp_fade_run_limited` in place of `rv_fade_run`. A pass-through `playing` with no fade runs no per-sample work.

- Its `run` reads S16 from `in`, writes at most `DSP_LIMITER_CHUNK_FRAMES` wide frames to `out` and returns 1.
- For a pass-through state such as Off, `run` returns 0 without writing.
- Two running states blend before the shared limiter.
- If one state passes through, the other's limited output blends with the undelayed buffer.
- When turning on, rest the limiter and start the fade with a lead of at least `DSP_LIMITER_FRAMES`.

Turning on or off shifts the output by the limiter's 32 frames, inside the blend. The blend is a brief comb filter, with notches every 1,378 Hz from 689 Hz at 44.1 kHz. `rv_fade_switching(&fade)` is 1 during such a blend. Take a pending set once it is 0, as `rv_effect_pending` does:

```c
if (rv_effect_pending(&effect, rate))
    take(rate);
```

```c
static int run(void *state, const int16_t *in, int32_t *out, uint32_t frames)
{
    if (((struct state *)state)->mode == MODE_OFF)
        return 0;
    /* ... out[i] = wide result, rounded to the S16 scale ... */
    return 1;
}

dsp_fade_run_limited(&effect.fade, &limiter, run, &playing, &fading, samples, frames);
```

## The `dsp` library

| Group | Functions | Task |
|---|---|---|
| Limiter | `struct dsp_limiter`, `dsp_limiter_rest`, `dsp_limiter_run`, `dsp_fade_run_limited` | pump task |
| Biquad designs | `dsp_biquad`, `dsp_bishelf`, `dsp_attenuate`, `dsp_response`, `dsp_peak` | UI task (double precision) |
| Cascade, with headroom between stages | `struct dsp_stage`, `dsp_stage_set`, `dsp_cascade_run`, `dsp_cascade_rest` | `dsp_cascade_run` on the pump task |
| Maths for designs and editor curves | `dsp_exp`, `dsp_log`, `dsp_sin_cos`, `dsp_sqrt`, `dsp_decibels` | UI task (double precision) |

## Audio formats

A format extension plays files Apple's player cannot play. The `codec` library of the extensions repository binds the player's sites for every format. It supplies its own media parser and its own decoder, and Apple's player plays the file the way it plays MP3 and AAC: the parser cuts the file into chunks, one frame or packet each, as the stream cache reads it, and the decoder turns one chunk at a time into PCM on the decode task.

| Site | Arguments | The library's use |
|---|---|---|
| `RV_SITE_MediaStream_Open_CreateParser_call` | (factory, path, out_parser) | hands over the parser the library opened for the path at `TrackLoader_OpenUpcoming_OpenStream_call` |
| `RV_SITE_TrackLoader_OpenUpcoming_OpenStream_call` | (engine, path, out_id, params) | opens the codec for a claimed path and records the stream id; marks a refused file unplayable and queues 1 ms of silence in its place |
| `RV_SITE_MediaStream_ReserveBlocks_CountFileBlocks_call` | (stream, out_blocks) | gives the 1 ms placeholder one block. The look-ahead reaches past a run of refused files to the next playable track |
| `RV_SITE_MeCCATrackLoader_StartStream_slot` | (loader, start, end) | a selected track that fails to start moves on to the next playable track |
| `RV_SITE_AudioDecoder_SelectForCodec_entry` | (slot, format) | installs the library's decoder for a stream of its parsers; the stream id is in `Audio_CurrentStreamId` |
| `RV_SITE_SysInfo_AudioCodecs_CloseDict_call` | (writer, indent) | adds each bound format to `AudioCodecs` in SysInfoExtended |

`RV_SITE_SysInfo_WAVMaximumSampleRate_call`, `RV_SITE_SysInfo_WAVMaximumBitDepth_call` and their AIFF twins carry (writer, key, value, indent) for the limits Apple writes for WAV and AIFF.

The library reports each file to Apple's player as one WAV track at the rate the decoder delivers. Apple's stream cache holds the compressed file, cut into chunks. The decoder hands Apple 16-bit PCM. The decode task runs below the UI task while the output ring is above half of its highest fill. Below that it runs at Apple's priority 7, above the UI task, until the ring is back above three quarters of its highest fill. Sources above 48 kHz are halved once. Sources above 96 kHz are refused. Sources over 16 bits are dithered.

A format extension lists `codec` under `[libraries] required` and hands the library a `struct codec` with `codec_bind` in its entry and `codec_unbind` in its unload. When a stream of the codec is open, `codec_unbind` stops playback. It waits up to 2 s for Apple to close the stream, then closes any framer left. The codec names its `AudioCodecs` entry and its limits and claims paths by extension. Its two halves run on two tasks:

| Half | Task | Calls |
|---|---|---|
| framer | where Apple opens the stream for `open`, the stream cache task for `next` and `seek` | `open` reads the header with `codec_read` and answers one of the results below; `next` finds the first chunk in the bytes it is given, or how many to drop, or that it needs more; `seek` names the file offset to read from so that the first chunk starts at or before a frame; `close` frees the framer's state, on whichever task drops the stream |
| decoder | Audio_StartStream for `start`, the decode task for `decode` and `reset` | `start` reads nothing from the disk and builds its state from what the framer's `open` read; `decode` turns one chunk into planar int32 samples; `reset` runs before the first chunk after a seek, with the stream frame that chunk's output starts at, 0 at the stream's beginning; `stop` frees the decoder's state |

| Result of `open` | Meaning |
|---|---|
| `CODEC_OPEN_APPLE` | the next codec, then Apple's parser, takes the file |
| `CODEC_OPEN_REFUSED` | the codec's file, unplayable: the player passes over it |
| `CODEC_OPEN_STARTED` | the codec plays it |

A codec's `open` that runs out of memory answers `CODEC_OPEN_APPLE`. Apple's parser then plays the file if it can.
