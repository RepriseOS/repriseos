# PCM output

`rv_pcm.h` plays PCM through the headphone output without a track. One extension holds the output at a time.

| Call | Does | Task |
|---|---|---|
| `rv_pcm_open` | Takes the output with a source | UI |
| `rv_pcm_close` | Gives it back | UI |
| `rv_pcm_rate_set` | 44100 or 48000 Hz | any |
| `rv_pcm_volume_set` | The volume level and mute | any |
| `rv_pcm_status` | Rate, volume, ring level and underruns | any |

Apple's output device asks for `RV_PCM_BLOCK_FRAMES` (1024) frames at a time. The core runs Apple's own fill first, which carries the player and the menu clicks, then adds the source. Frames are interleaved stereo signed 16-bit at the output's rate. They join after the [audio effects](audio.md).

## Sources

A source is either a ring or a pull callback.

| Source | For |
|---|---|
| `ring` | PCM that arrives from elsewhere: a USB stream (`iso_ring` of [USB connections](usb.md)) or a task that renders ahead. One producer writes with `rv_pcm_ring_write`, the core reads |
| `ring` with `RV_PCM_FLAG_FOLLOW` | a ring filled on another clock, such as a computer's. The core waits until the ring holds `latency_frames`, then takes one frame more or less per block to hold it there |
| `pull` | PCM made on demand, such as a tone or a metronome. It runs with the output device locked, on MeCCAIOTask or on the task that restarts the output, and returns without waiting. It hands work for the UI task, such as closing the output, to [`rv_ui_post`](ui.md#timers). Build it `RV_ARM` |

A ring holds at least `RV_PCM_BLOCK_FRAMES` frames. A ring that runs short counts an underrun and plays silence for the block. A following ring plays the frames it has left, then waits for its level again. `latency_frames` runs from 512 frames to the ring's size less 1280, so a following ring holds at least 2048 frames. 0 takes half the ring, which needs a ring of at least 4096 frames.

## Rate, volume and the player

Without `RV_PCM_FLAG_OVER_PLAYER` the player pauses and Sound Check goes to 0 dB until the next track. The output opens at the source's `rate`, 44100 or 48000 Hz. With `rate` 0 the output keeps the rate the last track left. Set `rate` for a ring rendered at a fixed rate. `rv_pcm_rate_set` changes the rate while the output is open. `rv_pcm_rate_set` and `rv_pcm_volume_set` reach Apple on the UI task within 100 ms. Until the rate is applied, the core drops a ring's frames and the ring is silent. `rate` of `rv_pcm_status` gives the applied rate. A `pull` gets the current rate with each call. When a track the user starts changes the rate, the core sets the source's rate again. The output opens at Apple's volume. `rv_pcm_volume_set` sets a level from 0, silent, to `RV_PCM_VOLUME_MAX` (256), Apple's loudest volume. The steps are even steps of Apple's volume level, so they follow Apple's volume curve and are not decibels. The Volume Limit and the paused track's volume adjustment apply. Mute silences the source and keeps the clicks. `rv_pcm_close` puts Apple's rate and volume back and leaves the player paused.

With `RV_PCM_FLAG_OVER_PLAYER` the source plays over the music at the player's rate and volume. `rate` is 0, and `rv_pcm_rate_set` and `rv_pcm_volume_set` return `RV_CONFLICT`.

The core closes the output when the module that holds the source, its ring, `pull` or `arg` unloads. Keep a ring's frames allocated until `rv_pcm_close` returns. Keep a USB `iso_ring`'s frames until `rv_usb_close` has returned too.

While the iPod sends its audio to a USB accessory, such as a car, `rv_pcm_open` returns `RV_CONFLICT`. Before the extension's [`ready`](modules.md#the-start) it returns `RV_NOT_READY`. It returns `RV_NO_MEMORY` without the heap for the core's timer. `rv_pcm_rate_set`, `rv_pcm_volume_set` and `rv_pcm_status` return `RV_NOT_BOUND` without the output.

Set `struct_size` of the status to `sizeof(struct rv_pcm_status)` before the call. The core writes at most that many bytes. `playing` of `rv_pcm_status` is 1 while a ring plays and 0 while it fills. For a `pull` it is 1 once the callback ran. Mute keeps it.

## Example: a metronome

```c
static uint32_t phase;

static RV_ARM void tick(void *arg, int16_t *pcm, uint32_t frames, uint32_t rate)
{
    (void)arg;
    uint32_t beat = rate / 2, click = rate / 100, half = rate / 2000; /* 120 bpm */
    for (uint32_t i = 0; i < frames; i++, phase = phase + 1 < beat ? phase + 1 : 0) {
        if (phase >= click)
            continue;
        int v = (phase / half) & 1 ? 6000 : -6000;
        pcm[2 * i] = rv_saturate16(pcm[2 * i] + v);
        pcm[2 * i + 1] = rv_saturate16(pcm[2 * i + 1] + v);
    }
}

static const struct rv_pcm_source source = {
    .struct_size = sizeof source, .flags = RV_PCM_FLAG_OVER_PLAYER, .pull = tick};
```

`rv_pcm_open(self, &source, NULL)` starts it, `rv_pcm_close(self)` stops it.
