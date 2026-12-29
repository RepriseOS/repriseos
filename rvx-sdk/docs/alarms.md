# Alarms

The calls on this page read and change Apple's alarms and Sleep Timer, the ones in Extras > Alarms. They run on the UI task and work from the extension's [`ready`](modules.md#the-start) on.

## Alarms

`rv_alarm_count()` counts the alarms in the order of Extras > Alarms. `rv_alarm_get(index, &alarm)` fills a `struct rv_alarm`:

| Field | |
|---|---|
| `time` | the next ring, in local wall-clock seconds since 1 January 1970 |
| `on` | 1 while the alarm is on |
| `repeat` | 0 Once, 1 Daily, 2 Weekdays, 3 Weekends, 4 Weekly, 5 Monthly, 6 Yearly; `RV_ALARM_REPEAT_COUNT` values |
| `label` | Apple's alarm label, 0 (Wake Up) and up; `RV_ALARM_LABEL_COUNT` values |
| `calendar` | 1 for an alarm of a synced calendar event |
| `tone` | the sound, an index of `rv_alarm_tone_name`; -1 for none |
| `playlist` | the playlist's row in Music > Playlists less one; -1 for none |

`rv_alarm_add(self, &alarm, &index)` adds an alarm and writes its index to `index`, which may be NULL. `rv_alarm_set(self, index, &alarm)` changes one, and `rv_alarm_remove(self, index)` deletes one. They work as Apple's alarm screen does. A time that has passed moves to the next ring of the alarm's repeat.

- A field out of range returns `RV_BAD_ARGUMENT`.
- `rv_alarm_add` returns `RV_NO_MEMORY` when the iPod cannot create the alarm.
- Calendar alarms come from the calendars and are read only: a change returns `RV_READ_ONLY`.
- While Apple's alarm screen edits an alarm, a change of an alarm returns `RV_CONFLICT`. A canvas in place of its [date or time picker](interface.md#date-and-time-pickers) can change the alarm `rv_alarm_chosen(&index)` tells.
- A Once alarm with a time that has passed keeps its time before the change. For a new alarm that is an hour from now.
- A playlist past the last one leaves the alarm's playlist as it was.
- `time` is the time the alarm is set to. A snoozed alarm rings again before it.
- Alarms are saved before the iPod sleeps. Changes made on Apple's alarm screen are saved the same way.
- A playlist is held by its row. A sync that reorders the playlists changes which one plays.
- The firmware keeps the names of the repeats and labels in `AlarmFrequencies` and `AlarmLabels` (`osos-2.0.5.h`). The SDK has no call for them.

An index is the alarm's place in the list at the time of the call. Use it within one callback.

- An interface can draw the [ringing alarm](interface.md#the-ringing-alarm).
- A ringing alarm leaves the list until the user dismisses or snoozes it. `rv_alarm_count()` leaves it out.
- A snoozed or repeating alarm returns as the last alarm.
- A Once alarm is deleted after it rings, or when the clock moves past its time.
- To change an alarm later, find it again by its `time`, `repeat` and `label`.
- An alarm an extension adds is an ordinary alarm of Extras > Alarms. It stays when the extension is turned off or removed.

`rv_alarm_tone_count()` and `rv_alarm_tone_name(index, out, capacity)` list Apple's alarm sounds by name. The name is cut at a character boundary to fit `capacity` with its NUL. The call returns the bytes written before the NUL.

## Sleep Timer

| Call | |
|---|---|
| `rv_sleep_timer_count()` | the choices of Apple's Sleep Timer list |
| `rv_sleep_timer_minutes(choice)` | a choice's minutes; choice 0 is Off; -1 for a choice out of range |
| `rv_sleep_timer_get(&choice, &minutes_left)` | the choice set and the minutes left, 0 while Off |
| `rv_sleep_timer_set(self, choice)` | sets a choice and starts its countdown; 0 stops it |

The Sleep Timer starts Off after a restart, as on a stock iPod.
