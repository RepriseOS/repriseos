# Events

`rv_events.h` tells a module when something changes, so it needs no timer that checks. It is the core library `events`. The core loads it with the first module whose manifest lists an event.

```toml
[[module]]
name = "main"
trigger = "always"
events = ["song", "queue"]
```

```c
static void event(uint32_t event, uint32_t value)
{
    if (event == RV_EVENT_SONG || event == RV_EVENT_QUEUE)
        refresh();
}

RV_DESCRIPTOR(extension, .event = event);
```

A module that lists events and has no `event` callback does not load.

An event means "this changed, read the state". It runs on the UI task. Changes that come close together give one call. An event never loads a module: list it on a module that is loaded when the event matters, such as `main`.

| Manifest name | Event | Comes when |
|---|---|---|
| `track-ended` | `RV_EVENT_TRACK_ENDED` | a track played to its end or was left. See [Tracks that ended](#tracks-that-ended) |
| `song` | `RV_EVENT_SONG` | another item plays |
| `chapter` | `RV_EVENT_CHAPTER` | another chapter of the item plays |
| `artwork` | `RV_EVENT_ARTWORK` | the cover of the item changed |
| `position` | `RV_EVENT_POSITION` | the position moved on, about once a second. It waits while the screen is dark |
| `play-state` | `RV_EVENT_PLAY_STATE` | playback started, paused or stopped |
| `play-order` | `RV_EVENT_PLAY_ORDER` | shuffle, repeat or the order changed |
| `queue` | `RV_EVENT_QUEUE` | the queue, its order or the place in it changed |
| `volume` | `RV_EVENT_VOLUME` | the volume changed. `value` is the level |
| `hold-switch` | `RV_EVENT_HOLD_SWITCH` | the hold switch moved. `value` is 1 for locked |
| `disk-mode` | `RV_EVENT_DISK_MODE` | disk mode started (`value` 1) or ended (0) |
| `library` | `RV_EVENT_LIBRARY` | the music library was loaded again. Records and lists from before are gone. The load at the start of the iPod sends no event: use [`ready`](modules.md#the-start) |
| `backlight` | `RV_EVENT_BACKLIGHT` | the backlight changed. `value` is its state |
| `wake` | `RV_EVENT_WAKE` | the iPod woke from sleep |
| `clock-set` | `RV_EVENT_CLOCK_SET` | the date, the time or the time zone was set |
| `minute` | `RV_EVENT_MINUTE` | a minute began. `value` is the local minutes after midnight |
| `power` | `RV_EVENT_POWER` | the charger was connected, removed or changed |
| `alarm` | `RV_EVENT_ALARM` | an alarm went off |
| `battery` | `RV_EVENT_BATTERY` | the battery percentage changed, or charging started or ended |
| `radio` | `RV_EVENT_RADIO` | the [radio](radio.md#following-the-radio) or its presets changed |

- An event can come without a change. Compare with the last state where that matters.
- `track-ended` comes before `song`, and `clock-set` before `minute`. Rely on no other order.
- `minute` also comes after a wake, after the clock was set and when the backlight turns on after the dark.
- `battery` starts with the first call of `rv_battery_get`. Call it once when the module loads.
- `radio` starts with the first call of `rv_radio_get` from `ready` on.
- One module of an extension can list `track-ended`.

## In the dark

The screen counts as dark after the backlight was off for 10 seconds. The Backlight setting Always Off does not count as dark.

While the screen is dark, `position` waits. `minute` waits too, unless the manifest lists the capability `background`. Both come once when the backlight turns on. All other events come in the dark as well.

Repeating timers wait in the dark too, unless the manifest lists `background`. See [Timers](ui.md#timers).

## Switching events off

`rv_event_listen(self, events, on)` switches events of the extension off and on again. Use it for a feature the user can turn off. Without a listener the core does no work for an event.

```c
rv_event_listen(self, RV_EVENT_BIT(RV_EVENT_TRACK_ENDED), rv_setting_int_get(self, KEY_ENABLED));
```

Call it from the descriptor's `setting_changed`. The core calls that with `RV_SETTING_KEY_ALL` after the load. In the module's entry it returns `RV_BAD_ARGUMENT`.

It applies to every loaded module of the extension that lists the event. `RV_BAD_ARGUMENT` means that no loaded module lists one of them. `RV_CONFLICT` means that the core cannot watch one of them now, because memory is short or another extension replaced the place. A module that loads later listens to all its events.

## Tracks that ended

After `RV_EVENT_TRACK_ENDED`, read the records until none is left:

```c
struct rv_track_ended track = {.size = sizeof track};
static char text[RV_TRACK_TEXTS_BYTES];
uint32_t lost;
while (rv_event_track_ended(self, &track, text, sizeof text, &lost) == RV_OK)
    log_play(&track, text + track.text[RV_MEDIA_TEXT_TITLE]);
```

A record holds the times, the time listened, the play and skip counts, the place in the queue and the texts of the track. `ending` tells a finished track from a skipped one. A record has no album artist.

The records wait in 4 KB of memory, which the core takes while a module listens to this event. The oldest go when it is full. `lost` counts them.
