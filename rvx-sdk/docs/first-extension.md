# Your first extension

An extension is a folder that builds into one `.rvx` file. It declares its rows, screens and settings in tables. RepriseOS draws them and calls your functions for what changes.

You need Python 3.11 or newer, GNU Make and the Rockbox ARM GCC 9.5.0 toolchain (`arm-elf-eabi-gcc`) on your PATH. Rockbox's `tools/rockboxdev.sh` builds that toolchain. The SDK is the file `repriseos-rvx-sdk-….tar.gz` of a [RepriseOS release](https://github.com/RepriseOS/repriseos/releases). The iPod needs RepriseOS. You need no iPod knowledge. [Words](words.md) explains the terms of these pages.

## Hello

Hello adds a row to Settings that opens a page of text. The folder is [examples/hello](../examples/hello).

`manifest.toml` names the extension. [Manifest](manifest.md) lists every key.

```toml
id = "hello"
name = "Hello"
description = "Adds a Hello page to Settings."
version = "0.1.0"
author = "Your Name"
license = "GPL-3.0-only"
repository = "https://github.com/you/hello"
api = "3.0"                 # the oldest core API major.minor the extension runs on
category = "other"           # where Settings > Extensions lists it
```

`credits.toml` names who holds the extension's work. [Credits](credits.md) shows how to credit outside works.

```toml
[package]
copyright = ["2026 Your Name"]
```

`Makefile` names the source files:

```make
main_SOURCES := main.c
include $(or $(SDK),$(error set SDK to the unpacked RepriseOS RVX SDK))/rv.mk
```

`translations/en.toml` holds the texts the user sees, one key per text. [Translations](translations.md) adds other languages.

```toml
hello = "Hello"
says_hello = "Says Hello"
about = "Hello from an extension."
```

`main.c` declares a screen and the row that opens it. `RV_TEXT(hello)` is the text with the key `hello`. The row opens the screen with the id `"about"`.

```c
#include "rv_api.h"
#include "rv_menus.h"
#include "rv_ui.h"

static const rv_text_id about[] = {RV_TEXT(about)};

static const struct rv_screen screens[] = {
    RV_SCREEN_TEXT("about", RV_TEXT(hello), about),
};

static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_SETTINGS, 0, RV_ROW_PUSH(RV_TEXT(hello), "about"),
                  .pane = RV_PANE(.caption = RV_TEXT(says_hello))),
};

RV_EXTENSION(RV_SCREENS(screens), RV_ENTRIES(entries));
```

- The 0 in `RV_MENU_ENTRY` puts the row at the menu's usual place for extensions, in Settings after Legal. [Menu placement](menus.md) shows how to put it after another row.
- The pane is the right half of Settings. It shows the caption while the row is highlighted.
- `RV_EXTENSION` takes the tables and callbacks of the extension. [Modules](modules.md#descriptor) lists them all.

Build it:

```sh
make SDK=/path/to/rvx-sdk
```

`rvx-pack` checks the tables. It stops with a message for a row that opens an unknown screen or a setting that no table declares.

## Try it

**On an iPod.** Copy `build/hello.rvx` to `/Reprise/Extensions/`, restart the iPod and open **Settings → Hello**.

**On a computer.** The [RepriseOS emulator](https://github.com/RepriseOS/emulator) runs RepriseOS with your extension in a window. It needs firmware files from your own iPod and a disk image. Its README shows how to make both. Copy the `.rvx` to `/Reprise/Extensions/` in the image. Test sound, power use and timing on an iPod.

**When it does not start.** Settings > Extensions shows whether it needs a newer RepriseOS, lacks a library or conflicts with another extension. "Failed" stands for everything else. Once it runs, it can write lines to a [log file](logging.md).

## A setting, a song and an event

Current Song adds a screen with the title and artist of the song that plays. A switch hides the artist. The folder is [examples/current-song](../examples/current-song).

Two things are new in `manifest.toml`:

```toml
capabilities = ["player"]    # the packer prints the right list when it differs

[[module]]
name = "main"
trigger = "always"
events = ["song"]            # calls `event` when another song plays
```

`[[module]]` describes one part of the extension. An extension without the table has the one module `main`.

**The setting.** The number is the setting's name in the saved settings. Keep it in later versions. The last argument is the value before the user changes it.

```c
enum { KEY_SHOW_ARTIST = 1 };

static const struct rv_setting settings[] = {
    RV_SETTING_BOOL(KEY_SHOW_ARTIST, RV_TEXT(show_artist), 1),
};
```

A row with `RV_ROW_SETTING` shows the switch and changes it. RepriseOS saves the value.

**The song.** `rv_player_item(-1, &item)` gives the song that plays. `rv_media_item_text` copies one of its texts.

```c
static char title[128], artist[128];

static void read_song(void)
{
    struct rv_media_item item;
    title[0] = artist[0] = 0;
    if (rv_player_item(-1, &item) != RV_OK)
        return;
    rv_media_item_text(&item, RV_MEDIA_TEXT_TITLE, title, sizeof title);
    rv_media_item_text(&item, RV_MEDIA_TEXT_ARTIST, artist, sizeof artist);
}
```

**The rows.** A row can ask a function for its text. `available` answers for each row whether it shows.

```c
static const struct rv_row rows[] = {
    [ROW_TITLE] = RV_ROW_INFO(0, title_text),
    [ROW_ARTIST] = RV_ROW_INFO(0, artist_text),
    [ROW_SWITCH] = RV_ROW_SETTING(RV_TEXT(show_artist), KEY_SHOW_ARTIST),
};

static int available(const struct rv_context *ctx, uint32_t row)
{
    return row != ROW_ARTIST || (artist[0] && rv_setting_int_get(ctx->self, KEY_SHOW_ARTIST));
}

static const struct rv_screen screens[] = {
    RV_SCREEN_LIST("song", RV_TEXT(current_song), rows, .list.available = available),
};
```

**The changes.** RepriseOS asks the row functions when the screen opens and after `rv_ui_refresh`.

```c
static void event(uint32_t event, uint32_t value)
{
    (void)event, (void)value;
    read_song();
    rv_ui_refresh(rv_self, "song");
}

RV_EXTENSION(RV_SETTINGS(settings), RV_SCREENS(screens), RV_ENTRIES(entries), .event = event,
             .setting_changed = setting_changed, .ready = ready);
```

- `event` runs when another song plays.
- `setting_changed` runs after the user changed the switch. It also runs once at the start, before `ready`, and after Reset All Settings.
- `ready` runs once when the iPod has started. The player exists from then on.

## The handle

`rv_self` is your extension. `RV_EXTENSION` defines it, and every file of the module can use it. Screen and row functions also get it as `ctx->self`.

- A call that changes or owns something takes the handle: settings, screens, timers, files, memory, the player's controls.
- A call that only reads the iPod takes none: `rv_player_get`, `rv_alarm_get`, `rv_battery_get`.

## Next

- [User interface](ui.md): all kinds of rows and screens
- [Settings](settings.md): choices, sliders and numbers
- [Player and queue](player.md) and [Media items](media.md): music
- [Events](events.md): what else can tell you about a change
- The [extensions of RepriseOS](https://github.com/RepriseOS/extensions): larger examples
