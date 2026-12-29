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

`wheel_motion`, `menu_long_press`, `fixed_top`, `fixed_bottom`, `.move`, `.transition_over`, `RV_TRANSITION_INSTANT` and the [transitions between canvases](ui.md#a-canvas-over-a-canvas) of your page canvas apply to the pages it draws. `.transition_over` gets the page as `ctx->arg`. The page has no rows yet. With the `fixed_top` of your own screens your bar stays still when a page opens. A status screen's own `input` does not get the events these add. A progress page keeps a held Menu.

`rv_ui_tick_set` changes the tick of the page in front. The next page starts with the `tick_ms` of your page canvas.

## Which screens stay stock

- Canvases.
- Apple's screens, except the [lists, questions, sliders, ringing alarm and pages of text](#apples-lists-questions-and-pages-of-text) with `RV_PAGES_STOCK`.
- Every screen opened while the music library loads.
- A page for which there is no memory.
- The screens that were open before `rv_interface_set`.

## Apple's lists, questions and pages of text

With `RV_PAGES_STOCK` your page canvas also draws the plain lists, the questions, [Brightness and Volume Limit](#brightness-and-volume-limit), the [ringing alarm](#the-ringing-alarm) and the pages of text of Apple. Examples are EQ, Date & Time, Contacts, Alarms, Reset Settings, About and Legal.

```c
rv_interface_set(self, "page", RV_PAGES_ALL | RV_PAGES_STOCK);
```

- A list is a page of kind `RV_SCREEN_KIND_DYNAMIC_LIST` with `screen` `"list"`. A question is one of kind `RV_SCREEN_KIND_DIALOG` with `screen` `"question"`. `extension` is `"apple"` for both.
- `RV_PAGES_STOCK` needs the bits of these two kinds. Without the bit of `RV_SCREEN_KIND_TEXT` the pages of text stay Apple's. Without the bit of `RV_SCREEN_KIND_SLIDER` Brightness and Volume Limit do.
- `selected` starts on the current choice, as on Apple's screen.
- Select does what it does on Apple's screen. The page follows when Apple's screen changes to another list or question.
- `input` sees the buttons first. Those it leaves do what they do on Apple's screen: Next and Previous change the day in a calendar's list of events, Play plays an alarm tone.
- `RV_PAGE_TEXT_EMPTY` gives Apple's text for a list without rows, such as "No events for this day". `RV_PAGE_TEXT_DETAIL` is its second line.
- Play on a headset or a dock remote controls the music.

These stay Apple's screens:

- lists of songs, albums, podcasts, videos and other media. [`rv_stock_screen_replace`](#replacing-apples-screens) replaces most of them. Rentals stays Apple's
- the cities of Clocks and the menu of a held Select
- Cover Flow, Search, the month of a calendar and the radio. [`rv_stock_screen_replace`](#replacing-apples-screens) replaces them
- a Voice Memos recording. [`rv_interface_recording_set`](#a-recording) draws it
- the language list of the first start
- the lock screens and the combination of the volume limit. [`rv_interface_lock_set`](#the-lock-screens) draws them
- clocks
- the pictures notes link to

### Brightness and Volume Limit

These two are pages of kind `RV_SCREEN_KIND_SLIDER` with `extension` `"apple"`. `screen` is `"brightness"` or `"volume-limit"`.

- `label` of the row is a percentage. The last position of Volume Limit is Off.
- The wheel, Next and Previous change the value at once.
- Select and Menu both keep the brightness.
- Select keeps the volume limit. Menu gives back the one from before.
- Play on Volume Limit keeps the limit and asks for a new combination, which locks it. Menu on the combination leaves the limit without a lock. At Off there is nothing to lock.
- The lowest limit is a tenth of the range. `value` stays above 0.
- A locked limit asks for its combination first. Your page opens after it.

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

### A recording

`rv_interface_recording_set` draws the two screens of a Voice Memos recording with a canvas of yours.

```c
rv_interface_recording_set(self, "recording", RV_RECORDINGS_ALL);
```

| `step` | Shows | Buttons |
|---|---|---|
| `RV_RECORDING_STEP_RECORDING` | the recording | your canvas's `input`. Apple's code gets those it leaves: Menu and Play pause and open the menu below. A held Menu saves and opens the Main menu |
| `RV_RECORDING_STEP_PAUSED` | the menu of a paused recording | Apple's code. `rows` has the texts and `selected` the highlighted one |

- `seconds` changes once a second while the display is lit.
- `paused` is 1 while nothing is recorded. This can also happen in the first step, after `rv_recording_pause` and when the disk is full. Show it.
- The recording continues about 2 seconds after Resume in Apple's menu. `rv_recording_pause` continues it at once.
- The list of Voice Memos and its questions are [pages](#apples-lists-questions-and-pages-of-text).
- A Menu held for longer than a second saves and opens the Main menu, whatever `input` returns.
- A crash in this canvas ends the recording. Test it on a recording you do not need. The [trial](#trial-start) of an interface can end before its first recording.

These calls give a recording your own buttons:

| Call | |
|---|---|
| `rv_recording_start(self)` | starts a recording from any screen |
| `rv_recording_pause(self, on)` | pauses, or continues for 0 |
| `rv_recording_save(self)` | saves and goes to the list of Voice Memos |
| `rv_recording_delete(self)` | deletes without a question and goes to the list |

The last three work in `RV_RECORDING_STEP_RECORDING` only.

A start waits for a sleeping disk, which takes a few seconds. The iPod finds a microphone a few seconds after it is plugged in.

```c
static int input(const struct rv_context *ctx, const struct rv_input *in)
{
    const struct rv_recording_screen *r = ctx->arg;
    if (in->button != RV_BUTTON_CENTER || in->kind == RV_INPUT_KIND_WHEEL)
        return 0;
    if (in->kind == RV_INPUT_KIND_RELEASE)
        (void)rv_recording_pause(self, !r->paused);
    return 1;
}
```

These rules hold for this canvas:

- Only its `draw` and `input` run.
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

The canvas redraws when an extension refreshes its indicators. An indicator can be for music or podcasts only. Read the list again on `RV_EVENT_SONG`.

## Controls

`rv_control_get` gives the [controls](controls.md) extensions add to Now Playing. `rv_control_set` chooses a value, as the wheel does on Apple's screen.

```c
struct rv_control_info info = {.size = sizeof info};
for (uint32_t i = 0; rv_control_get(self, i, &info) == RV_OK; i++)
    if (!info.page)
        draw_control(info.control, info.label, info.values, info.value_count, info.value);

rv_control_set(self, control, 1); /* the `control` of the one to change */
```

- `page` is 1 for a page. It has no values. `rv_control_open(self, info.control)` opens it over your screen. Pages come last in the list.
- After the last page the centre button returns to your screen. Menu returns from every page.
- The list holds the controls for the item that plays. Read it again on `RV_EVENT_SONG`.
- Keep `control` of the one you show, not its index. The index changes when a control appears or goes.
- Draw `icon` with `rv_gfx_mask`. It is NULL for a control without one.
- The canvas redraws when an extension refreshes its controls, and after `rv_control_set`.
- `rv_stock_control_shown(self, which)` answers 0 for Genius, the rating or shuffle when an extension hid it. Leave that control out too.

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
| `RV_STOCK_SCREEN_PLAYLIST_CONTENTS` | one playlist, or a folder of playlists. An empty On-The-Go opens Apple's page about it |
| `RV_STOCK_SCREEN_GENIUS` | the songs Start Genius found |
| `RV_STOCK_SCREEN_GENIUS_MIXES` | the Genius Mixes, up to 12. `rv_media_row_select` plays one |
| `RV_STOCK_SCREEN_ARTISTS` | all artists, or those of a genre |
| `RV_STOCK_SCREEN_GENRES`, `RV_STOCK_SCREEN_COMPOSERS` | the list of that name |
| `RV_STOCK_SCREEN_ALBUMS` | all albums, those of an artist or a composer, and Compilations |
| `RV_STOCK_SCREEN_SONGS` | all songs, or those of an album or an artist |
| `RV_STOCK_SCREEN_PODCASTS`, `RV_STOCK_SCREEN_PODCAST_EPISODES` | the podcasts, the episodes of one |
| `RV_STOCK_SCREEN_ITUNES_U`, `RV_STOCK_SCREEN_ITUNES_U_EPISODES` | the collections of iTunes U, the episodes of one |
| `RV_STOCK_SCREEN_AUDIOBOOKS` | the audiobooks |
| `RV_STOCK_SCREEN_AUDIOBOOK_CHAPTERS` | the chapters of an audiobook that has two or more. Any other plays when it is chosen |
| `RV_STOCK_SCREEN_MOVIES` | the movies |
| `RV_STOCK_SCREEN_RENTALS` | the rented movies. The second line of a row is the time left. `rv_media_row_select` opens Apple's page about one |
| `RV_STOCK_SCREEN_PHOTOS` | the albums of [Photos](photos.md). An iPod without photos shows the page `"empty"` |
| `RV_STOCK_SCREEN_RADIO` | the [radio](radio.md#a-radio-screen) |
| `RV_STOCK_SCREEN_COVER_FLOW` | Cover Flow with its list of songs. A library without albums does not open it |
| `RV_STOCK_SCREEN_SEARCH` | [Search](#a-search-screen), with or without songs in the library |
| `RV_STOCK_SCREEN_CALENDAR` | the [month](calendar.md#a-month-screen) of one calendar or of all |
| `RV_STOCK_SCREEN_CLOCKS`, `RV_STOCK_SCREEN_STOPWATCH`, `RV_STOCK_SCREEN_STOPWATCH_SESSION` | the clocks, the stopwatch and a session of its log. See [Clocks and stopwatch](clocks.md#screens-in-place-of-apples) |
| `RV_STOCK_SCREEN_DATE`, `RV_STOCK_SCREEN_TIME`, `RV_STOCK_SCREEN_TIME_ZONE` | [the pickers](#date-and-time-pickers) of Settings > Date & Time |
| `RV_STOCK_SCREEN_ALARM_DATE`, `RV_STOCK_SCREEN_ALARM_TIME` | [the pickers](#date-and-time-pickers) of an alarm |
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
- `count` and `get` of that selection answer for songs, episodes, audiobooks, movies, videos and the items of a playlist. Their index leaves out Refresh, Save Playlist and Clear Playlist. For the chapters they give the audiobook, as `selection->item` does. Other lists return `RV_UNSUPPORTED`.
- One canvas can stand in for several lists. `info.list` says which one it shows.
- Apple's screen opens when yours cannot: without memory, while the music library loads, for a list without a library and over a lock screen.
- Browse Album, Browse Artist, Browse Compilation and Start Genius open their screen over your last canvas. Menu returns to that canvas. It leaves out the Music menu and the lists you replace.
- Refresh in Genius puts the new playlist in place of the one on screen.
- With more than 16 screens open those four open their screen from the Main menu, and Menu returns there.
- The first draw can come before `opened`. Allocate what it needs in [`prepare`](ui.md#preparing-a-screen). When `prepare` refuses, Apple's screen opens. The core asks for a Main menu again every 2 s.
- `ctx->selection` is still set in `released`.
- An event reaches the extension whatever is on screen. `rv_ui_screen_is_top(self, "player")` tells whether that screen of yours is in front.
- One extension at a time replaces a screen. A second one gets `RV_ALREADY_BOUND`.

### A search screen

```c
rv_stock_screen_replace(self, RV_STOCK_SCREEN_SEARCH, "search");

rv_search_set(self, "blue"); /* after each new letter */

struct rv_search found = {.size = sizeof found};
struct rv_search_row row = {.size = sizeof row};
if (rv_search_get(&found) == RV_OK) /* in draw */
    for (uint32_t i = first; i < found.count && i < first + 8; i++)
        if (rv_search_row(i, &row) == RV_OK)
            rv_gfx_text(8, 24 * (int)(i - first), RV_FONT_TEXT, color, row.title);

rv_search_select(self, chosen); /* on Select */
```

- The canvas redraws as results come. `searching` is 1 until all rows have their place.
- A row is an artist, an album or a song. It has every word of the text.
- Names that start with the text come first. Names with a later word that starts with it follow.
- Capital letters and accents in a name make no difference.
- A letter above U+00FF finds nothing, as on Apple's screen. Examples are Cyrillic, Hebrew and Japanese.
- `rv_search_select` opens the list of the artist or the album, or plays the song. Menu returns to your canvas with its rows.
- Set the text again after a computer changed the library. The rows are gone then.
- A canvas that slides out gets the last ten rows it read. Read the rows in `draw`, as above.

### Date and time pickers

A canvas in place of a picker reads the value and sets it. Apple's list below shows the new one when the canvas closes.

| Screen | Read | Set |
|---|---|---|
| `RV_STOCK_SCREEN_DATE`, `_TIME` | `rv_stock_date_time_get` | `rv_stock_date_time_set` |
| `RV_STOCK_SCREEN_TIME_ZONE` | `rv_stock_setting_get(RV_STOCK_SETTING_TIME_ZONE, &row)`, `rv_stock_time_zone` | `rv_stock_setting_set` |
| `RV_STOCK_SCREEN_ALARM_DATE`, `_TIME` | `rv_alarm_chosen`, `rv_alarm_get` | `rv_alarm_set` |

- The calls are on [Settings](settings.md) and [Alarms](alarms.md).
- `rv_stock_setting_get` returns `RV_NOT_FOUND` until the user or a computer chose a time zone.
- Keep the picked value in the canvas and set it once, as the user is done. Each set of the date or the zone moves the alarms on.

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
