# Settings

Settings are declared in the descriptor. The core stores them under the extension's id and keeps them across boots.

| Call | |
|---|---|
| `rv_setting_get_int(self, key)` | the stored value, or the declared fallback when none is stored; for a value `.available` hides, see [Labels](#labels) |
| `rv_setting_set_int(self, key, value)` | clamps to the declared range and stores; when the value changed, redraws the rows that show the setting and calls `setting_changed(key)` |
| `rv_setting_read(self, key, out, capacity)` | copies at most `capacity` bytes and returns how many, 0 when absent |
| `rv_setting_write(self, key, type, data, bytes)` | stores up to 255 bytes, for strings and blobs; more returns `RV_BAD_ARGUMENT` |
| `rv_setting_flush()` | writes unsaved settings to disk now |

`rv_setting_read` and `rv_setting_write` apply no fallback.

## Labels

| Macro | Declares |
|---|---|
| `RV_SETTING_BOOL(key, label, fallback)` | an on/off setting |
| `RV_SETTING_INT(key, label, fallback, minimum, maximum)` | an int setting |
| `RV_SETTING_LABELLED(key, label, fallback, labels)` | an int setting with named values and no screen; its `RV_ROW_SETTING` row shows the chosen label and steps to the next one when chosen, after the last back to the first, as Settings > Shuffle does |
| `RV_SETTING_CHOICE` | a labelled setting with a choice screen, which the row opens |
| `RV_SETTING_SLIDER` | a labelled setting with a slider screen, which the row opens |
| `RV_SETTING_MULTI` | a labelled setting with a multi-choice screen, which the row opens |
| `RV_SETTING_LABELLED_SCREEN(key, label, fallback, labels, screen, maximum)` | a labelled setting with screen kind `screen` (0 for none) and its own maximum |

Keys are unique within the extension. Keys 0, 0xfffe and 0xffff belong to the core. 0xfffe is the [Logging](logging.md) switch. A multi-choice value is a bit mask: bit n is label n, at most 32 labels, and the fallback is a mask too.

The setting's own `label` titles the screen the core generates for a choice, slider or multi-choice setting when the main module declares none for the key. Nothing else shows it. An `RV_ROW_SETTING` row shows the row's label. Settings > Main Menu and Music Menu show the menu entry's label. Any other setting can take 0 as its label. Translators then get no string for it.

A pane with `.caption_setting = key`, a menu entry's or a list row's, shows the value's label as its caption. With `.captions` it shows the value's caption (see below). For a bool or an unlabelled int it shows On or Off.

The generated screen shows the picture of the pane that opened it, the menu entry's or the list row's. A computed `.bitmap_for` gives it none. Declare an `RV_SCREEN_CHOICE`, `RV_SCREEN_SLIDER` or `RV_SCREEN_MULTI_CHOICE` for the key to give it an id, a transition, callbacks, a title, a picture or a caption of its own. A screen the main module declares for the key takes the generated one's place.

`.captions` after a labelled setting's arguments gives each value a line that describes it.

- A pane with `.caption_setting = key` shows the value's caption in place of its label.
- The setting's choice screen shows the highlighted choice's caption in its pane.
- Rows keep the labels.
- A multi-choice shows no captions.
- A 0 entry shows the label.

`.available = fn` after a labelled setting's arguments hides values. `fn(ctx, value)` decides whether value `value` shows, with only `ctx->self` set. The core asks it whenever a row, pane or screen reads the setting.

- A hidden value has no row on the choice or multi-choice screen, and a stepping row skips it.
- A stored value that is hidden stays stored. Rows, panes and `rv_setting_get_int` read it as the fallback, or as the first shown value when the fallback is hidden too.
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

## `setting_changed`

The descriptor's `setting_changed(key)` runs after the user changes a setting. It also runs after the extension's own `rv_setting_set_int` or `rv_setting_write` changes one. It runs with `RV_SETTING_KEY_ALL` once the main module has loaded and after Reset All Settings. Build anything derived from settings, such as DSP coefficients, there.

A setting read in the main module's entry gets no fallback, because the declarations are unknown at that point.

## Visibility

| To hide | Use |
|---|---|
| a row of the extension's list screen | the screen's `.list.available` |
| an entry in Apple's menus, or a hosted row | `.shown_by`, a bool setting the user or the extension sets; the row shows while it is on |
| a context menu row | its `.available` |
| a value of a labelled setting | the setting's `.available` |
| a dynamic list row | the `count` and `row` callbacks |

## Apple's settings

`rv_stock_setting_get(setting, &value)` reads one of Apple's own settings and `rv_stock_setting_set(setting, value)` changes it (API 2.28). A set works as the Settings screen does: the iPod applies the value at once and Settings shows it. Apple's preferences are saved before the iPod sleeps.

| Setting | Values |
|---|---|
| `RV_STOCK_SETTING_SHUFFLE` | 0 Off, 1 Songs, 2 Albums |
| `RV_STOCK_SETTING_REPEAT` | 0 Off, 1 One, 2 All |
| `RV_STOCK_SETTING_SOUND_CHECK` | 0 Off, 1 On |
| `RV_STOCK_SETTING_EQ` | the row of Settings > EQ, 0 (Off) to 22 |
| `RV_STOCK_SETTING_VOLUME_LIMIT` | a volume level up to `RV_STOCK_SETTING_VOLUME_CEILING`, which means Off |
| `RV_STOCK_SETTING_VOLUME_CEILING` | the loudest volume level, read only |
| `RV_STOCK_SETTING_BACKLIGHT` | seconds: 0 Always Off, 2, 5, 10, 15, 20 or 30; -1 Always On |
| `RV_STOCK_SETTING_BRIGHTNESS` | 0 to 100 |
| `RV_STOCK_SETTING_CLICKER` | where the click sounds: 0 Off, 1 speaker, 2 headphones, 3 both |
| `RV_STOCK_SETTING_CLOCK_24H` | 0 12-hour, 1 24-hour |
| `RV_STOCK_SETTING_TIME_IN_TITLE` | 0 Off, 1 On |
| `RV_STOCK_SETTING_DAYLIGHT_SAVING` | 0 Off, 1 On |
| `RV_STOCK_SETTING_SORT_BY` | how Contacts sorts: 0 First Name, 1 Last Name |
| `RV_STOCK_SETTING_LANGUAGE` | the row of Settings > Language, 0 to 20 |

- A value outside the list returns `RV_BAD_ARGUMENT`, as does a set of `RV_STOCK_SETTING_VOLUME_CEILING`.
- A get returns `RV_NOT_FOUND` when Apple holds a value outside the list.
- Apple raises a Volume Limit below a tenth of the ceiling to that tenth. On an EU iPod the ceiling follows the EU volume limit, so a stored limit can read above or at a new ceiling.
- While the combination lock is set, a Volume Limit change returns `RV_CONFLICT`.
- Settings > Backlight has no 15 s row. Apple keeps and times 15 s all the same.
- Turning daylight saving on or off moves the clock by an hour. The clock chip keeps the choice, outside the preferences file.
- For Clicker 1 and 2, Settings > Clicker shows Apple's labels, which name the other route: 1 shows Headphones, 2 shows Speaker.
- A language change reloads Apple's screens. Text an extension keeps from before stays in the old language; `rv_text` gives the new one.
