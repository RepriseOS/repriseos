# Alarms

The calls on this page read and change Apple's alarms and Sleep Timer, the ones in Extras > Alarms (API 2.30). They run on the UI task.

## Alarms

`rv_alarm_count()` counts the alarms in the order of Extras > Alarms. `rv_alarm_get(index, &alarm)` fills a `struct rv_alarm`:

| Field | |
|---|---|
| `time` | the next ring, in local wall-clock seconds since 1 January 1970 |
| `on` | 1 while the alarm is on |
| `repeat` | 0 Once, 1 Daily, 2 Weekdays, 3 Weekends, 4 Weekly, 5 Monthly, 6 Yearly |
| `label` | Apple's alarm label, 0 (Wake Up) to 22 |
| `calendar` | 1 for an alarm of a synced calendar event |
| `tone` | the sound, an index of `rv_alarm_tone_name`; -1 for none |
| `playlist` | the playlist's row in Music > Playlists less one; -1 for none |

`rv_alarm_add(&alarm)` adds an alarm and returns its index. `rv_alarm_set(index, &alarm)` changes one, and `rv_alarm_remove(index)` deletes one. They work as Apple's alarm screen does. A time that has passed moves to the next ring of the alarm's repeat.

- A field out of range returns `RV_BAD_ARGUMENT`. `rv_alarm_add` returns it negated.
- Calendar alarms come from the calendars and are read only: a change returns `RV_CONFLICT`.
- While Apple's alarm screen edits an alarm, every change returns `RV_CONFLICT`.
- A Once alarm with a time that has passed keeps its time before the change. For a new alarm that is an hour from now.
- A playlist past the last one leaves the alarm's playlist as it was.
- `time` is the time the alarm is set to. A snoozed alarm rings again before it.
- Alarms are saved before the iPod sleeps. Changes made on Apple's alarm screen are saved the same way.
- A playlist is held by its row. A sync that reorders the playlists changes which one plays.

`rv_alarm_tone_count()` and `rv_alarm_tone_name(index, out, capacity)` list Apple's alarm sounds by name.

## Sleep Timer

| Call | |
|---|---|
| `rv_sleep_timer_count()` | the choices of Apple's Sleep Timer list |
| `rv_sleep_timer_minutes(choice)` | a choice's minutes; choice 0 is Off |
| `rv_sleep_timer_get(&choice, &minutes_left)` | the choice set and the minutes left, 0 while Off |
| `rv_sleep_timer_set(choice)` | sets a choice and starts its countdown; 0 stops it |

The Sleep Timer starts Off after a restart, as on a stock iPod.
