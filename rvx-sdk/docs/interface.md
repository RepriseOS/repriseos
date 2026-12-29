# Interfaces

An interface draws the screens of all other extensions and of RepriseOS. Lists, choices, sliders, text pages, dialogs, progress and status screens then have its look. [`examples/interface`](../examples/interface/main.c) is a complete one, with a Main menu of its own.

```c
#include "rv_interface.h"

static const struct rv_screen screens[] = {
    RV_SCREEN_CANVAS("page", RV_TEXT(title), draw, input, .canvas.full_screen = 1,
                     .opened = opened, .released = released),
};

rv_interface_set(self, "page", RV_PAGES_ALL); /* NULL gives the screens up */
```

The canvas is drawn once per open page. Its callbacks get the page in `ctx->arg`:

```c
static void draw(const struct rv_context *ctx, int width, int height)
{
    struct rv_page *page = ctx->arg;
    rv_gfx_text(8, 4, RV_FONT_TITLE, text, rv_page_text(page, RV_PAGE_TEXT_TITLE));
    for (uint32_t i = 0; i < page->count; i++) {
        struct rv_page_row row = {.size = sizeof row};
        if (rv_page_row(page, i, &row) == RV_OK)
            draw_row(i, row.label, row.value, i == page->selected);
    }
}
```

| Call | |
|---|---|
| `rv_interface_set` | starts or stops drawing the kinds of screen named in `kinds` |
| `rv_page_row` | a row, paragraph, button or slider position |
| `rv_page_text` | the title, caption, message, detail or the text of an empty list |
| `rv_page_bitmap` | the icon of a status page, the photo of a contact, or the picture of the highlighted row |

One extension at a time is the interface. A second one gets `RV_ALREADY_BOUND`.

## Pages

| Kind | `count` | `selected` | `value`, `maximum` |
|---|---|---|---|
| List, dynamic list | rows | the highlighted row | |
| Choice, multi-choice | rows; `checked` marks the chosen ones | the highlighted row | |
| Slider | positions | the position | the position and the last one |
| Text | paragraphs | | |
| Dialog | buttons | the highlighted button | |
| Progress, status | 0 | | the bar; `maximum` 0 shows the detail |

- `menu` is 1 while the screen's long-press menu or the links of a note are open. Draw the rows as a list then, whatever the kind.
- A text page scrolls by `scroll` pixels. Set `scroll_max` in the draw callback to the text's height below the screen.
- Measure only the paragraphs on the screen. Legal has 67 long ones. The example guesses the height of the others from their length.
- The core redraws a progress page every 250 ms, for a spinner.
- Keep what a page needs between two draws in `page->data`. Allocate it in `opened`, free it in `released`. `data` is still NULL in a draw before `opened`, and in the `released` of a page that closed in its own `opened`.
- Texts are valid until the next `rv_page_` call. Draw one before you ask for the next.
- The picture of `rv_page_bitmap` is valid until the callback returns. Ask again in every draw.
- `value` and `maximum` of a bar are scaled down together above `RV_PAGE_BAR_MAX`.

## Input

The interface's `input` sees every event first and returns 1 for the ones it used. For the others the core does what the stock screen does.

| Event | The core |
|---|---|
| Wheel | moves the highlight, the slider or the text, with the click sound |
| Select | acts when the button is released; closes a slider |
| Held Select | opens the long-press menu on the same page |
| Menu | closes the menu or the page; on a progress page it asks the page's `cancel` |
| Held Menu | goes to the Main menu; on a progress page nothing. It reaches `input` with `menu_long_press` |

A status screen's own `input` runs before the interface's.

`wheel_motion`, `menu_long_press`, `fixed_top`, `fixed_bottom`, `.transition_over` and the transitions `RV_TRANSITION_INSTANT`, `RV_TRANSITION_COVER` and `RV_TRANSITION_RISE` of your page canvas apply to the pages it draws. `.transition_over` gets the page as `ctx->arg`. The page has no rows yet. With the `fixed_top` of your own screens your bar stays still when a page opens. A status screen's own `input` does not get the events these add. A progress page keeps a held Menu.

