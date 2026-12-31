# Radio

`rv_radio.h` controls the FM radio of Apple's Radio Remote. It is the core library `radio`. The manifest needs the capability `player`.

| Call | |
|---|---|
| `rv_radio_get(&radio)` | the state, the frequency, the region's range, the name of the preset and the radio text |
| `rv_radio_play(self)` | plays, also after a pause. Music stops |
| `rv_radio_pause(self)` | turns the radio off until `rv_radio_play` |
| `rv_radio_stop(self)` | the same. The Play button of Apple's screens then starts music |
| `rv_radio_tune(self, khz)` | sets the frequency |
| `rv_radio_seek(self, direction)` | goes to the next station. 1 is up, -1 is down |
| `rv_radio_scan(self, direction)` | plays each station for about 3 seconds. 0 stops |
| `rv_radio_preset_get(index, &preset)` | one preset of the region |
| `rv_radio_preset_set(self, khz, on)` | adds or removes a preset |
| `rv_radio_preset_step(self, direction)` | goes to the next or previous preset |

- `rv_player_volume_set` of [`rv_player.h`](player.md) sets the volume.
- `RV_STOCK_SETTING_RADIO_REGION` of the [settings](settings.md) is the region. Each region has its own presets.
- Every call but `rv_radio_preset_get` returns `RV_NOT_FOUND` while no radio is connected.
- Music, a video and a Voice Memos recording stop the radio.

## Following the radio

List [`radio`](events.md) in the manifest and call `rv_radio_get` once from `ready` on. `RV_EVENT_RADIO` then comes when something of `struct rv_radio` or the presets changes, and when the radio is connected or unplugged.

```c
struct rv_radio radio = {.size = sizeof radio};
if (rv_radio_get(&radio) == RV_OK && radio.state == RV_RADIO_STATE_PLAYING)
    show(radio.khz, radio.name, radio.text);
```

Copy `name` and `text` before a call that changes the radio. The name of a station comes with its preset. Other stations have none.

## A radio screen

An interface puts its own screen in place of Apple's:

```c
static const struct rv_binding looks[] = {RV_BIND(RV_PLACE_RADIO, "radio")};
```

- Your canvas gets the buttons. Decide what each of them does.
- Call `rv_radio_play` in `opened`. Apple's screen starts the radio as it opens.
- The radio plays on when the screen closes. Stop a scan in `closed`.
- The core closes the screen when the radio is unplugged.
- Next and Previous come as `RV_INPUT_KIND_PRESS`, then `RV_INPUT_KIND_LONG_PRESS` when held.
- Read the presets from index 0 for the marks on a dial or a list of stations.

```c
struct rv_radio_preset preset = {.size = sizeof preset};
for (uint32_t i = 0; rv_radio_preset_get(i, &preset) == RV_OK; i++)
    mark(preset.khz);
```
