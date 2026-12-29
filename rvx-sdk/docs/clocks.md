# Clocks and stopwatch

`rv_clocks.h` reads and changes the clocks of Extras > Clocks and the stopwatch of Extras > Stopwatch. It is the core library `clocks`: import a call and the core loads the library with your extension. The calls run on the UI task and work from the extension's [`ready`](modules.md#the-start) on. A call that changes something takes `self` and returns `RV_BAD_CONTEXT` in a draw callback. The others run there.

An extension that uses the calls lists the [capability](manifest.md#capabilities) `clocks`.

## Clocks

| Call | |
|---|---|
| `rv_clock_count(&count)` | how many clocks the user has, at least one |
| `rv_clock_get(index, &zone)` | the city of one |
| `rv_clock_add(self, zone)` | adds a clock at the end |
| `rv_clock_set(self, index, zone)` | changes the city of one |
| `rv_clock_remove(self, index)` | removes one. The only clock stays, and the call returns `RV_CONFLICT` |

`zone` is a row of [`rv_stock_time_zone`](settings.md), which gives the name of the city and its time. It is -1 for a clock whose city that list lacks.

```c
int32_t zone;
struct rv_time_zone city;
if (rv_clock_get(index, &zone) == RV_OK && rv_stock_time_zone(zone, &city) == RV_OK)
    rv_gfx_text(8, 24 * (int)index, RV_FONT_TEXT, color, city.city);
```

The iPod writes a change to its disk before the call returns.

## The stopwatch

| Call | |
|---|---|
| `rv_stopwatch_state(&state)` | `RV_STOPWATCH_STATE_RUNNING`, `_PAUSED`, or `_NONE` without a session to go on with |
| `rv_stopwatch_start(self)` | goes on with a paused session, or starts a new one. `RV_CONFLICT` for a session that reached 24 hours |
| `rv_stopwatch_pause(self)` | pauses it |
| `rv_stopwatch_lap(self)` | ends the lap and starts the next one. `RV_CONFLICT` unless the stopwatch runs |
| `rv_stopwatch_end(self)` | ends the session with its last lap. It stays in the log |

The session that runs or is paused is the one at index 0 of the log. Read its times in `draw` and redraw the canvas from [`.canvas.tick`](ui.md#canvases).

```c
struct rv_stopwatch_session now = {.size = sizeof now};
if (rv_stopwatch_session_get(0, &now) == RV_OK && now.state != RV_STOPWATCH_STATE_NONE)
    draw_time(now.total, now.lap);
```

- The stopwatch pauses when the iPod sleeps and when a computer uses the disk. Set [`.canvas.keep_awake`](ui.md#screen-fields) on the canvas that shows it.
- A session counts up to 24 hours.
- The iPod keeps the last 199 laps of a session.

## The log

| Call | |
|---|---|
| `rv_stopwatch_session_count(&count)` | the number of sessions |
| `rv_stopwatch_session_get(index, &session)` | when one started, its total, its laps and the shortest, longest and average lap |
| `rv_stopwatch_lap_get(index, lap, &milliseconds)` | the length of a lap that ended, the first one at 0 |
| `rv_stopwatch_session_remove(self, index)` | deletes one |
| `rv_stopwatch_clear(self)` | deletes all |

The order of the sessions that ended can change with a restart. Sort them by `start`.

## Screens in place of Apple's

`rv_stock_screen_replace` puts your canvas in place of these screens. See [Replacing Apple's screens](interface.md#replacing-apples-screens).

| Screen | |
|---|---|
| `RV_STOCK_SCREEN_CLOCKS` | the clocks |
| `RV_STOCK_SCREEN_STOPWATCH` | the stopwatch. It opens from Extras, and with Resume and New Timer |
| `RV_STOCK_SCREEN_STOPWATCH_SESSION` | a session of the log. `rv_stopwatch_chosen(&index)` tells which |

- Resume opens your stopwatch paused. Start it in `opened` when it should run at once, as Apple's does.
- New Timer ends the session before your canvas opens. The state is then `RV_STOPWATCH_STATE_NONE`.
- Menu returns to the list with Resume, New Timer and the log. A page canvas draws that list.
