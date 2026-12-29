# Modules

A module is one ELF, linked at 0 with `rvx.lds` and relocated into the Apple heap by the loader. Every module exports `rv_module_entry` (type `rv_module_entry_fn`), which returns a `struct rv_descriptor`. Modules other than `main` may return NULL if they declare no hooks or screens.

`RV_EXTENSION(...)` writes the entry and the descriptor and defines `rv_self`, the extension's handle. It takes the fields of the table below.

A module with work to do in its entry writes both itself:

```c
static rv_extension_handle self;

RV_DESCRIPTOR(extension, RV_HOOKS(hooks), .unload = unload);

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    prepare_tables();
    return &extension;
}
```

## Descriptor

`rvx-pack` checks the constant tables of a descriptor. It names the screen or row with a mistake.

| Field | |
|---|---|
| `size` | `sizeof(struct rv_descriptor)` as built. Core 3.0 takes this size alone. A later core can tell from it how to read an older module |
| `hooks`, `hook_count` | `RV_HOOKS(array)`; bound in order; a conflict fails the load. Settings > Extensions names the extension that holds the site |
| `settings`, `setting_count` | `RV_SETTINGS(array)` |
| `screens`, `screen_count` | `RV_SCREENS(array)`; a screen kind the core does not know fails the load |
| `entries`, `entry_count` | `RV_ENTRIES(array)` |
| `indicators`, `indicator_count` | `RV_INDICATORS(array)`, see [Status indicators](indicators.md) |
| `controls`, `control_count` | `RV_CONTROLS(array)`, see [Now Playing controls](controls.md) |
| `unload` | called before the hooks are unbound; may be NULL |
| `setting_changed` | see [Settings](settings.md); may be NULL |
| `ready` | runs once when the iPod has started, see [The start](#the-start); `main` only; may be NULL |
| `event` | runs for the events the manifest lists for the module, see [Events](events.md) |
| `service` | a table of the module's own functions for the extension's other modules and, for `main`, for other extensions; see [Services](#services); may be NULL |

## The start

The core loads your extension while the iPod reads its preferences. Hooks, settings, files, assets, texts, timers and `rv_stock_screen_replace` work from the start. Apple creates the player, the music library, its settings and the alarms after that. Until then:

- Their calls return `RV_NOT_READY`. `rv_stock_date_time_get` works.
- `rv_alarm_count`, `rv_alarm_tone_count` and `rv_sleep_timer_count` return 0, `rv_sleep_timer_minutes` returns -1 and `rv_alarm_tone_name` gives "".
- `rv_calendar_name` and `rv_calendar_text` give "". The iPod reads the calendars after `ready`, see [Calendars](calendar.md#while-the-ipod-reads-the-calendars).
- `rv_player_lock` returns NULL and `rv_player_playing` returns 0.

The iPod reads the [contacts](contacts.md) in the background. Their calls can return `RV_NOT_READY` after `ready` too.

`.ready = fn` in the descriptor runs once when they exist, before the first menu opens. Timers, posts and events come after it, also those started in the module entry. It runs before any screen opens: `rv_ui_push`, `rv_stock_screen_open`, `rv_media_library_reload` and `rv_media_library_reload_offer` return `RV_NOT_READY` in it.

The first menu waits for `ready`. Start a timer in it for work that takes long. The order between extensions is open: a service of another extension may run before that extension's `ready`. The core refuses a module other than `main` that sets `ready`.

The player and library calls also return `RV_NOT_READY` while a computer uses the iPod's disk. The events `disk-mode` and `library` tell when that ends.

## Versions

`RV_API_MAJOR` and `RV_API_MINOR` in `rv_api.h` name the SDK. The manifest's `api` is the oldest core the extension runs on.

- A core older than the manifest's `api` leaves the extension off.
- `rvx-pack` refuses an `api` newer than the SDK or of another major.
- The struct layouts and exports of API 3.0 are fixed once a release ships them. A later minor adds a field in reserved space, or at the end of a struct that carries its size. A later minor adds exports, and the core finds an export by its name. The named hook sites stay too, except [those that may change](hook-sites.md#sites-that-may-change).
- The core refuses an extension packed with an SDK older than API 3.0. Settings > Extensions lists it as Incompatible.
- API added after the last release may change until a release ships it.

The core's services are exports of the library `core`. Every build imports from it without listing it. `core.toml` names each export with the API it appeared in. A module carries only the services it calls. An export newer than the manifest's `api` is an optional function: see [Optional functions](#optional-functions).

## Triggers

| `trigger` in the manifest | Loaded | Unloaded |
|---|---|---|
| `always` | at boot; only the first module, `main` | when the iPod restarts |
| `screen` | when a push looks up one of the ids in its `screens` list | when its last screen closes or a push of one fails, unless `preload = "always"` |
| `manual` | `rv_module_load` | on `rv_module_unload` once its last screen closes, unless `preload = "always"` |

A non-main module's hooks and screens are bound when it loads and dropped when it unloads. The unload does not wait for a handler that is running. See [Hooks in a module that unloads](#hooks-in-a-module-that-unloads).

A started extension's main module stays loaded until the iPod restarts. When a start fails, the core releases the loaded modules, highest manifest index first and `main` last. Each module's `unload` runs as it is released.

`preload = "always"` loads a module with `main` and keeps it resident. An `optional` (default) or `never` module loads on its trigger. Reopening an unloaded screen runs its module entry again with fresh static storage. Keep state that must survive closing the screen in `main` or in an extension setting.

On a hard disk the core keeps the file bytes of `optional` screen modules of at most 32 KB in memory, so opening the screen leaves the disk asleep. A core library is read from the disk when the first module that needs it loads. The copies go when less than 1 MB of heap is free. They return once there is room and the disk is running.

## Services

Each module's symbols are private. A module exposes functions by pointing its descriptor's `service` at a table. `rv_module_service(self, module)` returns that pointer, or NULL while the module is unloaded. Module 0 is `main`. A manual module can fetch `main`'s table in its entry. The table stays valid while the extension is loaded. `rv_module_unload` keeps no count. One module should own each load and unload pair.

`rv_module_unload` frees the module during the call when none of its screens is open.

- Call it from another module, usually `main`.
- No code of the unloading module may wait on the stack then. A service function of it that called into `main` is such code.
- A call from the module's own code, such as its timer or read callback, unloads the module within a second, after that code has returned. An `rv_module_load` before then keeps the module loaded with its state.

Between extensions, `rv_extension_service(id)` returns the `service` of the main module of the extension with manifest id `id` while it runs, or NULL. Call it on the UI task each time the table is needed. Use it for a dependency the caller works without. An extension that needs another to work lists it under `[libraries]`. The provider declares the table's struct and its manifest id in a header the caller includes.

```c
struct worker_service { int (*run)(const struct job *job); };
/* in the manual module */
static const struct worker_service service = {run};
RV_DESCRIPTOR(module, .service = &service);
/* in main, after rv_module_load(self, 1) */
const struct worker_service *worker = rv_module_service(self, 1);
```

Extensions start one at a time, in path order, after the core has listed them all. An extension's entry finds no service of an extension later in that order. Fetch a service in `ready` or later, from a timer, a hook or a screen. `reprise_extension` in the entry lists every installed extension. One the core has yet to start reads as running.

## Libraries

A library is an extension whose functions other extensions call directly.

- Its manifest says `library = true`, has no `category` and lists the functions in `exports`. Settings > Extensions lists it under Libraries.
- Each export name starts with the library's id and an underscore: `dsp_biquad` for `dsp`. A `-` in the id is written as `_`. The `rv_` prefix is the core's.
- A library has one module, no raw sites, no content folders and no `[libraries]`. Its entry returns NULL, or a descriptor with hooks, `ready` and an unload callback.
- A library's hooks stay bound while it is loaded.
- A caller lists the library's id under `[libraries]`, as `required` or `optional`. It lists at most four ids in all.
- `rv.mk` finds the library's directory under `LIBRARY_PATH` (`..` by default) and adds it to the include path.
- The core starts the listed libraries before the extension. A library that no running extension lists stays unloaded.
- Library code runs on the task that calls it.
- A static inside the library is shared by every caller.

```toml
# dsp/manifest.toml
library = true
exports = ["dsp_biquad", "dsp_limiter_run"]

# equalizer/manifest.toml
[libraries]
required = ["dsp"]
```

Declare the exports in the library's header with the name in parentheses: `int32_t (example_double)(int32_t value);`. Leave out `RV_MODULE_CALL`, the short-call attribute `rv_libc.h` puts on code linked into the calling module. Imports resolve by name alone. A changed export signature gets a new name; the old one stays.

| Settings > Extensions shows | When |
|---|---|
| Needs dsp | the required library `dsp` is missing |
| Needs a newer dsp | `dsp` lacks a function the extension calls |

The `dsp` extension of the extensions repository is a library. The audio effects there call it.

## Optional functions

A function from an `optional` library, or a core export newer than the manifest's `api`, may be missing. The core then leaves that import NULL and loads the extension. Such a function is declared weak. A bare call to it is a compile error. Call it with `RV_OPTIONAL`, with a fallback for a missing function. Or test it and call it with the name in parentheses:

```c
value = RV_OPTIONAL(example_double, 0, 21);
RV_OPTIONAL(example_log, (void)0, "text");

if (example_double)
    value = (example_double)(21);
```

An optional library's function is NULL when the library is missing, failed to load or lacks the function. Extensions and their libraries start at boot. An optional library installed later is used from the next boot. A function of a `required` library is always present. A test against one is a compile error.

## The `reprise` library

RepriseOS answers the library id `reprise` itself. `reprise.toml` declares it and `reprise.h` declares its functions. Another core with the same API may lack it.

- List it under `required` when the extension is of no use without it. A module that calls it does not load on a core that lacks it. The extension does not start when that module is `main`.
- List it under `optional` when the extension can do without it. Its functions are NULL on a core that lacks it. Call them as [Optional functions](#optional-functions) describes.

Only the Extensions manager gets `reprise_extension_startup_set` and `reprise_restart`. In any other extension they are NULL under `optional`. Under `required` a module that calls them does not load.

| Function | Returns |
|---|---|
| `reprise_extension_count()` | the number of installed extensions, refused files included |
| `reprise_extension(index, &out)` | an installed extension: its manifest texts, its state or the reason it fails to start, and the heap it holds and has held at most; 0 past the last |
| `reprise_extension_library(index, n, &optional)` | the id of manifest library `n` of extension `index`, required ones first; NULL past the last |
| `reprise_extension_loaded(index)` | 1 if the package started and remains loaded, 0 otherwise. Unused libraries still report `RUNNING` through `reprise_extension` for compatibility. |
| `reprise_core_bytes()` | the heap of the runtime image and its own screens |
| `reprise_extension_logging(index)` | the [Logging](logging.md) switch of extension `index`: `REPRISE_SWITCH_NONE` when it declares none or is not running, else `REPRISE_SWITCH_OFF` or `REPRISE_SWITCH_ON` |
| `reprise_extension_logging_set(index, state)` | stores `REPRISE_SWITCH_OFF` or `REPRISE_SWITCH_ON` in the extension's settings: `RV_OK`; `RV_NOT_FOUND` when it declares none or is not running; `RV_NO_MEMORY` when the store is full; `RV_BAD_ARGUMENT` for another `state` |
| `reprise_extension_smooth_motion(index)` | the Smooth Motion switch of extension `index`: `REPRISE_SWITCH_NONE` without the capability `smooth-motion` or while it is not running, else `REPRISE_SWITCH_OFF` or `REPRISE_SWITCH_ON` |
| `reprise_extension_smooth_motion_set(index, state)` | stores the switch, with the results of `reprise_extension_logging_set` |
| `reprise_extension_startup(index)` | whether extension `index` starts at the next boot: `REPRISE_SWITCH_NONE` for a library, a refused file or the Extensions manager, else `REPRISE_SWITCH_OFF` or `REPRISE_SWITCH_ON` |
| `reprise_extension_startup_set(index, state)` | takes `REPRISE_SWITCH_OFF` or `REPRISE_SWITCH_ON` and returns `RV_OK` before the disk has it; `RV_BAD_ARGUMENT` when the extension has no startup switch or for another `state`. A task of the core saves it in `/Reprise/Data/Core/Extensions`. When that fails, `reprise_extension_startup` returns the saved state again |
| `reprise_extension_pending(index)` | 1 if the choice for extension `index` differs from the state it booted with; 0 for a crashed extension, which stays quarantined |
| `reprise_restart_pending()` | 1 if any extension has a pending choice |
| `reprise_restart()` | saves the choices and the settings and restarts the iPod while a change is pending. `RV_NOT_FOUND` without a pending change, `RV_NOT_READY` while the save waits, `RV_DISK_ERROR` when it failed |

The switch getters and setters share `enum reprise_switch`. `struct reprise_extension` keeps its size. A later fact about an extension comes as its own function.

The Extensions extension shows these functions in Settings > Extensions.

## Build rules

`rv.mk` builds Thumb with `-mlong-calls -fno-pic -fno-jump-tables`. Modules link no C library beyond `rv_libc.h`. `rv.mk` reads the id, the modules in their order, the listed libraries and the asset files from `manifest.toml`. `rvx-pack` matches each ELF to its module by name. It refuses a relocation other than `R_ARM_ABS32` words and branches within the module. It also refuses relocations outside the text and data sections that `rvx.lds` loads, debug information aside. Calls into firmware must be long calls, because a branch only reaches its target from the address the module was linked at.

| Variable | |
|---|---|
| `<module>_SOURCES` | C and assembly sources, built as Thumb |
| `<module>_ARM_SOURCES` | sources built as ARM with `-marm -fno-optimize-sibling-calls` |
| `EXTRA_CFLAGS` | more compiler flags; set before the include |
| `LIBRARY_PATH` | the directory holding the listed libraries' directories, each with its `manifest.toml` and header, except the libraries the SDK declares; `..` by default |
| `ASSETS` | the asset files the package depends on; the manifest's by default |
| `TRANSLATIONS` | `translations/*.toml`, see [Translations](translations.md); `rv_format` reads `%2$u` when there is a language besides English |

Flags for some objects go after the include, as target-specific variables: `$(OUT)/main/vendor/%.o: CFLAGS += -w` for Thumb objects under `vendor/`, `$(OUT)/main-arm/vendor/%.o: ARM_CFLAGS += -w` for ARM ones. Opus, Vorbis and WavPack build Rockbox's decoders this way.

`make check` runs `tests/run.py` with the SDK when the extension has one.

## ARM

Thumb is the default because it saves RAM. Use ARM only in these cases, with a comment saying why:

| Case | Why |
|---|---|
| DSP and hot loops | the ARMv5TE multiply-accumulate and saturating instructions (SMULxy, SMLAxy, QADD) and the one-instruction 32 x 32 to 64-bit `smull` exist only in ARM state |
| Calls into Apple routines that return with `mov pc, lr` | such a return lands in ARM state, so a Thumb caller crashes; the call must come from an ARM function and must be a plain call, without tail-call optimisation |

Mark single functions `RV_ARM`, or list whole files in `<module>_ARM_SOURCES`.

## Hooks

| Declaration | |
|---|---|
| `RV_HOOK_FILTER(site, fn)` | a handler that may call `rv_hook_next` to continue |
| `RV_HOOK_FILTER_AT(site, fn, priority)` | the same at an explicit priority; an audio effect on the output PCM site passes its `RV_AUDIO_STAGE_*` value |
| `RV_HOOK_REPLACE(site, fn)` | an exclusive handler; a second claim on the site is a conflict |
| `RV_HOOK_WORD(site, word)` | an exclusive instruction replacement at a word site |
| `RV_HOOK_POINTER(site, object)` | the address of the module's own `object` at a word site that holds one |

`site` is an `RV_SITE_*` id from `rv_sites.h`. [Hook sites](hook-sites.md) describes the handler convention, `rv_hook_next` and `rv_hook_added`.

`rv_hook_bind(self, &hook)` and `rv_hook_unbind(self, &hook)` bind and unbind a hook beyond the descriptor's at run time, for a group of sites an extension switches on and off.

| `rv_hook_bind` returns | When |
|---|---|
| `RV_OK` | bound |
| `RV_BAD_SITE` | no site with that id in this core, or a raw site that fails a check, see [Raw sites](raw-sites.md#checks) |
| `RV_CONFLICT` | the site is exclusive and taken, a replace handler meets another handler, or the site holds a word other than the stock word |
| `RV_ALREADY_BOUND` | the extension already has the handler at the site, from a descriptor or a previous `rv_hook_bind` |
| `RV_BAD_ARGUMENT` | the handler is NULL, neither ARM nor Thumb code, or outside the extension's module text, or a replace hook is bound to `RV_SITE_IRQ_Dispatch_entry` |
| `RV_NO_MEMORY` | the heap is full, or the 512 bindings the core and all extensions share are in use |

`rv_hook_unbind` unbinds only hooks bound with `rv_hook_bind`.

When a module unloads, the core unbinds every hook whose `struct rv_hook` or handler lies in its image, word patches included.

### Hooks in a module that unloads

An unbind takes the handler out of the site. It does not wait for a call of the handler that is running. A filter is running until its `rv_hook_next` has returned. This holds for `rv_hook_unbind` and for the hooks of a `screen` or `manual` module.

- Bind such a hook only at a site that the UI task alone runs. A handler on the audio, disk or USB task can be inside the call while the UI task frees the module.
- Bind none at a site that is on the UI task's stack while screens close. `RV_SITE_UI_ProcessMessage_call` is one: the core frees a closed screen's module inside it.
- After `rv_hook_unbind`, free what the handler reads only once the handler cannot be running.
- A hook at any other site belongs in `main`, which stays loaded.

A handler that picks a view by id passes the id through `rv_ui_stock_view` first; see [The pane](menus.md#the-pane).

## Resources for Apple tables

`rv_resource_text(self, id)` returns a string resource id for an extension text such as `RV_TEXT(title)` or a core word such as `RV_TEXT_CORE(custom)`. The resource keeps its id when the language changes. The runtime updates its text before Apple rebuilds the views. Missing or empty text returns 0. Use it for tables Apple reads by resource id, such as a row added with `RV_HOOK_POINTER`.

`rv_resource_bmap(self, bmap)` returns a bitmap resource id for a copy of a BMap the extension built. Use it for an Apple view that names its bitmap by resource id.

- `rv_resource_bmap_update(self, id, bmap)` copies a BMap of the same size over it in place. The views on it draw the new pixels when they next redraw.
- A BMap of another size replaces the copy under the same id. First point every view that shows the id elsewhere.
- The copy stays until the iPod restarts, as a string resource does.
- `rv_resource_text` and `rv_resource_bmap` return 0 when the ids or the heap run out.
- `rv_resource_bmap` and `rv_resource_bmap_update` return 0 for a BMap whose rows and palette overrun its payload.
- Each string or bitmap resource takes one of the extension's resource ids; see [Resource ids](ui.md#resource-ids).
- Make a copy built from stock artwork again when [`rv_ui_redraw_count()`](ui.md#redraws) changes.
