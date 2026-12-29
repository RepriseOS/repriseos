# User interface

An extension declares its UI in the descriptor and the core draws it as stock screens. Each setting, screen and entry is one `rv_ui.h` macro, named after the kind it builds: `RV_ROW_PUSH` builds an `RV_ROW_KIND_PUSH` row, `RV_SCREEN_LIST` an `RV_SCREEN_KIND_LIST` screen. Every label, title, caption, paragraph, message and button is a text id, `RV_TEXT(key)` from the extension's `translations/en.toml` or one of the core's words; see [Translations](translations.md). The `_text` callbacks beside them give text made at run time.

## Rows

| Row | What it does |
|---|---|
| `RV_ROW_PUSH(label, screen)` | opens one of the extension's screens |
| `RV_ROW_ACTION(label, fn)` | calls `fn` |
| `RV_ROW_SETTING(label, key)` | shows a setting's value; flips a bool, steps a labelled int to its next label or opens the setting's screen |
| `RV_ROW_INFO(label, text)` | shows `text` (or `label`); does nothing when chosen |
| `RV_ROW_STOCK(stock)` | moves one of Apple's Settings rows (an `RV_SETTINGS_*`) into the list; see [Moved stock rows](menus.md#moved-stock-rows) |

Every row macro takes `.id = "name"` after its arguments. Other extensions anchor [hosted entries](menus.md#hosted-entries) on that name.

`.data = &thing` tells rows apart that share a function. The row's `action` and `text` get it as `ctx->data`. So does the `available` of a list, a context menu or a menu entry. A screen the row opens gets it as `ctx->arg`. The core never frees it.

```c
static void play(const struct rv_context *ctx)
{
    const struct station *station = ctx->data;
    tune(station->frequency);
}

static const struct rv_row rows[] = {
    RV_ROW_ACTION(RV_TEXT(news), play, .data = &stations[0]),
    RV_ROW_ACTION(RV_TEXT(jazz), play, .data = &stations[1]),
};
```

## Settings

`RV_SETTING_BOOL`, `RV_SETTING_INT`, `RV_SETTING_RANGE`, `RV_SETTING_LABELLED`, `RV_SETTING_CHOICE`, `RV_SETTING_SLIDER` and `RV_SETTING_MULTI_CHOICE` declare a setting. The last four take its labels. An `RV_ROW_SETTING` row shows it. Range, choice, multi-choice and slider settings get a generated screen. See [Settings](settings.md).

## Screens

| Screen | What the user sees |
|---|---|
| `RV_SCREEN_LIST(id, title, rows)` | a menu, full width or beside the Settings preview pane as the screen it opens from decides; `.layout` overrides |
| `RV_SCREEN_LIST_PANES(id, title, rows, panes)` | the same with an `rv_pane` per row, shown while the row is highlighted; see [List panes](#list-panes) |
| `RV_SCREEN_CHOICE(id, title, key, labels)`, `RV_SCREEN_MULTI_CHOICE(...)`, `RV_SCREEN_SLIDER(id, title, key)` | a screen over the setting `key`, with its own title; see [Setting screens](#setting-screens) |
| `RV_SCREEN_TEXT(id, title, paragraphs)` | a text page with every paragraph of `paragraphs` |
| `RV_SCREEN_DYNAMIC_LIST(id, title, count, row)` | rows from callbacks, with an inline or stacked detail; `.dynamic.select` when choosing a row does something |
| `RV_SCREEN_CANVAS(id, title, draw, input)` | the extension draws and reads wheel and key input |
| `RV_SCREEN_STOCK(id, title, screen)` | one of Apple's screens with its controller and bindings, under the extension's title. `RV_STOCK_SCREEN_GAMES` is Apple's Games list, the list Extras > Games shows |
| `RV_SCREEN_DIALOG(id, title, message, detail, buttons, chosen)` | a question with one to three buttons, as the stock EU Volume Limit question, see [Dialogs](#dialogs) |
| `RV_SCREEN_STATUS(id, title, message, detail)` | [Status screen](#status-screens) with an icon, two lines and an optional value bar |
| `RV_SCREEN_PROGRESS(id, title, message, detail, bar)` | work in progress: a message and a detail line or a bar, as the stock disk-mode screen, see [Progress screens](#progress-screens) |

### List panes

Each `rv_pane` of `RV_SCREEN_LIST_PANES` gives the caption and icon shown while its row is highlighted.

- `.caption` (an id) and `.bitmap` are static.
- `.caption_text` and `.bitmap_for` compute them.
- `.caption_setting = key` shows the setting's caption or label, as on a menu pane.
- The icon stands on the system's box, the background the stock Settings pane draws behind its icons.
- A row without a bitmap, or with `.plain_icon`, leaves the box out.

### Setting screens

`RV_SCREEN_CHOICE`, `RV_SCREEN_MULTI_CHOICE` and `RV_SCREEN_SLIDER` show a setting.

- In the split layout, a choice screen's pane names the highlighted choice under its `.bitmap`, like Settings > EQ.
- When the setting has [captions or `.caption_text`](settings.md#labels), the pane shows the highlighted choice's caption.
- A choice the setting's [`.available`](settings.md#labels) hides has no row.

### Screen fields

| Screen field | |
|---|---|
| `.layout` | `RV_LAYOUT_FULL` or `RV_LAYOUT_SPLIT` for a list kind; `RV_LAYOUT_AUTO` follows the screen it opens from |
| `.list.available = fn` | on a list: `fn(ctx, row)` decides whether row `row` of `rows` shows, asked each time the screen opens and on `rv_ui_refresh`; a hidden row keeps its index, pane and `.id`, and rows hosted after it take its place |
| `.transition` | how a slider or canvas opens; see the table below |
| `.move` | for a canvas: the edge, the time and the rest of its transition, see [A canvas over a canvas](#a-canvas-over-a-canvas) |
| `.transition_over` | for a canvas: picks the transition at each push, see [A canvas over a canvas](#a-canvas-over-a-canvas) |
| `.canvas.background` | for a canvas, what shows behind its drawing and the title bar: `RV_BACKGROUND_ROLE(role)`, `RV_BACKGROUND_BITMAP("asset")` or `RV_BACKGROUND_ABOUT`; NULL is `RV_COLOR_ROLE_BACKGROUND` |
| `.canvas.full_screen` | 1 for a canvas with no title bar. It fills the screen, 320 x 240. Over a screen of Apple's or one with a title bar the whole screen slides, as Extras > Games opens a game. With `RV_TRANSITION_REVEAL` it opens as Music > Cover Flow, and no title bar drops in. Its `.released` runs up to 2 s after it closes. |
| `.canvas.fixed_top`, `.canvas.fixed_bottom` | rows of a full-screen canvas that stay still while it opens over another one or closes, see [A canvas over a canvas](#a-canvas-over-a-canvas) |
| `.canvas.keep_awake` | for a canvas, a value of `rv_keep_awake`. The iPod stays awake while the canvas is open, see [Status screens](#status-screens) |
| `.canvas.wheel_motion` | 1 for a canvas that follows the finger: `input` gets every wheel event, see [Wheel motion](#wheel-motion) |
| `.canvas.menu_long_press` | 1 sends a held Menu to `input` as a long press, see [Held Menu](#held-menu) |
| `.canvas.covered`, `.canvas.uncovered` | for a canvas: `covered` runs when another screen, the extension's or Apple's, comes over it. `uncovered` runs when the canvas shows again after that screen closed. Each runs once per change, and only before `.closed`. |
| `.canvas.tick`, `.canvas.tick_ms` | for a canvas: `tick(ctx, elapsed_ms)` runs every `tick_ms` while the canvas is on top. It starts at `.settled`, stops while the canvas is covered and ends when it closes. See [Canvases](#canvases). |
| `.caption`, `.caption_text`, `.bitmap` | the line of text and the icon beside a list in the split layout; the callback gives the line as it is now |
| `.title_text` | the title as it is now, for a screen whose title is made at run time; `.title` may then be 0 |
| `.prepare` | runs before the push and before any draw, row or text callback. Allocate and load there what the screen shows. `RV_OK` opens the screen. Another `rv_result` keeps it closed. See [Preparing a screen](#preparing-a-screen) |
| `.opened` | runs after the screen was pushed, often after its first draw |
| `.closed` | runs as the screen leaves, and only after `.opened`. Stop sound, timers and loading there. The screen slides out after it. The callbacks that draw it or give its texts, rows and values go on, with `ctx->leaving` 1. |
| `.released` | the last callback, up to 2 s after `.closed`. Free what the screen shows and `arg` there. It runs once for every push that returned `RV_OK`. |
| `.settled` | for a slider or canvas, runs once per push when the open transition ended. With `RV_TRANSITION_REVEAL` the title bar starts to drop in then, in 90 ms |
| `.dynamic.detail` | `RV_DETAIL_BESIDE` (the default), `RV_DETAIL_BELOW`, `RV_DETAIL_BELOW_SUBMENU` or `RV_DETAIL_BELOW_COVER` for a dynamic list's detail text. The core reads it at the first opening of the screen |

| `.transition` | Opens |
|---|---|
| `RV_TRANSITION_SLIDE` | as Settings > About |
| `RV_TRANSITION_FROM_PANE` | from a split list, as Extras > Stopwatch; from anywhere else as `RV_TRANSITION_SLIDE`; closes as Settings > About |
| `RV_TRANSITION_REVEAL` | over the Main, Music and Videos menus, as Music > Cover Flow; over any other screen as `RV_TRANSITION_SLIDE` |
| `RV_TRANSITION_INSTANT` | at once, and closes at once. A screen that opens over it uses its own transition. Apple's screens slide |

The next ones are for a canvas over another one of the same kind. Two canvases are of the same kind when both have a title bar or both are full-screen. Over any other screen they open as `RV_TRANSITION_SLIDE`.

| `.transition` | The canvas |
|---|---|
| `RV_TRANSITION_COVER` | moves over the one below, which stays still |
| `RV_TRANSITION_UNCOVER` | stays still, the one below moves away |
| `RV_TRANSITION_PARALLAX` | moves over the one below, which moves a third of the way |
| `RV_TRANSITION_OFFSETS` | moves as you declare, see [Moves of your own](#moves-of-your-own) |
| `RV_TRANSITION_DRAWN` | is painted picture by picture, see [Drawn moves](#drawn-moves) |

### Preparing a screen

```c
static int prepare(const struct rv_context *ctx)
{
    pixels = rv_alloc(self, WIDTH * HEIGHT * 4);
    return pixels ? RV_OK : RV_NO_MEMORY;
}

static void released(const struct rv_context *ctx)
{
    rv_free(self, pixels);
    pixels = NULL;
}
```

- After `RV_OK`, `.released` always runs once.
- After another result `rv_ui_push` returns that result. No other callback of this push runs. Free in `.prepare` what it made.
- A screen with the same id that waits to close or slides out ends first. Its `.released` runs before `.prepare`.
- Without memory for the screen, `.released` runs at once, without `.opened` and `.closed`. `rv_ui_push` returns `RV_OK` then.
- `ctx->controller` is NULL.
- Open and close no screen there.

### A canvas over a canvas

The content slides and the title bar stays still. Its title changes when the slide starts. Menu plays the move in reverse.

A full-screen canvas draws its own bar. `.canvas.fixed_top` gives the bar's height and `.canvas.fixed_bottom` that of a bar at the bottom. An edge stays still when both canvases give the same number. Else its rows move with their screen. Between a full-screen canvas and one with Apple's title bar the whole screen slides.

`.move` changes the direction and the time. It works with `RV_TRANSITION_SLIDE` too:

```c
RV_SCREEN_CANVAS("player", RV_TEXT(player), draw, input,
                 .transition = RV_TRANSITION_COVER,
                 .move = RV_MOVE(.from = RV_EDGE_BOTTOM, .ms = 400)),
```

| `struct rv_move` | |
|---|---|
| `.from` | the edge the canvas comes from: `RV_EDGE_RIGHT` (the default), `RV_EDGE_LEFT`, `RV_EDGE_BOTTOM` or `RV_EDGE_TOP`. Menu sends it back there |
| `.ms` | how long the move takes, at most 2000. 0 is 270, as Apple's screens |
| `.curve` | `RV_CURVE_EASE_OUT` (the default) starts fast and slows down, as Apple's screens. `RV_CURVE_EASE_IN_OUT` starts slowly and slows down. `RV_CURVE_EASE_IN` starts slowly and ends fast. `RV_CURVE_LINEAR` keeps one speed |

`.transition_over(ctx, below, move)` returns the transition for this push. `*move` holds what `.move` declares, or zeros. Change it there for this push. `below` is the id of your screen under the new one, NULL for any other screen and for a page. `RV_TRANSITION_REVEAL` is an answer only for a screen whose `.transition` it is. Return `RV_TRANSITION_INSTANT` there when your setting turns motion off:

```c
static enum rv_transition moves(const struct rv_context *ctx, const char *below,
                                struct rv_move *move)
{
    if (!rv_setting_int_get(ctx->self, MOTION))
        return RV_TRANSITION_INSTANT;
    if (!below || strcmp(below, "player"))
        return RV_TRANSITION_SLIDE;
    move->from = RV_EDGE_BOTTOM;
    return RV_TRANSITION_COVER;
}
```

A canvas can open over itself. Give each copy its own `arg`: two copies are on screen during the move.

#### Moves of your own

`RV_TRANSITION_OFFSETS` moves both canvases between two places. `.above` is where the canvas that opens starts. `.below` is where the one below it ends. Both are in percent of the canvas, from -100 to 100. `{100, 0}` is just off the right edge and `{0, -100}` just off the top. `.below_in_front = 1` has the one below in front.

```c
.transition = RV_TRANSITION_OFFSETS,
.move = RV_MOVE(.above = {100, 0}, .below = {-50, 0}, .ms = 350),
```

What neither canvas covers is black.

#### Drawn moves

`RV_TRANSITION_DRAWN` has a function paint every picture of the move. `rv_transitions.h` has ready ones:

| `.draw` | The move | Uses `.from` |
|---|---|---|
| `rv_move_card` | the canvas below steps back and dims, the one above slides over it with a shadow | yes |
| `rv_move_flip` | the two sides of a card that turns | yes |
| `rv_move_cube` | two sides of a cube that turns | yes |
| `rv_move_page_turn` | the canvas below turns over like a page | yes |
| `rv_move_wipe` | a soft edge runs across | yes |
| `rv_move_blinds` | slats open | yes |
| `rv_move_cross_fade` | one canvas turns into the other | |
| `rv_move_fade_through` | the canvas below fades to the background color of the theme, then the one above comes from it | |
| `rv_move_zoom` | the canvas above grows and fades in. With `.rect` it grows from that place on the canvas, such as a cover | |
| `rv_move_zoom_through` | both grow, the one below fades away in front | |
| `rv_move_iris` | a circle opens from the middle | |
| `rv_move_dissolve` | small squares change one after another | |

```c
#include "rv_transitions.h"

.transition = RV_TRANSITION_DRAWN,
.move = RV_MOVE(.draw = rv_move_flip, .from = RV_EDGE_LEFT, .ms = 400),
```

A function of your own gets the pictures of both canvases and how far the move is:

```c
/* The canvas above comes in row by row. */
static void rows(const struct rv_move_frame *f)
{
    int shown = f->height * f->progress / 1024;
    for (int y = 0; y < f->height; y++)
        memcpy(f->out + y * f->stride, (y < shown ? f->above : f->below) + y * f->stride,
               f->width * 4);
}
```

- `progress` goes from 0 to 1024 when the canvas opens and back to 0 when it closes. The curve is in it.
- `out` holds an old picture. Write every pixel.
- The rows that stay still are not in the pictures. `top` is the number of them above `out` on a full-screen canvas.
- A pixel is `0xffRRGGBB`. The rows are `stride` pixels apart.
- It runs on the UI task. With Dynamic Frame Rate it runs up to 60 times a second, without it up to 30. The Smooth Motion switch does not matter here.
- A slow function shows fewer pictures in the same time. Under 10 ms on an iPod keeps the full rate. Aim for less than 30 ms.
- `rv_gfx_color` and `rv_gfx_mix` work in it. The other `rv_gfx` calls draw nothing.
- Your function can call a ready one and paint over `out`.
- The canvases do not redraw during the move.
- Open and close no screen in it. `rv_ui_push` returns `RV_BAD_CONTEXT` there, and `rv_ui_pop` waits.
- `.released` of a canvas that closes runs after the move.
- A drawn move takes about 600 KB of the heap while it runs. Without it the canvas opens at once.

### Rows, ids and closing

A row's `.text`, when set, gives the label each time the row is drawn, for a value that changes. It returns `const char *`: the text of an id comes from `rv_text(self, id)`.

Screen ids are local to the extension. `rv_ui_push(self, id, arg)` opens one from the UI task. While the iPod is locked, over a lock screen and before the first screen is open it returns `RV_NOT_READY` and opens nothing: try again later. Inside a draw callback it returns `RV_BAD_CONTEXT`. `rv_ui_popup_should_wait()` answers 1 over a game, a video or a lock screen, and while the iPod is locked. Ask it before a timer or an event opens a screen that can wait. A screen over a game ends the game. The list the game was started from is below it. `rv_ui_pop` closes the extension's own top screen. A screen another one covers closes when it is on top again. Pushing it again before then ends it and opens a new one. `rv_ui_pop` takes no screen id. `rv_ui_close(self, id)` closes the extension's open screen with that id wherever it is among the open screens. On top it closes at once. Under another screen it closes when it is on top again. With several open screens of that id it closes the newest. It returns `RV_NOT_FOUND` when no screen with the id is open. Code that closes one screen from a timer or an event calls `rv_ui_close`. Labels and paragraphs are read from the module while a screen is open. Keep them valid for that time. A text page's `.text.paragraph_text(ctx, index)` gives paragraph `index` as it is now, NULL for the declared one. The core builds the characters of a text page's paragraphs when the page opens. A paragraph may use any character of the text font. Characters a paragraph gains after the page opened may not draw. A line break inside a paragraph starts a new line.

## Entries

`RV_MENU_ENTRY(menu, after, row)` puts a row into a stock menu. `RV_MENUS_ENTRY(menus, 0, row)` puts it into every menu of a mask of `RV_MENU_BIT(menu)` bits. See [Menu placement](menus.md).

The menus are `RV_MENU_MAIN`, `RV_MENU_MUSIC`, `RV_MENU_EXTRAS`, `RV_MENU_SETTINGS`, `RV_MENU_VIDEOS` and `RV_MENU_PHOTOS`. The context menus are `RV_MENU_NOW_PLAYING_CONTEXT`, `RV_MENU_SONG_CONTEXT`, `RV_MENU_ALBUM_CONTEXT`, `RV_MENU_ARTIST_CONTEXT`, `RV_MENU_PODCAST_EPISODE_CONTEXT`, `RV_MENU_ITUNES_U_EPISODE_CONTEXT`, `RV_MENU_AUDIOBOOK_CONTEXT`, `RV_MENU_MOVIE_CONTEXT`, `RV_MENU_TV_EPISODE_CONTEXT` and `RV_MENU_VIDEO_PLAYLIST_CONTEXT`. A context menu row receives the item in its `rv_context`.

| Entry field | |
|---|---|
| `.pane`, `.extra` | the menu pane's content, an `RV_PANE(...)` and an `RV_PANE_EXTRA(...)`, see [Menu placement](menus.md#the-pane) |
| `.preview` | on a Main row, `RV_PREVIEW_MUSIC` or `RV_PREVIEW_VIDEOS`: without a pane, the row shows the stock Music or Videos pane |
| `.shown_by` | a bool setting that shows the row; Settings > Main Menu and Music Menu flip it |
| `.available` | decides whether the row shows, see [Rows that come and go](menus.md#rows-that-come-and-go) |
| `.host`, `.host_screen`, `.host_after` | an extension's manifest id, one of its list screens and a row id in it: the row goes after that row while that extension runs, into the entry's menu otherwise; see [Hosted entries](menus.md#hosted-entries) |

## Callbacks and `rv_context`

Every UI callback receives a `struct rv_context`.

| Field | |
|---|---|
| `self` | the extension's handle |
| `controller` | the Apple controller of the screen or menu, for Apple calls |
| `arg` | what `rv_ui_push` passed, or the `.data` of the row that opened the screen |
| `data` | the row's `.data` in its `action`, `text` and `available`; NULL elsewhere |
| `selection`, `row`, `list` | in a context menu's action: what the menu opened on, as a [selection](media.md#selections), the model row (-1 on an "All" row) and the list controller (NULL for Now Playing). A screen the context row opens, by push or from its action, keeps all three until it closes. So does any screen opened above it. The songs of an album or artist end when the next context menu opens. A screen in place of one of Apple's lists has that list's rows in `selection`, until its `released` returns. Elsewhere `selection` and `list` are NULL and `row` is -1 |

## Dynamic lists

| | |
|---|---|
| `.dynamic.count(ctx)`, the macro's `count` | the number of rows |
| `.dynamic.row(ctx, index, &detail)`, the macro's `row` | row `index`'s label; sets `*detail` to its detail text or NULL |
| `.dynamic.select(ctx, index)` | Select on row `index`; returns 1 to close the screen |
| `.dynamic.initial` | the row the list opens on. Without it the highlight can start at the row the previous list had highlighted |
| `.dynamic.status(ctx, index)` | `RV_ROW_STATUS_NONE` or `RV_ROW_STATUS_PLAYING`; the core supplies the stock speaker icons |
| `.dynamic.empty` | a centred message (an id) when the row count is zero |
| `rv_ui_refresh(self, id)` | re-reads the rows and the empty message |
| `rv_ui_highlight(self, id, row)` | highlights a row, clamped to the count, immediately or when a covered screen becomes active again |

An empty list has no selection.

## Redraws

`rv_ui_refresh(self, NULL)` re-reads every open screen of the extension. It also asks the `.available` of its menu rows again. It re-reads the panes that last showed one of its rows, its list screens' per-row panes and its [status indicators](indicators.md).

`rv_ui_redraw(self)` redraws everything on screen, after a colour or artwork change. `rv_ui_redraw_count()` counts those redraws. An extension that keeps something made from the colours or the stock artwork makes it again when the count changes.

## Context menus

`RV_SCREEN_CONTEXT(rows)` goes after the other arguments of an `RV_SCREEN_LIST` or `RV_SCREEN_DYNAMIC_LIST`: `RV_SCREEN_LIST("main", RV_TEXT(title), rows, RV_SCREEN_CONTEXT(context_rows))`. Each entry of `context_rows` is `RV_CONTEXT_ROW(row, .available = predicate)` with an action or push row. A long press of Select shows them, then the system's Cancel row. Rows past the 16th are left out. Unavailable rows are hidden. Action and push rows get the highlighted row in `ctx->row`:

- on a dynamic list, its index;
- on a list, its index in `rows`, the one `.list.available` gets;
- on a hosted row, -1.

## Dialogs

`RV_SCREEN_DIALOG` shows `message` in bold and `detail` under it (0 for none). The labels of the `buttons` array, text ids, go in the option bar. `.dialog.message_text` and `.dialog.detail_text` give either as it is now.

| | |
|---|---|
| `.dialog.initial` | the button highlighted when the dialog opens, the first by default |
| `chosen(ctx, index)` | Select on button `index`; returns 1 to close the dialog, 0 to leave it up until `rv_ui_pop` closes it, and 0 when it pushed or popped a screen itself. NULL: Select closes it |
| Menu | closes the dialog without calling `chosen` |

The core's own Reload/Later dialog for the music library is `rv_media_library_reload_offer`, see [Library reload](media.md#library-reload).

## Status screens

`RV_SCREEN_STATUS` shows Apple's disk-mode Connected layout: an icon, a large line, and a small line or a value bar. Set `.bitmap` to a colour bitmap asset (no `kind`) of at most 128 by 128, or `.status.stock_icon` to a stock bitmap id. The bitmap sits where the stock Connected icon does: a 94 by 101 bitmap with a 94-pixel disc from row 7 lines up with the disk-mode screen's disc. For a Settings icon mask or a larger bitmap the screen shows `.status.stock_icon`, or no icon without one. The first line is required. Use `.status.message_text` and `.status.detail_text` for dynamic text.

The optional `.status.bar(ctx, &value, &maximum)` supplies the value bar. With a detail line, a zero maximum shows that line. Call `rv_ui_refresh` when the values change: the screen reads the lines and the bar then. With both a detail line and a bar, the core also asks `bar` every 250 ms. The `.status.input` callback gets wheel and button events, not `RV_INPUT_KIND_HOLD_SWITCH`, and consumes one by returning 1. Unconsumed events follow the system bindings, and a held Menu goes to the main menu.

By default the screen follows the Backlight setting and the iPod sleeps as on any screen. `.status.keep_awake` changes that. With `RV_KEEP_AWAKE_BACKLIGHT_ON` the backlight stays on and the iPod stays awake, as on the stock disk-mode screen. With `RV_KEEP_AWAKE_BACKLIGHT_SETTING` the iPod stays awake and the backlight follows the Backlight setting. With either value the iPod stays awake for as long as the screen is open, also while another screen covers it. The backlight stays on only while the screen is on top. A progress screen takes the same values in `.progress.keep_awake`, and a canvas in `.canvas.keep_awake`. On a page canvas `.canvas.keep_awake` does nothing: the page decides.

See [Status](../examples/status/main.c) for a wheel-controlled value.

## Progress screens

`RV_SCREEN_PROGRESS` shows Apple's sync spinner and `message` in the large font. Under it goes `detail` or, with a `bar` callback, a progress bar. `.progress.message_text` and `.progress.detail_text` give either as it is now.

- With both, `detail` shows while `bar` reports a maximum of 0.
- The bar replaces `detail` once the maximum is above 0.
- The core asks `bar(ctx, &value, &maximum)` every 250 ms while the screen shows, and on `rv_ui_refresh`. A worker only updates its counters.
- `message` and `detail` are read on every draw. `rv_ui_refresh` redraws them after a change.

| | |
|---|---|
| `bar` | NULL shows no bar; whether there is one is fixed when the screen is first built. It must not push or pop a screen |
| `.progress.keep_awake` | keeps the iPod awake while the screen is open, see [Status screens](#status-screens) |
| `.progress.cancel` | Menu's release; returns 1 to close the screen, 0 to leave it up until `rv_ui_pop`, and 0 when it pushed or popped a screen itself. NULL: Menu does nothing |
| other buttons | do nothing, so Previous, Next and Play-Pause leave playback alone while the screen shows |

The extension closes the screen with `rv_ui_pop` once the work is done.

## Canvases

A canvas draws with the `rv_gfx_` exports inside its draw callback. Outside it they draw nothing. There `rv_gfx_measure` and `rv_gfx_line_height` return 0. `rv_gfx_color`, `rv_gfx_mix`, `rv_gfx_stock_text` and `rv_gfx_stock_tint` work anywhere.

| Call | Draws or returns |
|---|---|
| `rv_gfx_fill(&rect, color)` | a rectangle; an alpha below 0xff blends |
| `rv_gfx_selection_bar(&rect, radius)` | the selection bar across any rectangle, square for a `radius` of 0 |
| `rv_gfx_text`, `rv_gfx_text_in` | text in a stock font, at a point or on one line in a rectangle |
| `rv_gfx_measure`, `rv_gfx_line_height` | a text's width and a font's line height |
| `rv_gfx_paragraph` | text wrapped at spaces; a word wider than the line breaks between characters, and `\n` starts a new line; returns the y below the last line |
| `rv_gfx_row` | a list row, `RV_GFX_ROW_HEIGHT` tall |
| `rv_gfx_asset` | a bitmap asset |
| `rv_gfx_bitmap` | a BMap the extension made or holds |
| `rv_gfx_mask` | a coverage mask in a colour |
| `rv_gfx_bitmap_rows`, `rv_gfx_bitmap_rows_blend` | the top rows of a BMap, the second at an opacity |
| `rv_gfx_bitmap_tile` | a BMap repeated across a width |
| `rv_gfx_about_top` | the top of Settings > About, at `RV_GFX_ABOUT_TOP_Y` where stock has it |
| `rv_gfx_title_bar(&bar)` | Apple's title bar on a full-screen canvas, see [Title bar](#title-bar) |
| `rv_gfx_clip()` | the part of the canvas this draw covers |
| `rv_gfx_read(&rect, pixels)` | copies what the draw has painted in a rectangle, as RGB565. Returns `RV_BAD_CONTEXT` outside a draw and `RV_BAD_ARGUMENT` for a rectangle outside `rv_gfx_clip` |
| `rv_gfx_color(role)`, `rv_gfx_mix(from, to, weight)` | a colour role, and a mix between two colours |
| `rv_gfx_stock_text(color)` | the colour a stock label drawn in `color` takes in the current look |
| `rv_gfx_stock_tint(color)` | the same for a Settings icon mask |

Fonts are `RV_FONT_TITLE` (the title bar's), `RV_FONT_TEXT` (the text pages') and `RV_FONT_LARGE` (the preview pane's large caption). `rv_gfx_text_in` aligns by `RV_ALIGN_LEFT`, `RV_ALIGN_CENTER` or `RV_ALIGN_RIGHT`.

`rv_ui_look_set` replaces the colour roles for every canvas. A theme and an [interface](interface.md#colours) may each set them. The interface's show while it has some. The `RV_COLOR_ROLE_SELECTION_*` roles are the selection bar's top line, gradient and bottom line. Fixed colours stay as given.

A theme can round the selection bar in lists. `rv_ui_selection_shape` returns the corner radius, the gap to the screen's edges and the extra text padding. A page that places its rows by these values passes the radius to `rv_gfx_selection_bar`. `rv_gfx_row` stays square. `rv_ui_selection_padding(radius)` gives the padding for a radius of your own. `rv_ui_look_set` sets the shape together with the colours. The call tells other pages about the shape. The extension changes Apple's lists itself.

The [canvas kit](canvas.md) adds palettes, plots, value cells and [computed pictures](canvas.md#pictures).

The core paints a canvas's background over the whole screen before each draw. The draw callback gets the area below the title bar, with y = 0 at its top. On a full-screen canvas it gets the whole screen. The callback may run up to three times for one redraw. `rv_gfx_clip()` gives the part each call covers.

- The background is a colour role, the background of Settings > About as the theme draws it, or a bitmap asset on `RV_COLOR_ROLE_BACKGROUND`.
- A bitmap background has its top left at the screen's. A full-screen bitmap is 320 x 240.
- The bitmap stays decoded while the screen is open and while it closes.

Input is wheel and key events. A `struct rv_input` has `kind` (`RV_INPUT_KIND_WHEEL`, `_PRESS`, `_RELEASE`, `_HOLD_SWITCH`, `_LONG_PRESS`), `button` (`RV_BUTTON_CENTER`, `_MENU`, `_PREVIOUS`, `_NEXT`, `_PLAY`) and `delta` (signed wheel steps; for `RV_INPUT_KIND_HOLD_SWITCH`, 1 when the switch locked). A long press of Menu goes to the system unless the canvas has [`.canvas.menu_long_press`](#held-menu). `RV_INPUT_KIND_LONG_PRESS` arrives after a key is held for half a second, with no release after it. `RV_INPUT_KIND_HOLD_SWITCH` arrives when the hold switch moves, also while an Apple screen covers the canvas. [`rv_canvas_step`](canvas.md#input) moves the selection of a canvas. It plays the click wheel sound. The input callback returns 1 for a consumed event. A release goes where its press went, whatever the callback returns. The release of Menu always arrives.

A headphone remote has buttons of its own. `RV_BUTTON_VOLUME_UP` and `RV_BUTTON_VOLUME_DOWN` are its volume keys, and those of an accessory. `RV_BUTTON_REMOTE_CENTER` is its centre button. A volume key the callback leaves moves the iPod's volume. A centre button event it leaves controls the iPod's player.

A click of the centre button arrives as `RV_INPUT_KIND_PRESS` and then `RV_INPUT_KIND_RELEASE`. Act on the release. Two clicks arrive as `RV_INPUT_KIND_DOUBLE_CLICK`, three as `RV_INPUT_KIND_TRIPLE_CLICK`, and two clicks with the second held as `RV_INPUT_KIND_DOUBLE_CLICK_HOLD`. The callback's return value counts for each of the centre button's events, its release too.

`Clicker_PlayClick()` plays the click wheel sound. It is silent when Settings > Clicker is Off. [`rv_button_down`](media.md) tells whether a button is still down.

`rv_ui_invalidate(self, &rect)` redraws part of the canvas, NULL all of it.

An animated canvas moves its state in `.canvas.tick` and invalidates what changed:

```c
static void tick(const struct rv_context *ctx, uint32_t elapsed_ms)
{
    (void)ctx;
    running_ms += elapsed_ms;
    angle = running_ms * DEGREES_PER_SECOND / 1000 % 360;
    rv_ui_invalidate(self, &dial);
}

RV_SCREEN_CANVAS("dial", RV_TEXT(dial), draw, input,
                 .canvas.tick = tick, .canvas.tick_ms = 40),
```

- `elapsed_ms` counts from the last tick. The first tick after `.settled` or `.canvas.uncovered` counts from that moment. After sleep, timing restarts when the runtime sees the display back on. The first tick follows one `tick_ms` period later and excludes time asleep.
- Ticks stop while another screen covers the canvas. `rv_timer_start` timers keep running. Ticks run with the backlight off. They wait while the display is off, as when the iPod sleeps.
- `.canvas.covered` and `.canvas.uncovered` run inside the push or pop of the other screen. They must leave screens alone: no `rv_ui_push`, `rv_ui_pop` or `rv_ui_close` there.
- Set `tick_ms` in whole milliseconds (1–65535, or 0 to disable ticks). This is a minimum interval. Drawing and other UI work can delay ticks. Use `elapsed_ms` to advance animations and invalidate only the area that changed.
- `rv_ui_tick_set(self, ms)` changes `tick_ms` of the canvas in front. 0 stops the tick. Start it when an animation begins and stop it when nothing moves, to save battery. `elapsed_ms` counts from the call. The value lasts until the canvas closes.
- Apple's main loop gives up to 30 ticks a second. For up to 60, set `tick_ms = 16` and list the capability `smooth-motion` in the manifest. The extension's page in Settings > Extensions then has a Smooth Motion switch, off at first. The fast rhythm runs while the canvas is in front, the switch is on and the backlight is on. It needs Dynamic Frame Rate and uses more battery.

### Wheel motion

`input` gets whole steps of the wheel. With `.canvas.wheel_motion = 1` it gets every wheel event.

- `delta` counts whole steps and can be 0.
- `motion` counts how far the finger moved since the last event, 96 for a full turn.
- `touched` is 1 while a finger is on the wheel. An event with `motion` 0 tells of a finger that came down or lifted.
- The Smooth Motion switch concerns ticks. It does not change these events.

### Held Menu

With `.canvas.menu_long_press = 1` a held Menu arrives in `input` as `RV_INPUT_KIND_LONG_PRESS` after half a second.

- Return 1 to keep it, 0 to go to the Main menu.
- Menu held for one and a half seconds goes to the Main menu from every canvas, also from one the long press opened.
- No release follows a long press.

Wheel motion and held Menu on a canvas follow RenewOS by Gabe Chantayan.

### Title bar

A full-screen canvas has no title bar. `rv_gfx_title_bar` draws one like Apple's at its top.

```c
rv_gfx_title_bar(&(struct rv_title_bar){
    .size = sizeof(struct rv_title_bar),
    .title = "Library",
    .width = 160, /* 320 for the whole screen */
    .align = RV_ALIGN_LEFT,
    .style = RV_TITLE_BAR_LIGHT,
    .play_state = 1,
    .battery = 1,
});
```

- `RV_TITLE_BAR_LIGHT` is the bar of Apple's menus. `RV_TITLE_BAR_DARK` is the black bar of Cover Flow. A theme changes both.
- The bar is 20 pixels high. Apple's black one is 24 and slightly see-through. Call `rv_gfx_title_bar` after drawing what lies under it.
- `start` and `end` give the bar a background of your own, from top to bottom. `text` colours the title. The style then picks the pictures for a light or a dark background.
- `play_state` shows play or pause, and the lock while Hold is on. `battery` shows the battery.
- A title that is too long ends in an ellipsis. A centred title moves aside when the pictures need the room.
- The black bar shows the lock at its left edge when the title is centred, as Apple's does.
- The core redraws the bar when one of its pictures changes. The draw callback runs again for the bar's rows.

`rv_battery_get` gives the battery percentage and the charger for a bar you draw yourself. The event [`battery`](events.md) tells you when they change. `rv_player_get` gives the play state. The battery picture of the title bar has Apple's 22 steps.

## Timers

`rv_timer_start(self, ms, callback, arg)`, called on the UI task, calls `callback(arg)` once on the UI task after `ms`. `rv_timer_repeat(self, ms, callback, arg)` calls it every `ms`. Both return NULL when the heap is full.

- A timer of `rv_timer_repeat` waits [while the screen is dark](events.md#in-the-dark). It starts again with a full period when the backlight turns on. With the capability `background` it runs in the dark too.
- A timer of `rv_timer_start` runs in the dark.
- `rv_timer_stop(self, &timer)` stops a timer the extension keeps and sets the variable to NULL.
- A timer of `rv_timer_start` ends by itself once it fired. Its handle is stale after that, and stopping it may stop a newer timer of the extension. Its callback clears the stored handle first.
- The core stops a module's timers before the module unloads.

`rv_ui_post(self, callback, arg)` calls `callback(arg)` once on the UI task, soon after the call. Accessory, USB and PCM callbacks run on other tasks, and screens, the player and timers belong to the UI task. Such a callback posts the work.

- Call it on any task. An interrupt handler and code between `rv_irq_save` and `rv_irq_restore` leave it out, because it takes Apple's timer locks.
- The core queues up to 8 calls for all extensions and runs them in order. It returns `RV_NO_MEMORY` when the queue is full.
- A `callback` and `arg` pair that already waits takes no second place, and the call returns `RV_OK`. A callback that posts for every packet takes one place.
- `callback` may call any UI-task service and may post again. A call it posts runs after the ones that already wait.
- The core drops the waiting calls whose `callback` or `arg` lies in a module that unloads.

## Resource ids

Screens and entries are limited by the heap. `rv_resource_text` and `rv_resource_bmap` each take one of the extension's 4,096 resource ids. They return 0 once those run out. Memory from `rv_alloc` counts against the extension and shows in Settings > Extensions. `rv_alloc` and `rv_free` work on any task. They take the heap's blocking lock, so an interrupt handler and code between `rv_irq_save` and `rv_irq_restore` leave them out. A block that holds colour roles, an asset provider or the text of a reload offer is freed on the UI task. `rv_heap_free_bytes()` returns the bytes free on the Apple heap across all its free blocks. The largest single block may be smaller.
