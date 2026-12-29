# Settings

Settings are declared in the descriptor. The core stores them under the extension's id and keeps them across boots.

| Call | |
|---|---|
| `rv_setting_int_get(self, key)` | the stored value, or the declared fallback when none is stored; for a value `.available` hides, see [Labels](#labels) |
| `rv_setting_int_set(self, key, value)` | clamps to the declared range and stores; when the value changed, redraws the rows that show the setting and calls `setting_changed(key)` |
| `rv_setting_read(self, key, out, capacity)` | copies at most `capacity` bytes and returns how many, 0 when absent |
| `rv_setting_write(self, key, type, data, bytes)` | stores up to 255 bytes, for strings and blobs; more returns `RV_BAD_ARGUMENT` |
| `rv_setting_flush(self)` | writes the extensions' unsaved settings and logs and Apple's alarms to disk now; [Apple's settings](#apples-settings) are saved before sleep. Returns `RV_DISK_ERROR` when a setting of the extension is still unwritten. The core tries again at the next save |

`rv_setting_read` and `rv_setting_write` apply no fallback.

The core reads the stored settings when the extension starts. Reading a setting later needs no disk.

## Labels

| Macro | Declares |
|---|---|
| `RV_SETTING_BOOL(key, label, fallback)` | an on/off setting |
| `RV_SETTING_INT(key, label, fallback, minimum, maximum)` | an int setting; an `RV_ROW_SETTING` row shows it as On or Off and flips it between 0 and 1. For a number the user sets use `RV_SETTING_RANGE` |
| `RV_SETTING_RANGE(key, label, fallback, minimum, maximum, step)` | a number from `minimum` to `maximum`; its `RV_ROW_SETTING` row shows the number and opens a slider that moves by `step`, see [Ranges](#ranges) |
| `RV_SETTING_LABELLED(key, label, fallback, labels)` | an int setting with named values and no screen; its `RV_ROW_SETTING` row shows the chosen label and steps to the next one when chosen, after the last back to the first, as Settings > Shuffle does |
| `RV_SETTING_CHOICE` | a labelled setting with a choice screen, which the row opens |
| `RV_SETTING_SLIDER` | a labelled setting with a slider screen, which the row opens |
| `RV_SETTING_MULTI_CHOICE` | a labelled setting with a multi-choice screen, which the row opens |

Keys are unique within the extension. Keys 0, 0xfffd, 0xfffe and 0xffff belong to the core. 0xfffe is the [Logging](logging.md) switch. 0xfffd is the Smooth Motion switch, see [Canvases](ui.md#canvases). A multi-choice value is a bit mask: bit n is label n, at most 32 labels, and the fallback is a mask too.

The setting's own `label` titles the screen the core generates for a choice, slider or multi-choice setting when the main module declares none for the key. Nothing else shows it. An `RV_ROW_SETTING` row shows the row's label. Settings > Main Menu and Music Menu show the menu entry's label. Any other setting can take 0 as its label. Translators then get no string for it.

A pane with `.caption_setting = key`, a menu entry's or a list row's, shows the value's label as its caption. With `.captions` it shows the value's caption (see below). For a range it shows the number. For a bool or any other unlabelled int it shows On or Off.

The generated screen shows the picture of the pane that opened it, the menu entry's or the list row's. A computed `.bitmap_for` gives it none. Declare an `RV_SCREEN_CHOICE`, `RV_SCREEN_SLIDER` or `RV_SCREEN_MULTI_CHOICE` for the key to give it an id, a transition, callbacks, a title, a picture or a caption of its own. A screen the main module declares for the key takes the generated one's place.

`.captions` after a labelled setting's arguments gives each value a line that describes it.

- A pane with `.caption_setting = key` shows the value's caption in place of its label.
- The setting's choice screen shows the highlighted choice's caption in its pane.
- Rows keep the labels.
- A multi-choice shows no captions.
- A 0 entry shows the label.

`.available = fn` after a labelled setting's arguments hides values. `fn(ctx, value)` decides whether value `value` shows, with only `ctx->self` set. The core asks it whenever a row, pane or screen reads the setting.

- A hidden value has no row on the choice or multi-choice screen, and a stepping row skips it.
- A stored value that is hidden stays stored. Rows, panes and `rv_setting_int_get` read it as the fallback, or as the first shown value when the fallback is hidden too.
- A multi-choice keeps its bits as they are.
- A slider shows every value.

`.label_text = fn` and `.caption_text = fn` after a labelled setting's arguments replace a value's label or caption at run time. `fn(ctx, value)` returns the text of value `value`, or NULL for the declared one, with only `ctx->self` set. The core asks it whenever a row, pane or screen shows the value. Rows and a slider ask for the label. A pane with `.caption_setting` and a choice screen's pane ask for the caption.

```c
static const rv_text_id order_labels[] = {RV_TEXT(name), RV_TEXT(year)};
static const rv_text_id order_captions[] = {RV_TEXT(albums_a_to_z), RV_TEXT(oldest_albums_first)};
static const struct rv_setting settings[] = {
    RV_SETTING_CHOICE(KEY_ORDER, RV_TEXT(order), 0, order_labels, .captions = order_captions),
};
```

### Ranges

```c
static const char *decibels(const struct rv_context *ctx, int32_t value)
{
    static char text[16];
    rv_format(text, sizeof text, "%d dB", (int)value);
    return text;
}

static const struct rv_setting settings[] = {
    RV_SETTING_RANGE(KEY_VOLUME, RV_TEXT(volume), 50, 0, 100, 5),
    RV_SETTING_RANGE(KEY_GAIN, RV_TEXT(gain), 0, -12, 12, 1, .label_text = decibels),
};
```

- Rows, panes and the slider show the number.
- `.label_text` returns a text to show for a number. NULL keeps the number.
- `step` is 1 to 65535. A range has less than 4194303 steps. The last step is shorter when `maximum` is no multiple of it.
- `minimum` and `maximum` can be negative.
- A stored value outside the ends reads as the nearer end.
- `rv_setting_int_set` and the fallback take values between two steps too. The slider goes from there to the next step.

## `setting_changed`

The descriptor's `setting_changed(key)` runs after the user changes a setting. It also runs after the extension's own `rv_setting_int_set` or `rv_setting_write` changes one. It runs with `RV_SETTING_KEY_ALL` once the main module has loaded and after Reset All Settings. Build anything derived from settings, such as DSP coefficients, there.

A setting read in the main module's entry gets no fallback, because the declarations are unknown at that point.

## Visibility

| To hide | Use |
|---|---|
| a row of the extension's list screen | the screen's `.list.available` |
| an entry in Apple's menus, or a hosted row, by the user's choice | `.shown_by`, a bool setting; the row shows while it is on. Settings > Main Menu and Music Menu list it |
| an entry in Apple's menus, a hosted row or a context menu row, by your code | its `.available`, see [Rows that come and go](menus.md#rows-that-come-and-go) |
| a value of a labelled setting | the setting's `.available` |
| a dynamic list row | the `count` and `row` callbacks |

## Apple's settings

`rv_stock_setting_get(setting, &value)` reads one of Apple's own settings and `rv_stock_setting_set(self, setting, value)` changes it. A set works as the Settings screen does: the iPod applies the value at once and Settings shows it. Apple's preferences are saved before the iPod sleeps. `rv_setting_flush(self)` leaves them unwritten. The calls work from the extension's [`ready`](modules.md#the-start) on. Before that they return `RV_NOT_READY`, as do the menu item, time zone and date set calls below.

| Setting | Values |
|---|---|
| `RV_STOCK_SETTING_SHUFFLE` | 0 Off, 1 Songs, 2 Albums |
| `RV_STOCK_SETTING_REPEAT` | 0 Off, 1 One, 2 All |
| `RV_STOCK_SETTING_SOUND_CHECK` | 0 Off, 1 On |
| `RV_STOCK_SETTING_EQ` | the row of Settings > EQ, 0 (Off) and up; `RV_STOCK_EQ_COUNT` rows |
| `RV_STOCK_SETTING_VOLUME_LIMIT` | a volume level up to `RV_STOCK_SETTING_VOLUME_CEILING`, which means Off |
| `RV_STOCK_SETTING_VOLUME_CEILING` | the loudest volume level, read only |
| `RV_STOCK_SETTING_EU_VOLUME_LIMIT` | 0 Off, 1 On. Only an iPod sold in the EU has it. On others a get and a set return `RV_NOT_FOUND` |
| `RV_STOCK_SETTING_BACKLIGHT` | seconds: 0 Always Off, 2, 5, 10, 15 (read only), 20 or 30; -1 Always On |
| `RV_STOCK_SETTING_BRIGHTNESS` | 0 to 100 |
| `RV_STOCK_SETTING_CLICKER` | where the click sounds: 0 Off, 1 speaker, 2 headphones, 3 both |
| `RV_STOCK_SETTING_CLOCK_24H` | 0 12-hour, 1 24-hour |
| `RV_STOCK_SETTING_TIME_IN_TITLE` | 0 Off, 1 On |
| `RV_STOCK_SETTING_DAYLIGHT_SAVING` | 0 Off, 1 On |
| `RV_STOCK_SETTING_SORT_BY` | how Contacts sorts: 0 First Name, 1 Last Name |
| `RV_STOCK_SETTING_LANGUAGE` | the row of Settings > Language; `RV_STOCK_LANGUAGE_COUNT` rows |
| `RV_STOCK_SETTING_AUDIOBOOK_SPEED` | -1 Slower, 0 Normal, 1 Faster |
| `RV_STOCK_SETTING_RADIO_REGION` | 0 Americas, 1 Asia, 2 Australia, 3 Europe, 4 Japan; `RV_STOCK_RADIO_REGION_COUNT` rows |
| `RV_STOCK_SETTING_TIME_ZONE` | the row of Settings > Date & Time > Time Zone; `RV_STOCK_TIME_ZONE_COUNT` rows |

- A value outside the list returns `RV_BAD_ARGUMENT`, as does a set of `RV_STOCK_SETTING_VOLUME_CEILING`.
- A get returns `RV_NOT_FOUND` when Apple holds a value outside the list.
- Apple raises a Volume Limit below a tenth of the ceiling to that tenth. On an EU iPod the ceiling follows the EU volume limit, so a stored limit can read above or at a new ceiling.
- Apple's Settings ask before they turn the EU volume limit on. `rv_stock_setting_set` does not ask.
- While the combination lock is set, a Volume Limit change returns `RV_READ_ONLY`.
- Settings > Backlight has no 15 s row. A get can return 15. A set of 15 returns `RV_BAD_ARGUMENT`.
- Turning daylight saving on or off moves the clock by an hour. The clock chip keeps the choice, outside the preferences file.
- For Clicker 1 and 2, Settings > Clicker shows Apple's labels, which name the other route: 1 shows Headphones, 2 shows Speaker.
- A language change reloads Apple's screens. Text an extension keeps from before stays in the old language; `rv_text` gives the new one.
- The audiobook speed applies to audiobooks, at once to one that is playing.
- Settings shows Radio Regions only while Apple detects a radio tuner, such as a radio remote. The region is kept without one.
- Changing the time zone moves the clock to the new zone's time. Daylight saving follows the zone's rules, and `RV_STOCK_SETTING_DAYLIGHT_SAVING` can change it afterwards.
- `RV_STOCK_SETTING_TIME_ZONE` reads `RV_NOT_FOUND` while no zone is chosen.
- The `_COUNT` constants give the rows of each list. The SDK has no call for the rows' names. The firmware gives them through `Settings_LanguageTable`, `SettingsModel_GetEQPresetName` and `RadioRegions` (`osos-2.0.5.h`).

### Main Menu and Music Menu items

`rv_stock_menu_item_get(item, &shown)` reads whether an item of Apple's Main Menu or Music Menu shows, and `rv_stock_menu_item_set(self, item, shown)` shows (1) or hides (0) it. `item` is an `RV_MAIN_` or `RV_MUSIC_` id of `rv_menus.h`. A set works as a row of Settings > Main Menu or Music Menu: the menu changes at once and the row's checkmark follows.

- Another id, or a value other than 0 and 1, returns `RV_BAD_ARGUMENT`.
- `RV_MAIN_RENTALS` returns `RV_UNSUPPORTED`: Apple keeps no saved setting for it. Search returns the same on iPods that keep none for Search.
- `RV_MAIN_PLAYLISTS` and `RV_MAIN_VIDEO_PLAYLISTS` share one saved setting. Changing one changes both.
- `RV_MAIN_RADIO` and `RV_MUSIC_RADIO` change together, as in Settings. The Radio items show only while Apple detects a radio tuner.
- Rows an extension adds to these menus use `.shown_by`.

### Date and time

`rv_stock_date_time_get(&now)` reads the iPod's local date and time into a `struct rv_date_time`, and `rv_stock_date_time_set(self, &now)` sets it. A set works as Settings > Date & Time does.

| Field | Values |
|---|---|
| `year` | 2000 to 2099 |
| `month` | 1 to 12 |
| `day` | 1 to the last day of the month |
| `hour`, `minute`, `second` | 0 to 23, 0 to 59, 0 to 59 |
| `weekday` | 0 Sunday to 6 Saturday; a set ignores it |

- NULL, or a date that does not exist such as February 30, returns `RV_BAD_ARGUMENT`.
- The iPod reschedules its alarms for the new time, as after Settings.
- When the new date lies across the zone's daylight-saving change, the iPod moves the clock by an hour, as after Settings.

`rv_stock_time_zone(row, &zone)` describes a row of Settings > Date & Time > Time Zone, below `RV_STOCK_TIME_ZONE_COUNT`. Apple orders the rows by their place on the map, the same in every language.

| Field | Values |
|---|---|
| `city` | the row's city as Settings shows it, cut at 47 bytes; empty when Apple has no text for it |
| `minutes` | standard time east of UTC |
| `daylight_saving` | 1 while the zone keeps daylight saving now |
| `region` | 1 Africa, 2 Asia, 3 Australia, 4 Atlantic, 5 Europe, 6 North America, 7 Pacific, 8 South America |

- NULL, or a row of `RV_STOCK_TIME_ZONE_COUNT` and up, returns `RV_BAD_ARGUMENT`.
- While Settings > Time Zone is closed, each time zone call builds Apple's zone list on the heap and frees it before it returns. When the heap cannot hold it, the call returns `RV_NO_MEMORY`.
