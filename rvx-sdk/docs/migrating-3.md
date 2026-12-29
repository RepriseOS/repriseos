# Moving to 3.0

This page is for the author of an extension built with SDK 2.x. Work through it from top to bottom. The compiler names most of the calls to change. Look them up in [Names](#names). It does not report the changes marked "no compiler error".

## Every extension

1. Replace the whole SDK folder. `rv.mk` and the packer need the new files beside them.
2. Set `api = "3.0"` in `manifest.toml`. The packer refuses a 2.x number.
3. Raise the `version` of the extension.
4. Define the descriptor with `RV_DESCRIPTOR`, see [The descriptor](#the-descriptor).
5. Build. Change the names the compiler reports.
6. Add `capabilities` when the packer asks for them, see below.
7. Go through [Changes that need thought](#changes-that-need-thought).
8. Copy the new `.rvx` to `/Reprise/Extensions/`. RepriseOS reads extensions from no other folder.

RepriseOS with API 3.0 does not start a package of SDK 2.x. Settings > Extensions lists it as Incompatible.

### Capabilities

The manifest lists what the extension uses of the iPod:

```toml
api = "3.0"
capabilities = ["player", "background"]
```

The packer compares the list with the calls in the code. It stops when they differ and prints the right list. Leave the key out when the extension uses none.

[Capabilities](manifest.md#capabilities) lists them all. The packer cannot see `background` and `smooth-motion` in the code. Add those yourself. Add `background` when a timer that repeats has to run while the screen is dark.

### The descriptor

`RV_DESCRIPTOR` defines the variable and fills in the sizes. Use it once in every module that returns a descriptor. The entry returns `&extension`.

```c
/* 2.x */
static const struct rv_descriptor extension = {
    .size = sizeof extension,
    RV_HOOKS(hooks),
    .unload = unload,
};

/* 3.0 */
RV_DESCRIPTOR(extension, RV_HOOKS(hooks), .unload = unload);
```

An entry that only stores the handle can go. `RV_EXTENSION(RV_HOOKS(hooks), .unload = unload);` writes the descriptor and the entry and defines the handle as `rv_self`.

`rvx-pack` stops at a mistake in a constant table, such as a row that opens an unknown screen or names an undeclared setting. The message names the screen and the row.

### Optional functions

Every function `core.toml` marks with `since = "3.0"` is always there. Call it directly. Remove `RV_OPTIONAL` around it, tests against NULL and the parentheses around its name. The compiler reports a test against a function that is always there.

```c
/* 2.x */
int rows = RV_OPTIONAL(rv_alarm_count, 0);

/* 3.0 */
int rows = rv_alarm_count();
```

`RV_OPTIONAL` stays for the functions of a library under `optional`.

### The library `reprise`

`optional = ["reprise"]` works as in 2.x. Keep it when the extension can do without the library, and keep `RV_OPTIONAL` around the calls. The extension then also starts on a core that lacks `reprise`.

List it as `required` when the extension is of no use without it. Call its functions directly then.

```toml
[libraries]
required = ["reprise"]
```

Remove the entry when `reprise_legacy_preference` was the only function you called.

## Names

Replace the name on the left with the one on the right. The arguments are the same unless the table shows others.

### Settings, timers, assets, texts and logs (`rv_api.h`)

| 2.x | 3.0 |
|---|---|
| `rv_setting_get_int` | `rv_setting_int_get` |
| `rv_setting_set_int` | `rv_setting_int_set` |
| `RV_SETTING_LABELLED_SCREEN` | `RV_SETTING_LABELLED`, `RV_SETTING_CHOICE`, `RV_SETTING_SLIDER` or `RV_SETTING_MULTI_CHOICE`. For a `maximum` of your own write the fields of `struct rv_setting` |
| `RV_SETTING_MULTI` | `RV_SETTING_MULTI_CHOICE` |
| `RV_TEXT_STOCK(key)` | `RV_TEXT_CORE(key)` |
| `rv_timer_cancel` | `rv_timer_stop`, see [Timers](#timers) |
| `rv_asset_set_provider` | `rv_asset_provider_set` |
| `rv_resource_string` | `rv_resource_text`. It takes a text id such as `RV_TEXT(title)` |
| `rv_media_library_step` | `rv_media_library_step_set` |
| `rv_log` | `rv_log_write`, see [Log lines](#log-lines) |
| `RV_LOG_DEBUG` | `RV_LOG_LEVEL_DEBUG` |
| `RV_LOG_INFO` | `RV_LOG_LEVEL_INFO` |
| `RV_LOG_WARN` | `RV_LOG_LEVEL_WARN` |
| `RV_LOG_ERROR` | `RV_LOG_LEVEL_ERROR` |

### Files (`rv_api.h`)

The place of a file is part of its name. See [Files](#files).

| 2.x | 3.0 |
|---|---|
| `rv_asset_open(self, "song", &file)` | `rv_file_open(self, "asset:song", RV_FILE_READ, &file)` |
| `rv_content_open(self, "Themes/a.rvt", &file)` | `rv_file_open(self, "content:Themes/a.rvt", RV_FILE_READ, &file)` |
| `rv_firmware_open(self, &file)` | `rv_file_open(self, "firmware:", RV_FILE_READ, &file)` |
| `rv_file_open_path(self, path, &file)` | `rv_file_open(self, name, RV_FILE_READ, &file)`. `name` is the path with a `/` in front |
| `rv_cache_open(self, "a.bin", mode, &file)` | `rv_file_open(self, "cache:a.bin", mode, &file)` |
| `rv_cache_delete(self, "a.bin")` | `rv_file_delete(self, "cache:a.bin")` |
| `rv_cache_list(self, "covers", each, arg)` | `rv_file_list(self, "cache:covers", each, arg)`. `each` returns an `int` |
| `rv_folder_list(self, "presets", each, arg)` | `rv_file_list(self, "presets", each, arg)`. `each` returns an `int` |
| `rv_content_list(self, "Themes", each, arg)` | `rv_file_list(self, "content:Themes", each, arg)`. `each` returns an `int` |
| `rv_file_read_async` | `rv_file_async`, see [Reading off the UI task](#reading-off-the-ui-task) |

### Drawing and input (`rv_api.h`)

| 2.x | 3.0 |
|---|---|
| `rv_gfx_selection(&rect)` | `rv_gfx_selection_bar(&rect, radius)` with the `radius` of `rv_ui_selection_shape` |
| `rv_gfx_bar(&rect)` | `rv_gfx_selection_bar(&rect, 0)` |
| `rv_gfx_bitmap(x, y, asset)` | `rv_gfx_asset(x, y, asset)`. The compiler reports an asset given to `rv_gfx_bitmap` |
| `rv_gfx_bmap(x, y, bmap)` | `rv_gfx_bitmap(x, y, bmap)` |
| `rv_gfx_bmap_rows(x, y, mask, rows, tint)` of a mask | `rv_gfx_mask(x, y, mask, tint)`. It draws every row |
| `rv_gfx_bmap_rows(x, y, bmap, rows, 0)` of a picture | `rv_gfx_bitmap_rows(x, y, bmap, rows)` |
| `rv_gfx_bmap_rows_blend` | `rv_gfx_bitmap_rows_blend` |
| `rv_gfx_bmap_tile` | `rv_gfx_bitmap_tile` |
| `rv_ui_select` | `rv_ui_highlight` |
| `rv_ui_set_colors` | `rv_ui_look_set`, see [Colours and the selection bar](#colours-and-the-selection-bar) |
| `rv_ui_set_selection_shape` | `rv_ui_look_set` |
| `RV_COLOR_BACKGROUND` | `RV_COLOR_ROLE_BACKGROUND` |
| `RV_COLOR_TEXT` | `RV_COLOR_ROLE_TEXT` |
| `RV_COLOR_HIGHLIGHT` | `RV_COLOR_ROLE_HIGHLIGHT` |
| `RV_COLOR_HIGHLIGHT_TEXT` | `RV_COLOR_ROLE_HIGHLIGHT_TEXT` |
| `RV_COLOR_DIM` | `RV_COLOR_ROLE_DIM` |
| `RV_COLOR_PARAGRAPH` | `RV_COLOR_ROLE_PARAGRAPH` |
| `RV_COLOR_ACCENT_TEXT` | `RV_COLOR_ROLE_ACCENT_TEXT` |
| `RV_COLOR_ACCENT_WASH` | `RV_COLOR_ROLE_ACCENT_WASH` |
| `RV_COLOR_SELECTION_TOP_LINE` | `RV_COLOR_ROLE_SELECTION_TOP_LINE` |
| `RV_COLOR_SELECTION_START` | `RV_COLOR_ROLE_SELECTION_START` |
| `RV_COLOR_SELECTION_END` | `RV_COLOR_ROLE_SELECTION_END` |
| `RV_COLOR_SELECTION_BOTTOM_LINE` | `RV_COLOR_ROLE_SELECTION_BOTTOM_LINE` |
| `RV_COLOR_FILL` | `RV_COLOR_ROLE_FILL` |
| `RV_COLOR_SEPARATOR` | `RV_COLOR_ROLE_SEPARATOR` |
| `RV_INPUT_WHEEL` | `RV_INPUT_KIND_WHEEL` |
| `RV_INPUT_PRESS` | `RV_INPUT_KIND_PRESS` |
| `RV_INPUT_RELEASE` | `RV_INPUT_KIND_RELEASE` |
| `RV_INPUT_HOLD` | `RV_INPUT_KIND_HOLD_SWITCH` |
| `RV_INPUT_LONG_PRESS` | `RV_INPUT_KIND_LONG_PRESS` |
| `RV_INPUT_DOUBLE_CLICK` | `RV_INPUT_KIND_DOUBLE_CLICK` |
| `RV_INPUT_TRIPLE_CLICK` | `RV_INPUT_KIND_TRIPLE_CLICK` |
| `RV_INPUT_DOUBLE_CLICK_HOLD` | `RV_INPUT_KIND_DOUBLE_CLICK_HOLD` |

### Calls that take the handle

These calls take the extension's handle first.

| 2.x | 3.0 |
|---|---|
| `rv_setting_flush()` | `rv_setting_flush(self)`. It returns `RV_DISK_ERROR` when a setting is still unwritten |
| `rv_stock_setting_set(setting, value)` | `rv_stock_setting_set(self, setting, value)` |
| `rv_stock_menu_item_set(item, shown)` | `rv_stock_menu_item_set(self, item, shown)` |
| `rv_stock_date_time_set(&now)` | `rv_stock_date_time_set(self, &now)` |
| `rv_alarm_add(&alarm, &index)` | `rv_alarm_add(self, &alarm, &index)` |
| `rv_alarm_set(index, &alarm)` | `rv_alarm_set(self, index, &alarm)` |
| `rv_alarm_remove(index)` | `rv_alarm_remove(self, index)` |
| `rv_sleep_timer_set(choice)` | `rv_sleep_timer_set(self, choice)` |

### Fields

| 2.x | 3.0 |
|---|---|
| `ctx->item` of `struct rv_context` | `ctx->selection`, see [What a context menu opened on](#what-a-context-menu-opened-on) |
| `.struct_size` of the USB, accessory and PCM structs | `.size` |
| `.menus_high` of `struct rv_menu_entry` | `.menus` holds every menu. `RV_MENU_BIT` gives a `uint32_t` |

### Settings (`rv_api.h`, `rv_ui.h`)

| 2.x | 3.0 |
|---|---|
| `uint32_t value` of `.available`, `.label_text` and `.caption_text` of a setting | `int32_t value` |
| `RV_SCREEN_SLIDER(id, title, key, labels)` | `RV_SCREEN_SLIDER(id, title, key)`. The setting gives the labels: declare it with `RV_SETTING_SLIDER`, `RV_SETTING_LABELLED` or `RV_SETTING_RANGE` |

### Media (`rv_media.h`, `rv_api.h`)

| 2.x | 3.0 |
|---|---|
| `rv_item_valid` | `rv_media_item_valid` |
| `rv_item_same` | `rv_media_item_same` |
| `rv_item_value` | `rv_media_item_value` |
| `rv_item_text` | `rv_media_item_text` copies a text, see [Media items](#media-items). `rv_media_item_native_text` is the old call |
| `rv_model_item` | `rv_media_model_item` |
| `rv_media_list_menu` | `rv_media_menu_open`, see [Rows of Apple's lists](#rows-of-apples-lists) |
| `rv_media_list_select` | `rv_media_row_select` |

### Canvas kit (`rv_canvas.h`)

| 2.x | 3.0 |
|---|---|
| `enum rv_canvas_color` | `uint8_t` with a `RV_COLOR_ROLE_` value or `RV_CANVAS_COLOR_ZERO` |
| `RV_CANVAS_BACKGROUND` | `RV_COLOR_ROLE_BACKGROUND` |
| `RV_CANVAS_ACCENT` | `RV_COLOR_ROLE_ACCENT_TEXT` |
| `RV_CANVAS_ACCENT_WASH` | `RV_COLOR_ROLE_ACCENT_WASH` |
| `RV_CANVAS_TEXT` | `RV_COLOR_ROLE_TEXT` |
| `RV_CANVAS_ON_BAR` | `RV_COLOR_ROLE_HIGHLIGHT_TEXT` |
| `RV_CANVAS_PARAGRAPH` | `RV_COLOR_ROLE_PARAGRAPH` |
| `RV_CANVAS_DIM` | `RV_COLOR_ROLE_DIM` |
| `RV_CANVAS_SEPARATOR` | `RV_COLOR_ROLE_SEPARATOR` |
| `RV_CANVAS_FILL` | `RV_COLOR_ROLE_FILL` |
| `RV_CANVAS_ZERO` | `RV_CANVAS_COLOR_ZERO` |
| `RV_CELL_IDLE` | `RV_CELL_STATE_IDLE` |
| `RV_CELL_SELECTED` | `RV_CELL_STATE_SELECTED` |
| `RV_CELL_EDITING` | `RV_CELL_STATE_EDITING` |
| `RV_CELL_MUTED` | `RV_CELL_STATE_MUTED` |
| `RV_EDITOR_IGNORED` | `RV_EDITOR_EVENT_IGNORED` |
| `RV_EDITOR_CONSUMED` | `RV_EDITOR_EVENT_CONSUMED` |
| `RV_EDITOR_WHEEL` | `RV_EDITOR_EVENT_WHEEL` |
| `RV_EDITOR_DEEPER` | `RV_EDITOR_EVENT_DEEPER` |
| `RV_EDITOR_BACK` | `RV_EDITOR_EVENT_BACK` |
| `RV_EDITOR_RESET` | `RV_EDITOR_EVENT_RESET` |

### USB (`rv_usb.h`)

| 2.x | 3.0 |
|---|---|
| `rv_usb_hold_disk` | `rv_usb_disk_hold` |
| `RV_USB_COMPUTER` | `RV_USB_EVENT_COMPUTER` |
| `RV_USB_DISCONNECTED` | `RV_USB_EVENT_DISCONNECTED` |
| `RV_USB_DISK` | `RV_USB_MODE_DISK` |
| `RV_USB_CHARGE` | `RV_USB_MODE_CHARGE` |
| `RV_USB_FUNCTION` | `RV_USB_MODE_FUNCTION` |
| `RV_USB_FUNCTION_ACTIVE` | `RV_USB_FUNCTION_EVENT_ACTIVE` |
| `RV_USB_FUNCTION_ALTERNATE` | `RV_USB_FUNCTION_EVENT_ALTERNATE` |
| `RV_USB_FUNCTION_INACTIVE` | `RV_USB_FUNCTION_EVENT_INACTIVE` |
| `RV_USB_HAS_FUNCTION` | `RV_USB_CAPABILITY_FUNCTION` |
| `RV_USB_HAS_ISO_OUT` | `RV_USB_CAPABILITY_ISO_OUT` |
| `RV_USB_EP_02` | `RV_USB_ENDPOINT_02` |
| `RV_USB_EP_83` | `RV_USB_ENDPOINT_83` |

### Accessories (`rv_accessory.h`)

| 2.x | 3.0 |
|---|---|
| `rv_accessory_audio` | `rv_accessory_audio_set` |
| `rv_accessory_claim_tx` | `rv_accessory_tx_claim` |
| `rv_accessory_power` | `rv_accessory_power_set` |
| `RV_ACCESSORY_USB_HID` | `RV_ACCESSORY_TRANSPORT_USB_HID` |
| `RV_ACCESSORY_SERIAL` | `RV_ACCESSORY_TRANSPORT_SERIAL` |
| `RV_ACCESSORY_SERIAL_RAW` | `RV_ACCESSORY_TRANSPORT_SERIAL_RAW` |
| `RV_ACCESSORY_ACTIVE` | `RV_ACCESSORY_EVENT_ACTIVE` |
| `RV_ACCESSORY_INACTIVE` | `RV_ACCESSORY_EVENT_INACTIVE` |
| `RV_ACCESSORY_CLAIM_TX` | `RV_ACCESSORY_FLAG_CLAIM_TX` |
| `RV_ACCESSORY_USB_210` | `RV_ACCESSORY_FLAG_USB_210` |
| `RV_ACCESSORY_ACCESSORY_ONLY` | `RV_ACCESSORY_FLAG_ACCESSORY_ONLY` |
| `RV_ACCESSORY_SWITCH_ON_VENDOR` | `RV_ACCESSORY_FLAG_SWITCH_ON_VENDOR` |
| `RV_ACCESSORY_SERIAL_8N1` | `RV_ACCESSORY_SERIAL_FORMAT_8N1` |
| `RV_ACCESSORY_SERIAL_7_BITS` | `RV_ACCESSORY_SERIAL_FORMAT_7_BITS` |
| `RV_ACCESSORY_SERIAL_EVEN` | `RV_ACCESSORY_SERIAL_FORMAT_EVEN` |
| `RV_ACCESSORY_SERIAL_ODD` | `RV_ACCESSORY_SERIAL_FORMAT_ODD` |
| `RV_ACCESSORY_SERIAL_2_STOP` | `RV_ACCESSORY_SERIAL_FORMAT_2_STOP` |
| `RV_ACCESSORY_HAS_USB_HID` | `RV_ACCESSORY_CAPABILITY_USB_HID` |
| `RV_ACCESSORY_HAS_IDENTITY` | `RV_ACCESSORY_CAPABILITY_IDENTITY` |
| `RV_ACCESSORY_HAS_USB_210` | `RV_ACCESSORY_CAPABILITY_USB_210` |
| `RV_ACCESSORY_HAS_ACCESSORY_ONLY` | `RV_ACCESSORY_CAPABILITY_ACCESSORY_ONLY` |
| `RV_ACCESSORY_HAS_VENDOR_READS` | `RV_ACCESSORY_CAPABILITY_VENDOR_READS` |
| `RV_ACCESSORY_HAS_DIGITAL_AUDIO` | `RV_ACCESSORY_CAPABILITY_DIGITAL_AUDIO` |
| `RV_ACCESSORY_HAS_SERIAL` | `RV_ACCESSORY_CAPABILITY_SERIAL` |
| `RV_ACCESSORY_HAS_SERIAL_RAW` | `RV_ACCESSORY_CAPABILITY_SERIAL_RAW` |
| `RV_ACCESSORY_HAS_ACCESSORY_POWER` | `RV_ACCESSORY_CAPABILITY_ACCESSORY_POWER` |
| `RV_ACCESSORY_HAS_SWITCH_ON_VENDOR` | `RV_ACCESSORY_CAPABILITY_SWITCH_ON_VENDOR` |

### PCM output (`rv_pcm.h`)

| 2.x | 3.0 |
|---|---|
| `rv_pcm_rate` | `rv_pcm_rate_set` |
| `rv_pcm_volume` | `rv_pcm_volume_set` |
| `RV_PCM_OVER_PLAYER` | `RV_PCM_FLAG_OVER_PLAYER` |
| `RV_PCM_FOLLOW` | `RV_PCM_FLAG_FOLLOW` |

### Installed extensions (`reprise.h`)

| 2.x | 3.0 |
|---|---|
| `reprise_extension_set_logging` | `reprise_extension_logging_set` |
| `reprise_extension_set_startup` | `reprise_extension_startup_set` |
| `reprise_legacy_preference` | removed |
| `REPRISE_EXTENSION_RUNNING` | `REPRISE_EXTENSION_STATE_RUNNING` |
| `REPRISE_EXTENSION_CONFLICT` | `REPRISE_EXTENSION_STATE_CONFLICT` |
| `REPRISE_EXTENSION_NO_LIBRARY` | `REPRISE_EXTENSION_STATE_NO_LIBRARY` |
| `REPRISE_EXTENSION_LIBRARY_SYMBOL` | `REPRISE_EXTENSION_STATE_LIBRARY_SYMBOL` |
| `REPRISE_EXTENSION_NO_MEMORY` | `REPRISE_EXTENSION_STATE_NO_MEMORY` |
| `REPRISE_EXTENSION_SITE_MISMATCH` | `REPRISE_EXTENSION_STATE_SITE_MISMATCH` |
| `REPRISE_EXTENSION_FAILED` | `REPRISE_EXTENSION_STATE_FAILED` |
| `REPRISE_EXTENSION_CRASHED` | `REPRISE_EXTENSION_STATE_CRASHED` |
| `REPRISE_EXTENSION_INCOMPATIBLE` | `REPRISE_EXTENSION_STATE_INCOMPATIBLE` |
| `REPRISE_EXTENSION_TOO_NEW` | `REPRISE_EXTENSION_STATE_TOO_NEW` |
| `REPRISE_EXTENSION_UNREADABLE` | `REPRISE_EXTENSION_STATE_UNREADABLE` |
| `REPRISE_EXTENSION_DUPLICATE` | `REPRISE_EXTENSION_STATE_DUPLICATE` |
| `REPRISE_EXTENSION_DISABLED` | `REPRISE_EXTENSION_STATE_DISABLED` |
| `REPRISE_CATEGORY_NONE` | `REPRISE_EXTENSION_CATEGORY_NONE` |
| `REPRISE_CATEGORY_EFFECTS` | `REPRISE_EXTENSION_CATEGORY_EFFECTS` |
| `REPRISE_CATEGORY_MEDIA` | `REPRISE_EXTENSION_CATEGORY_MEDIA` |
| `REPRISE_CATEGORY_SYSTEM` | `REPRISE_EXTENSION_CATEGORY_SYSTEM` |
| `REPRISE_CATEGORY_OTHER` | `REPRISE_EXTENSION_CATEGORY_OTHER` |
| `REPRISE_CATEGORY_CODECS` | `REPRISE_EXTENSION_CATEGORY_CODECS` |
| `REPRISE_CATEGORY_DISPLAY` | `REPRISE_EXTENSION_CATEGORY_DISPLAY` |
| `REPRISE_KIND_EXTENSION` | `REPRISE_EXTENSION_KIND_EXTENSION` |
| `REPRISE_KIND_LIBRARY` | `REPRISE_EXTENSION_KIND_LIBRARY` |

### Debugging (`rv_debug.h`)

| 2.x | 3.0 |
|---|---|
| `rv_debug_set_enabled` | removed |
| `RV_TRACE_FLUSH_BEGIN` | `RV_TRACE_KIND_FLUSH_BEGIN` |
| `RV_TRACE_FLUSH_END` | `RV_TRACE_KIND_FLUSH_END` |
| `RV_TRACE_LOAD_BEGIN` | `RV_TRACE_KIND_LOAD_BEGIN` |
| `RV_TRACE_LOAD_END` | `RV_TRACE_KIND_LOAD_END` |
| `RV_TRACE_UNLOAD` | `RV_TRACE_KIND_UNLOAD` |
| `RV_TRACE_ASSET_BEGIN` | `RV_TRACE_KIND_ASSET_BEGIN` |
| `RV_TRACE_ASSET_END` | `RV_TRACE_KIND_ASSET_END` |
| `RV_TRACE_DECODE_BEGIN` | `RV_TRACE_KIND_DECODE_BEGIN` |
| `RV_TRACE_DECODE_END` | `RV_TRACE_KIND_DECODE_END` |

## Changes that need thought

### The start

No compiler error.

The module entry and the first `setting_changed` run before Apple's player, music library, settings and alarms exist. Until they do:

- The calls for them return `RV_NOT_READY`.
- `rv_alarm_count` returns 0.
- `rv_sleep_timer_minutes` returns -1.
- `rv_player_playing` returns 0.
- `rv_player_lock` returns NULL. Call `rv_player_unlock` only with a player.

Put such calls into `.ready`. It runs once, before the first menu opens. Only the main module has it.

```c
/* 2.x */
static void later(void *arg)
{
    (void)arg;
    read_alarms();
}

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    rv_timer_start(self, 1000, 0, later, NULL);
    return &extension;
}

/* 3.0 */
static void ready(void)
{
    read_alarms();
}

RV_DESCRIPTOR(extension, .ready = ready);
```

- `rv_ui_push`, `rv_media_library_reload` and `rv_media_library_reload_offer` return `RV_NOT_READY` in `ready`. Call them from a timer.
- A timer started in the module entry runs after `ready`.
- The first menu waits for `ready`. Do long work in a timer.

[The start](modules.md#the-start) lists what works from the beginning.

### Results that ask for another try

No compiler error. `RV_CONFLICT` means that a thing is in use, or that it changed after you read it. Two results took over its other meanings:

| Returns | Means | Do |
|---|---|---|
| `RV_NOT_READY` | the iPod starts, the library or a cover loads, a computer uses the disk, or a send queue is full | make the same call later |
| `RV_BAD_CONTEXT` | the call does not work from this callback | call it from another one |

- Search your code for `RV_CONFLICT`. Code that tries again on it checks for `RV_NOT_READY`.
- `rv_alarm_set` and `rv_alarm_remove` return `RV_READ_ONLY` for a calendar alarm.
- `rv_stock_setting_set` returns `RV_READ_ONLY` for the Volume Limit while the combination lock is set.
- `rv_cover_get` outside a draw callback and `rv_accessory_reconnect` in an accessory callback return `RV_BAD_CONTEXT`.
- The headers name the results of each call.

### Closing a screen

No compiler error.

A screen has two callbacks at its end. `closed` runs when the screen starts to leave. `released` runs last, up to 2 seconds later. The screen still draws between the two.

- Stop sound, timers and loading in `closed`.
- Free what the screen shows in `released`. Free `ctx->arg` there too.
- Move the code that frees memory from `closed` to `released`.
- `ctx->leaving` is 1 from `closed` on. Test it where a draw callback starts a timer or loads something.
- `ctx` keeps all its fields until `released` returns.
- `unload` frees the rest when the extension unloads with the screen open.

```c
/* 2.x */
static void closed(const struct rv_context *ctx)
{
    rv_timer_cancel(self, &blink);
    rv_free(self, ctx->arg);
}

/* 3.0 */
static void closed(const struct rv_context *ctx)
{
    (void)ctx;
    rv_timer_stop(self, &blink);
}

static void released(const struct rv_context *ctx)
{
    rv_free(self, ctx->arg);
}
```

Set `.released = released` beside `.closed` on the screen.

### Opening a screen

No compiler error.

- A screen you closed can wait under another one. `rv_ui_push` with its id ends it and opens a new one. The old one gets `closed` and `released`.
- Give each push an `arg` of its own. Free it in `released`.
- The first draw can come before `opened`. Allocate what it shows in [`prepare`](ui.md#preparing-a-screen).
- A row's `.data` reaches the screen it opens as `ctx->arg`. `arg` is NULL for a row without it.
- `released` runs once for each push that returned `RV_OK`. Free `arg` yourself after any other result.
- `rv_ui_push` returns `RV_NOT_READY` while the iPod is locked, over a lock screen and before the first screen is open. Try again later. It returns `RV_BAD_CONTEXT` in a draw callback.

```c
struct page *page = rv_alloc(self, sizeof *page);
if (page && rv_ui_push(self, "page", page) != RV_OK)
    rv_free(self, page);
```

### Timers

`rv_timer_start` runs its callback once. `rv_timer_repeat` runs it again and again. It waits [while the screen is dark](events.md#in-the-dark) unless the manifest lists `background`. `rv_timer_stop` takes the address of your variable and sets it to NULL. A variable that is NULL is fine.

```c
/* 2.x */
timer = rv_timer_start(self, 500, 1, tick, NULL);
rv_timer_start(self, 1000, 0, once, NULL);
rv_timer_cancel(self, &timer);

/* 3.0 */
timer = rv_timer_repeat(self, 500, tick, NULL);
rv_timer_start(self, 1000, once, NULL);
rv_timer_stop(self, &timer);
```

An event can tell the extension that the song, the queue, the clock or the power changed. A timer that asks for it is then not needed. See [Events](events.md).

### What a context menu opened on

`ctx->selection` stands for one item, or for the songs of an album or an artist. It is NULL outside a context menu.

```c
/* 2.x */
const void *item = ctx->item;

/* 3.0 */
const struct rv_media_item *item = ctx->selection ? ctx->selection->item : NULL;
```

On an album or artist `ctx->selection` is set and its `item` is NULL. Test `item` in a row that works on one song. `count` and `get` of the selection read the songs. See [Selections](media.md#selections).

`rv_player_play` and `rv_queue_insert` take the selection. See [Player and queue](player.md).

### Media items

`struct rv_media_item` holds an item. It needs no `MediaItem_InitFromRecord` before a call fills it and no `MediaItem_Destroy` after.

```c
/* 2.x */
uint32_t item[MediaItem_bytes / 4], text[NativeString_bytes / 4];
rv_player_current(player, rv_item(item));
const char *title = rv_item_text(item, MediaItem_title_method, (struct NativeString *)text);
/* ... */
NativeString_Destroy((struct NativeString *)text);
MediaItem_Destroy(rv_item(item));

/* 3.0 */
struct rv_media_item item;
char title[64];
rv_player_current(player, &item);
rv_media_item_text(&item, RV_MEDIA_TEXT_TITLE, title, sizeof title);
```

`rv_player_current` and `rv_media_model_item` take a `struct rv_media_item *`.

### Rows of Apple's lists

`rv_media_selection_model` makes a selection from the model of a list. The two calls take that selection and a row.

```c
/* 2.x */
rv_media_list_menu(self, RV_MEDIA_LIST_SONGS, model, row, title);
rv_media_list_select(self, RV_MEDIA_LIST_SONGS, model, row);

/* 3.0 */
struct rv_media_selection songs;
if (rv_media_selection_model(self, RV_MEDIA_LIST_SONGS, model, &songs) == RV_OK) {
    rv_media_menu_open(self, &songs, row, title);
    rv_media_row_select(self, &songs, row);
}
```

### Files

One set of calls opens every file. [Files](files.md) lists the places a name can start with.

**A track of the library.** `MediaItem_GetPath` gives a path without a separator in front. Put a `/` there. Make the buffer one byte longer.

```c
/* 2.x */
result = rv_file_open_path(self, path, &file);

/* 3.0 */
char name[258];
rv_format(name, sizeof name, "/%s", path);
result = rv_file_open(self, name, RV_FILE_READ, &file);
```

A name has at most 257 bytes. A name that starts with `/` does not reach `/Reprise`. Use the data folder or `content:` for files there.

**Listing a folder.** The callback returns 1 to go on and 0 to stop.

```c
/* 2.x */
static void each(const char *entry, int is_folder, void *arg)
{
    add(arg, entry);
}

/* 3.0 */
static int each(const char *entry, int is_folder, void *arg)
{
    add(arg, entry);
    return 1;
}
```

**Results.** No compiler error.

- `RV_NOT_FOUND` means that the file or a folder above it is missing.
- `RV_DISK_ERROR` means that the disk failed or is full.
- `RV_CONFLICT` means that the file is open elsewhere.
- `RV_READ_ONLY` comes from a write to a file opened for reading.

Check code that takes `RV_NOT_FOUND` for every failure.

**Disk mode.** No compiler error. RepriseOS closes the files on the disk when disk mode starts. A call on such a handle returns `RV_DISK_ERROR`. Close it and open the file again.

**Writing elsewhere on the disk.** `rv_file_open` with `RV_FILE_WRITE` writes to the paths the manifest lists. See [Writing outside the data folder](files.md#writing-outside-the-data-folder).

### Reading off the UI task

`rv_file_async` runs a function of yours on another task. That function reads the file. `done` then runs on the UI task with the function's result. Keep the number of bytes read in your own struct.

```c
/* 2.x */
static void header_in(void *arg, int result, uint32_t got)
{
    struct header *h = arg;
    use(h, result, got);
}

rv_file_read_async(self, h->file, h->bytes, sizeof h->bytes, header_in, h);

/* 3.0 */
static int header_get(void *arg)
{
    struct header *h = arg;
    return rv_file_read(self, h->file, h->bytes, sizeof h->bytes, &h->got);
}

static void header_in(void *arg, int result)
{
    struct header *h = arg;
    use(h, result, h->got);
}

rv_file_async(self, RV_FILE_WHEN_NOW, header_get, header_in, h);
```

- Call `rv_file_async_cancel(self, h)` before you close the file or free `h`. `rv_file_close` does not cancel the work.
- The function may open, seek and close files too.
- The module entry cannot start such work. Start it in `ready`.

[Work off the UI task](files.md#work-off-the-ui-task) lists what the function may call.

### Colours and the selection bar

One call sets the colours and the shape of the selection bar together. It needs the capability `look`. Each call replaces the whole look. Keep one struct and change its fields.

```c
/* 2.x */
rv_ui_set_colors(self, roles);
rv_ui_set_selection_shape(self, 6, 4);

/* 3.0 */
static struct rv_look look = {.size = sizeof look};

look.colors = roles;
look.radius = 6;
look.margin = 4;
rv_ui_look_set(self, &look);
```

`rv_ui_look_set(self, NULL)` gives up both. The core copies the struct. The colours must stay valid while they are set.

### Reading painted pixels

No compiler error.

`rv_gfx_read` returns `RV_OK` when it copied the pixels. `RV_OK` is 0.

```c
/* 2.x */
if (!rv_gfx_read(&rect, pixels))
    return;

/* 3.0 */
if (rv_gfx_read(&rect, pixels) != RV_OK)
    return;
```

### Buttons of a headphone remote

No compiler error.

Every canvas gets the buttons of a headphone remote in `input`: `RV_BUTTON_VOLUME_UP`, `RV_BUTTON_VOLUME_DOWN` and `RV_BUTTON_REMOTE_CENTER`. Return 0 for a button you do not use. The volume then changes and the centre button controls the player.

```c
/* 2.x */
if (event->kind == RV_INPUT_PRESS)
    return 1;

/* 3.0 */
if (event->kind == RV_INPUT_KIND_PRESS)
    return event->button == RV_BUTTON_CENTER;
```

### Numbers of constants

No compiler error.

Most enums start with a name for "none". Its number is 0. Many other names have another number in 3.0.

- Use the names. Do not write the numbers into code, files or settings.
- Set `.kind` in a screen, a row and a background you write by hand. Set `.mode` in a hook. The macros of `rv_ui.h` do it for you.
- A screen without `.kind` stops the extension from loading.
- `button` is `RV_BUTTON_NONE` in a wheel event.

```c
/* 2.x */
{.id = "home", .title = RV_TEXT(home), .list = {.rows = rows, .count = 3}},

/* 3.0 */
{.id = "home", .title = RV_TEXT(home), .kind = RV_SCREEN_KIND_LIST,
 .list = {.rows = rows, .count = 3}},
```

### Log lines

`rv_log_write` writes to the extension's log. The listener turns the log on with the Logging switch. Declare the switch with `RV_SETTING_LOGGING`. See [Logging](logging.md).

```c
/* 2.x */
rv_log("opened");

/* 3.0 */
rv_log_write(self, RV_LOG_LEVEL_INFO, "opened");
```

### Full-screen canvases

No compiler error.

The draw callback of a full-screen canvas may run up to three times for one redraw. Do not count draws to move an animation. Use `.canvas.tick`. `rv_gfx_clip` gives the part each call covers.

## What you get without a change

- A canvas that opens over another canvas slides in under a title bar that stays still. See [A canvas over a canvas](ui.md#a-canvas-over-a-canvas).
- An [interface](interface.md) the listener installed draws your lists, choices, sliders, texts, dialogs, progress and status screens in its own look. Your callbacks stay the same. Your canvases keep your drawing.
- An interface shows your status indicators too. It can also show the [controls](controls.md) you add to Now Playing.
- RepriseOS closes your open files before a computer gets the disk.