`rv_ui_tick_set` changes the tick of the page in front. The next page starts with the `tick_ms` of your page canvas.

## Which screens stay stock

- Canvases.
- Apple's screens, except the [lists, questions, ringing alarm and pages of text](#apples-lists-questions-and-pages-of-text) with `RV_PAGES_STOCK`.
- Every screen opened while the music library loads.
- A page for which there is no memory.
- The screens that were open before `rv_interface_set`.

## Apple's lists, questions and pages of text

With `RV_PAGES_STOCK` your page canvas also draws the plain lists, the questions, the [ringing alarm](#the-ringing-alarm) and the pages of text of Apple. Examples are EQ, Date & Time, Contacts, Alarms, Reset Settings, About and Legal.

```c
rv_interface_set(self, "page", RV_PAGES_ALL | RV_PAGES_STOCK);
```

- A list is a page of kind `RV_SCREEN_KIND_DYNAMIC_LIST` with `screen` `"list"`. A question is one of kind `RV_SCREEN_KIND_DIALOG` with `screen` `"question"`. `extension` is `"apple"` for both.
- `RV_PAGES_STOCK` needs the bits of these two kinds. Without the bit of `RV_SCREEN_KIND_TEXT` the pages of text stay Apple's.
- `selected` starts on the current choice, as on Apple's screen.
- Select does what it does on Apple's screen. The page follows when Apple's screen changes to another list or question.
- `input` sees the buttons first. Those it leaves do what they do on Apple's screen: Next and Previous change the day in a calendar's list of events, Play plays an alarm tone.
- `RV_PAGE_TEXT_EMPTY` gives Apple's text for a list without rows, such as "No events for this day". `RV_PAGE_TEXT_DETAIL` is its second line.
- Play on a headset or a dock remote controls the music.

These stay Apple's screens:

- lists of songs, albums, podcasts, videos and other media. [`rv_stock_screen_replace`](#replacing-apples-screens) replaces most of them. Rentals stays Apple's
- the cities of Clocks, Search and the menu of a held Select
- the radio and a Voice Memos recording. [`rv_interface_radio_set`](#the-radio) and [`rv_interface_recording_set`](#a-recording) draw them
- the language list of the first start
- the lock screens and the combination of the volume limit. [`rv_interface_lock_set`](#the-lock-screens) draws them
- sliders, the month of a calendar and clocks
- the pictures notes link to

### The ringing alarm

A ringing alarm is a page of kind `RV_SCREEN_KIND_DIALOG` with `screen` `"alarm"` and `extension` `"apple"`. It shows alarms of Extras > Alarms and of calendar events.

| | |
|---|---|
| `RV_PAGE_TEXT_MESSAGE` | the alarm's label, or the title of the event |
| `RV_PAGE_TEXT_DETAIL` | the time |
| rows | the buttons, Dismiss and Snooze |

- Apple's code runs the alarm. It plays the sound, stops it, snoozes and sets the next alarm.
- The first button is highlighted. The wheel moves the highlight.
- Select and Menu do what the highlighted button says. They do not reach your `input`.
- Read the texts and both buttons in every draw. The texts change when another alarm rings.
- The page shows the newest alarm. The answer is for that one.
- With more alarms ringing the page closes after an answer. It opens again for the next one after a few seconds.
- A page that closes without an answer opens again after a few seconds, until the user answers.

Apple's own alarm shows in these cases:

- The interface is on [trial](#trial-start).
- `kinds` lacks `RV_PAGES_STOCK`, `RV_SCREEN_KIND_DYNAMIC_LIST` or `RV_SCREEN_KIND_DIALOG`.
- A game, a video or a lock screen is in front, or the iPod is locked.
- The memory for the page is missing.
- Your draw did not read both buttons within about two seconds. Your page then closes, and Apple's alarm opens after a few seconds. Later alarms are Apple's until the iPod restarts.

### The lock screens

`rv_interface_lock_set` draws Apple's lock screens with a canvas of yours. Call it after `rv_interface_set`, from `ready` on.

```c
static void lock_draw(const struct rv_context *ctx, int width, int height)
{
    const struct rv_lock_screen *lock = ctx->arg;
    /* lock->step, lock->digits and lock->selected */
}

static const struct rv_screen screens[] = {
    RV_SCREEN_CANVAS("lock", RV_TEXT(lock), lock_draw, 0, .canvas.full_screen = 1),
};

rv_interface_lock_set(self, "lock", RV_LOCKS_ALL);
```

| `kind` | Screen |
|---|---|
| `RV_LOCK_KIND_IPOD` | the locked iPod |
| `RV_LOCK_KIND_CODE` | Extras > Screen Lock, which sets a combination |
| `RV_LOCK_KIND_QUESTION` | Extras > Screen Lock with a combination: Lock or Reset |
| `RV_LOCK_KIND_VOLUME` | the combination of the volume limit |

| `step` | Shows |
|---|---|
| `RV_LOCK_STEP_LOCKED` | the padlock. Select goes on to the digits |
| `RV_LOCK_STEP_ENTER` | the digits of the combination |
| `RV_LOCK_STEP_NEW`, `RV_LOCK_STEP_CONFIRM` | the digits of a new combination, then the same again |
| `RV_LOCK_STEP_WRONG` | the combination was wrong, for about a second |
| `RV_LOCK_STEP_CHOOSE` | the question. `selected` is 0 for Lock and 1 for Reset |

- Apple's code takes every button, checks the combination and unlocks the iPod.
- Only `draw` of the canvas runs. It gets the whole screen. It draws its own clock and battery.
- The canvas draws again when the struct changes. Call `rv_ui_invalidate` from your events for the clock, the battery and the hold switch.
- `rv_cover_get` loads no cover.
- The first call reaches the lock screens that open after it. Call it from `ready`, so that an iPod that starts locked shows yours.
- A drawn lock screen opens and closes without a move, and so does a screen above it.
- Apple's lock screen shows while the interface is on [trial](#trial-start). It also shows after a crash of the interface.

### The radio

`rv_interface_radio_set` draws the screen of Apple's Radio Remote with a canvas of yours. Call it after `rv_interface_set`, from `ready` on.

```c
static void radio_draw(const struct rv_context *ctx, int width, int height)
{
    const struct rv_radio_screen *radio = ctx->arg;
    /* radio->khz, radio->title and radio->text */
}

rv_interface_radio_set(self, "radio");
```

| `view` | Shows | Buttons |
|---|---|---|
| `RV_RADIO_VIEW_STATION` | the station | The wheel opens the volume, Select the dial |
| `RV_RADIO_VIEW_TUNING` | the dial | The wheel tunes. A held Select adds or removes a preset |
| `RV_RADIO_VIEW_VOLUME` | the volume | The wheel changes it |

- Next and Previous go to the next preset. Held, they scan, and `scanning` tells the direction.
- Play pauses the radio.
- The dial closes after about 4 seconds, the volume after about 3.
- The screen closes when the radio is unplugged.
- `text` has up to 64 characters. Break it into lines or let it scroll.
- `rv_radio_preset_get` gives the presets of the region for the marks on a dial.

```c
struct rv_radio_preset preset = {.size = sizeof preset};
for (uint32_t i = 0; rv_radio_preset_get(i, &preset) == RV_OK; i++)
    mark(preset.khz);
```

### A recording

`rv_interface_recording_set` draws the two screens of a Voice Memos recording with a canvas of yours.

```c
rv_interface_recording_set(self, "recording", RV_RECORDINGS_ALL);
```

| `step` | Shows | Buttons |
|---|---|---|
| `RV_RECORDING_STEP_RECORDING` | the recording | Menu pauses it. A held Menu saves it and opens the Main menu |
| `RV_RECORDING_STEP_PAUSED` | the menu of a paused recording | `rows` has the texts and `selected` the highlighted one |

- `seconds` changes once a second while the display is lit.
- `paused` is 1 while nothing is recorded. This can also happen in the first step, when the disk is full. Show it.
- The recording continues after Resume with a delay of about 2 seconds.
- The list of Voice Memos and its questions are [pages](#apples-lists-questions-and-pages-of-text).
- A crash in this canvas ends the recording. Test it on a recording you do not need. The [trial](#trial-start) of an interface can end before its first recording.

These rules hold for the canvases of the radio and of a recording:

- Apple's code takes every button. Only `draw` of the canvas runs.
- The canvas gets the whole screen. It draws its own clock and battery.
- It draws again when the struct changes. Call `rv_ui_invalidate` for the clock and the battery.
- The screens open and close without a move.
- Apple's screen shows while the interface is on [trial](#trial-start).

### Pages of text

A page of text has the kind `RV_SCREEN_KIND_TEXT` and one of these ids in `screen`:

| `screen` | |
|---|---|
| `"about"` | About, also with an accessory |
| `"legal"` | Legal |
| `"help"` | how to use To Dos, On-The-Go, Notes and Genius, and why Genius is not available |
| `"note"` | a note of Extras > Notes |
| `"empty"` | No Music, No Videos and the like |
| `"contact"` | a contact |
| `"event"` | an event of a calendar |
| `"todo"` | a To Do |

- `label` is a paragraph, or the name of a value. `value` is then that value. It can have several lines.
- `heading` is 1 for a heading.
- `section` is 1 for the first paragraph of a group. Leave a gap above it. The first paragraph of the page has 0.
- About has all its groups: the used and free space, the size of each kind of data, the number of items, and the serial number, model and version.
- To show About as cards, draw the rows of one group at a time. Next, Previous and Select do nothing on About, so your `input` can turn the cards. Set `scroll` to 0 for a new card.

Next and Previous show the next or previous contact, event or To Do on the same page. The page then has new rows and `scroll` is 0. Measure the text again when `scroll` is 0. On the first and the last contact the page stays as it is.

A contact shows its name, its job title and the fields Apple shows. `rv_page_bitmap` gives its photo, NULL without one. The page has no field for the company. [`rv_contact_field`](contacts.md) with `RV_CONTACT_COMPANY` gives it.

A note has its paragraphs as rows. A blank line ends a paragraph. A paragraph can have several lines.

- `opens` is 1 for a paragraph with a link.
- Select opens a menu with the links of the note. `menu` is 1 while it is open. The last row is Cancel. Select does nothing on a note without links.
- A chosen link opens its note, folder, song, playlist or picture.
- A link can lead to a place in a note. `selected` is then the paragraph with that place and `scroll` is -1. Set `scroll` in the draw callback to the pixels that bring the paragraph to the top.
- The iPod reads the first 4 KB of a note.
- A note opens on Apple's screen when there is no memory for its text.

`rv_disk_usage_get` gives the same sizes as numbers, for a bar. Call it in `opened`: the first call can read the disk.

```c
struct rv_disk_usage usage = {.size = sizeof usage};
if (rv_disk_usage_get(&usage) == RV_OK)
    keep_usage(&usage);
```

## Apple's screens

`rv_stock_screen_open(self, item)` does what choosing one of Apple's rows does. The screen opens over the page and Menu returns to it.

```c
#include "rv_menus.h"

rv_stock_screen_open(self, RV_MAIN_PHOTOS);
rv_stock_screen_open(self, RV_SETTINGS_EQ);
rv_stock_screen_open(self, RV_SETTINGS_SHUFFLE); /* steps the setting */
```

- `RV_MAIN_` names every row the Main menu can show, also those the user turned off. The rows of Music are `RV_MAIN_ALBUMS`, `RV_MAIN_ARTISTS` and so on.
- `RV_SETTINGS_` names the rows of Settings.
- `RV_MUSIC_`, `RV_EXTRAS_` and `RV_VIDEOS_` name the rows of those menus. `RV_PHOTOS_SETTINGS` opens the settings of Photos.
- `RV_MAIN_SETTINGS` opens Apple's Settings menu.
- `RV_MAIN_NOW_PLAYING` opens Now Playing. The call returns `RV_NOT_FOUND` while nothing plays.
- Cover Flow, Artists, Albums, Songs, Genres, Composers, Compilations, Audiobooks, Podcasts, Movies, TV Shows, Rentals, Music Videos, Video Playlists and iTunes U return `RV_NOT_FOUND` when the library has none.
- Apple's rows in a list (`RV_ROW_STOCK`) come with Apple's title and value. Select does this for them.

## Apple's menus on a canvas

`rv_menu_row` lists the rows of the Main menu, Music, Extras, Settings, Videos or Photos. The rows of Apple, RepriseOS and extensions come in the order of Apple's menu. Hidden rows are left out.

```c
struct rv_menu_row row = {.size = sizeof row};
for (uint32_t i = 0; rv_menu_row(self, RV_MENU_EXTRAS, i, &row) == RV_OK; i++)
    draw_row(i, row.label, row.value, row.opens);
```

`rv_menu_row_select(self, row.item)` does what Select does on the row. Keep `item` of the selected row, not its index. The index changes when a row appears.

- The canvas redraws when a row appears, goes or shows another value. Call `rv_ui_invalidate` yourself after `rv_player_order_set` or `rv_stock_setting_set`, for the values of Apple's rows.
- `row.extension` is `""` for Apple's rows and `"reprise"` for those of RepriseOS.
- Open your own canvas for `RV_MAIN_EXTRAS` when you draw Extras yourself, and for `RV_MAIN_SETTINGS` when you draw Settings.
- Photos lists its Settings row and the rows of extensions. `RV_MAIN_PHOTOS` opens Apple's menu with the albums. [`rv_photo_album_get`](photos.md) reads the albums.
- Texts are valid until the next of these calls.
- `rv_menu_row_select` takes the rows that are shown. `rv_stock_screen_open` also opens Apple's hidden ones.

## Indicators

`rv_indicator_get` gives what extensions show beside the shuffle icon of Now Playing. Draw `icon` with `rv_gfx_mask` in the colour of your text.

```c
struct rv_indicator_info info = {.size = sizeof info};
for (uint32_t i = 0; rv_indicator_get(self, i, &info) == RV_OK; i++)
    draw_indicator(info.text, info.icon);
```

The canvas redraws when an extension refreshes its indicators.

## Replacing Apple's screens

`rv_stock_screen_replace(self, which, screen)` opens your screen wherever one of Apple's would open: from a menu, after a song starts and from another extension.

```c
rv_stock_screen_replace(self, RV_STOCK_SCREEN_MAIN_MENU, "home");
rv_stock_screen_replace(self, RV_STOCK_SCREEN_NOW_PLAYING, "player");
rv_stock_screen_replace(self, RV_STOCK_SCREEN_NOW_PLAYING, NULL); /* Apple's again */
```

| Screen | |
|---|---|
| `RV_STOCK_SCREEN_MAIN_MENU` | the Main menu. It takes a canvas of the main module |
| `RV_STOCK_SCREEN_MUSIC` | the Music menu |
| `RV_STOCK_SCREEN_NOW_PLAYING` | Now Playing. A video plays on Apple's screen |
| `RV_STOCK_SCREEN_PLAYLISTS` | the list of playlists |
| `RV_STOCK_SCREEN_PLAYLIST_CONTENTS` | one playlist, or a folder of playlists. An empty On-The-Go opens Apple's page about it, and a saved Genius playlist Apple's list |
| `RV_STOCK_SCREEN_ARTISTS` | all artists, or those of a genre |
| `RV_STOCK_SCREEN_GENRES`, `RV_STOCK_SCREEN_COMPOSERS` | the list of that name |
| `RV_STOCK_SCREEN_ALBUMS` | all albums, those of an artist or a composer, and Compilations |
| `RV_STOCK_SCREEN_SONGS` | all songs, or those of an album or an artist |
| `RV_STOCK_SCREEN_PODCASTS`, `RV_STOCK_SCREEN_PODCAST_EPISODES` | the podcasts, the episodes of one |
| `RV_STOCK_SCREEN_ITUNES_U`, `RV_STOCK_SCREEN_ITUNES_U_EPISODES` | the collections of iTunes U, the episodes of one |
| `RV_STOCK_SCREEN_AUDIOBOOKS` | the audiobooks |
| `RV_STOCK_SCREEN_AUDIOBOOK_CHAPTERS` | the chapters of an audiobook that has two or more. Any other plays when it is chosen |
| `RV_STOCK_SCREEN_MOVIES` | the movies |
| `RV_STOCK_SCREEN_PHOTOS` | the albums of [Photos](photos.md). An iPod without photos shows the page `"empty"` |
| `RV_STOCK_SCREEN_TV_SHOWS`, `RV_STOCK_SCREEN_TV_EPISODES` | the TV shows, the episodes of a show or a season |
| `RV_STOCK_SCREEN_TV_SEASONS` | the seasons of a show that has two or more. Any other opens its episodes |
| `RV_STOCK_SCREEN_MUSIC_VIDEOS` | the artists of Music Videos, and the videos of an artist. `list` of `rv_media_list_info` tells them apart |
| `RV_STOCK_SCREEN_VIDEO_PLAYLISTS` | the video playlists |
| `RV_STOCK_SCREEN_VIDEO_PLAYLIST_CONTENTS` | one video playlist, or a folder of them |
| `RV_STOCK_SCREEN_CHARGING` | Charging or Charged. It takes a canvas of the main module |
| `RV_STOCK_SCREEN_IDLE_CLOCK` | the clock while music plays and the backlight is off. It takes a canvas of the main module |

- Call it from `setting_changed`. The core calls that after the load, so your Main menu shows from the start.
- Your Main menu stays open. Menu, `rv_ui_pop` and `rv_ui_close` do not close it, and a held Menu returns to it.
- `ctx->selection` of a screen in place of a list is the rows of that list. [`rv_media_list_get` and `rv_media_row`](media.md#rows-of-a-media-list-on-a-canvas) give their texts, and `rv_media_row_select` does what Select does.
- `count` and `get` of that selection answer for songs, episodes, audiobooks, movies, videos and the items of a playlist. Their index leaves out Save Playlist and Clear Playlist. For the chapters they give the audiobook, as `selection->item` does. Other lists return `RV_UNSUPPORTED`.
- One canvas can stand in for several lists. `info.list` says which one it shows.
- Apple's screen opens when yours cannot: without memory, while the music library loads, for a list without a library and over a lock screen.
- Browse Album, Browse Artist, Browse Compilation and Start Genius go back to the Main menu and open their screen from there. Menu returns to your Main menu. It leaves out the Music menu and the lists you replace.
- The first draw can come before `opened`. Allocate what it needs in [`prepare`](ui.md#preparing-a-screen). When `prepare` refuses, Apple's screen opens. The core asks for a Main menu again every 2 s.
- `ctx->selection` is still set in `released`.
- An event reaches the extension whatever is on screen. `rv_ui_screen_is_top(self, "player")` tells whether that screen of yours is in front.
- One extension at a time replaces a screen. A second one gets `RV_ALREADY_BOUND`.

### Charging and the idle clock

The iPod opens these two by itself. It also closes them. Both happen without a slide.

| | Charging | Idle clock |
|---|---|---|
| Opens | in place of sleep while the iPod has external power | a minute after the backlight went off, while music plays on battery |
| Closes | with a button, the hold switch or when the charger is pulled | with a button, the wheel, the hold switch, the charger or when the music stops |
| The button that closes it | does not reach the canvas | reaches the canvas first |

- Read the charge with `rv_battery_get`. List [`battery`](events.md) in the manifest and call `rv_ui_invalidate` at `RV_EVENT_BATTERY`.
- Read the time with `rv_stock_date_time_get`.
- Draw the clock again in `tick`. `RV_EVENT_MINUTE` waits [in the dark](events.md#in-the-dark).
- Give the clock's canvas a `tick_ms` of 1000. Its first tick then sets the next one to the start of a minute. One tick a minute saves battery.
- The backlight is off while the clock shows. The display shows few colours then.
- Leave the charging screen open. After `rv_ui_pop` it opens again when the wheel turns.
- Open no screen above them. The iPod closes the one on top.

```c
static void clock_tick(const struct rv_context *ctx, uint32_t elapsed_ms)
{
    struct rv_date_time now;
    rv_ui_invalidate(self, NULL);
    if (rv_stock_date_time_get(&now) == RV_OK)
        rv_ui_tick_set(self, (60 - now.second) * 1000);
}
```

## Trial start

An extension is the interface while it stands in for the Main menu or draws the pages.

A new interface starts on trial. RepriseOS saves this before any code of the file runs. Every build of the file is new.

The trial ends when two things have happened:

1. A button other than Menu opened a screen from your Main menu or from a page you draw. The screen may open up to two seconds after the button.
2. The iPod saved after that. It saves before it sleeps, before it restarts from Settings and when a computer connects or ejects it.

If the iPod starts again before that, the interface does not run. Apple's menus show and RepriseOS asks whether to keep it.

| Answer | |
|---|---|
| Yes | The iPod restarts and the interface starts on trial. |
| No | The interface is off. Settings > Extensions turns it on again. |
| Menu | Apple's menus stay. The next start asks again. |

The question also comes after a start with Previous held and after a crash in Apple's code while the interface shows.

`rv_stock_screen_replace` for the Main menu and `rv_interface_set` return `RV_DISK_ERROR` when the trial cannot be saved.

While you write an interface, each build that hangs costs one restart: reset the iPod with Menu and Select and copy the next build.

## Turning it off

Give the user a row that turns the interface off, on a page the interface draws. `rv_interface_set(self, NULL, 0)` works in every callback. The open pages close, and the stock menu below them shows. It returns `RV_CONFLICT` while a dialog, progress or status page is open, because that page may wait for an answer. Try again when it has closed.

## Colours

```c
static const struct rv_look look = {
    .size = sizeof look, .colors = colors, .radius = 8, .margin = 3};

rv_ui_look_set(self, &look); /* NULL gives it up */
```

- `rv_ui_look_set` gives the pages your colours and the shape of the selection bar. They lie above those of a theme, which keeps running below them.
- `colors` holds `RV_COLOR_ROLE_COUNT` colours. Leave it out to keep the theme's.
- To follow light and dark, leave `colors` out and read `rv_gfx_color(RV_COLOR_ROLE_BACKGROUND)` when you draw.
- Apple's own lists keep the look of the theme.
- Give the look up when you give up the pages or the Main menu.
- The manifest needs the capability `look` beside `interface`.

## Drawing

- A character the font has not drawn yet shows one redraw later. Draw arrows, dots and check marks as shapes.
- The interface's pictures (`rv_gfx_asset`) are kept once for all pages, until the last page closes.
- Free large pictures in `covered` and load them again in `uncovered`.
- Nothing in a draw callback may read the disk or wait.
