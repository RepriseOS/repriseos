# Now Playing controls

The centre button of Now Playing steps through the song position, Genius, the rating and shuffle. An extension can add its own steps, of two kinds:

- A strip of two or three values, as Apple's shuffle control. The wheel moves along the values. Strips come after the rating and before shuffle.
- A page over Now Playing, as Apple's lyrics. Pages come after all other steps.

## Strips

```c
static const rv_text_id repeat_values[] = {RV_TEXT(off), RV_TEXT(one), RV_TEXT(all)};

static const struct rv_control controls[] = {
    {.label = RV_TEXT(repeat), .values = repeat_values, .value_count = 3,
     .icon = RV_BITMAP("repeat"), .value = repeat_value, .set = repeat_set},
};

RV_EXTENSION(RV_CONTROLS(controls));
```

| Field | |
|---|---|
| `label` | the name of the control. An interface shows it. Apple's screen has no place for it |
| `values`, `value_count` | the texts of the values, two or three |
| `icon` | a `kind = "indicator"` asset left of the values, or NULL. See [Status indicators](indicators.md#icon) |
| `value` | the value now, from 0 |
| `set` | the listener chose a value |
| `kinds` | what the control is for. See [Music, podcasts and audiobooks](#music-podcasts-and-audiobooks). 0 shows it for all |
| `available` | 0 leaves the control out. NULL leaves none out |

- Strips can also show for podcasts and audiobooks, where Apple has no shuffle control.
- They follow the extensions' load order, then their order in the list.
- `set` runs with each value the wheel reaches.
- After four seconds without input Now Playing shows the song position again.
- A strip is 203 px wide. Keep the texts short in every language.
- The icon takes the colour of Apple's shuffle icon, also in a theme.
- Call `rv_ui_refresh(self, NULL)` when a value changes from elsewhere. The callbacks must not call it.
- Only the main module declares controls. Videos do not show them.

## Pages

A page is a [canvas](ui.md) of the extension. `.screen` names it.

```c
static const struct rv_control controls[] = {
    {.label = RV_TEXT(track_info), .screen = "info", .available = has_info},
};
```

- A page has only `label`, `screen`, `kinds` and `available`.
- The centre button goes on to the next page. After the last page it returns to the song position.
- Menu returns to the song position from every page.
- Next, Previous and Play control the music, as on Apple's lyrics. The page's `input` may take any of these buttons, the centre button too.
- `.canvas.full_screen` works as on any canvas.
- A page stays open when the song changes. Redraw it on `RV_EVENT_SONG`, or close it with `rv_ui_close`.
- After the listener changes the rating, the centre button returns to the song position. Strips and pages are left out that time.

## Music, podcasts and audiobooks

`.kinds` limits a strip or a page to what is playing:

```c
{.label = RV_TEXT(lyrics), .screen = "lyrics", .kinds = MediaKind_Music},
{.label = RV_TEXT(speed), .values = speeds, .value_count = 3, .value = speed, .set = speed_set,
 .kinds = MediaKind_Podcast | MediaKind_Audiobook},
```

- The kinds are `MediaKind_Music`, `MediaKind_Podcast`, `MediaKind_Audiobook` and `MediaKind_ITunesU` of `osos-2.0.5.h`. Join several with `|`.
- An item without a kind counts as music. An item can have more than one kind. One match is enough.
- A control with `kinds` and `available` shows when both allow it.
- RepriseOS checks both when the centre button gets to the control. A strip or page that is open stays when another item starts.

## Apple's controls

`rv_stock_control_show(self, which, shown)` leaves out Genius, the rating or shuffle.

```c
static void setting_changed(uint16_t key)
{
    rv_stock_control_show(rv_self, RV_STOCK_CONTROL_RATING, rv_setting_int_get(rv_self, SHOW_RATING));
}
```

- Ratings and the shuffle setting stay as they are.
- The choice holds until the iPod restarts. Make the call from `setting_changed`, which also runs at the start.
- When several extensions make the call, the last one counts.

## Interfaces

An [interface](interface.md#controls) that draws Now Playing can show the controls in its own look and change them.
