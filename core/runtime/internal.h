/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include "runtime/loader/assets.h"

typedef uint32_t u32;
typedef struct rvx_package Pkg;
typedef struct rvx_file File;
typedef void (*ListFn)(const char *, int, void *);
/* A firmware function by its ADDR_ constant, with the prototype's type. */
#define NATIVE_CALL(name) ((__typeof__(&name))ADDR_##name)

/* Code and constants only the boot uses. They lie at the end of the runtime's
 * image, and rvx_boot_end frees them when the UI starts. Nothing else may refer to
 * them, which the build checks. A hook the core binds may be one: a binding
 * without an extension only tests its pointer. */
#ifdef __arm__
#define RVX_BOOT __attribute__((noinline, section(".rvx.boot.text")))
#define RVX_BOOT_DATA __attribute__((section(".rvx.boot.rodata")))
#define RVX_BOOT_STATE __attribute__((section(".rvx.boot.data")))
#else
#define RVX_BOOT
#define RVX_BOOT_DATA
#define RVX_BOOT_STATE
#endif

struct rvx_hook {
    u32 site, value;
    int16_t priority;
    uint8_t mode, reserved;
};

struct context;

struct rvx_setting {
    uint16_t key;
    uint8_t type, screen;
    int32_t fallback, minimum, maximum;
    uint16_t label, reserved;
    const uint16_t *labels; /* text ids (text.c) */
    u32 label_count;
    const uint16_t *captions;
    int (*available)(const struct context *, u32);
    const char *(*label_text)(const struct context *, u32);
    const char *(*caption_text)(const struct context *, u32);
};

struct rvx_descriptor {
    u32 size;
    const struct rvx_hook *hooks;
    u32 count;
    const struct rvx_setting *settings;
    u32 setting_count;
    void (*unload)(void);
    void (*changed)(uint16_t);
    const void *screens;
    u32 screen_count;
    const void *entries;
    u32 entry_count;
    const void *indicators; /* struct rv_indicator */
    u32 indicator_count;
    const void *service;
};

struct rvx_site {
    u32 address, expected;
    uint8_t kind, argc;
    uint16_t name;
};

enum {
    RVX_RAW_MAX = 8,
    RVX_MODULES = 15,
    RVX_FIRMWARE_ID = 0x660eb6ff,
    RVX_API_MAJOR = 2,
    RVX_API = (RVX_API_MAJOR << 16) | 75,
    /* 2.12 makes every descriptor text a text id: an image an older SDK packed
     * holds pointers there. */
    RVX_API_LAYOUT = (RVX_API_MAJOR << 16) | 12
};

enum {
    OK,
    CONFLICT,
    NO_MEMORY,
    NOT_BOUND,
    BAD_SITE,
    BAD_ARGUMENT,
    NOT_FOUND,
    ALREADY_BOUND
};

/* rvx_manifest flags: bits 0-1 hold the stability. A library has category 0.
 * An SDK before API 2.6 packed a library as category 5 without the flag. */
#define RVX_MANAGER_ID "extension-management"
#define RVX_MANIFEST_LIBRARY (1u << 2)
#define RVX_CATEGORY_OLD_LIBRARY 5

/* The manifest at the start of a package file. Its texts and ids are offsets
 * of the string table behind the site and module records. */
struct rvx_file_manifest {
    u32 magic, version, minimum_api, flags, modules, sites, strings;
    uint16_t text[8], content, libraries, category;
    uint16_t content_count;
    uint16_t library_count, optional_count; /* the optional ids come last */
};

/* The manifest of an installed package. `content` and `libraries` are offsets
 * of p->strings, as is a module record's first_screen. A text two packages
 * share is in memory once. text[0], the id, is "", as p->id has it, and
 * text[2], the English description, once the package's text pool is loaded
 * and nothing holds the manifest's.
 * No text is NULL. */
struct rvx_manifest {
    const char *text[8];
    u32 minimum_api;
    uint16_t category, content, libraries;
    uint8_t flags, modules, sites, content_count, library_count, optional_count;
};

struct module_record {
    uint16_t name;
    uint8_t trigger, screens;
    uint16_t first_screen;
    uint8_t preload, reserved;
};

struct rvx_module {
    uint8_t *image;
    const struct rvx_descriptor *desc;
    u32 size, text;
    uint16_t export_count;
    uint8_t loading, pending_unload;

    struct rvx_export {
        u32 name, offset;
    } *exports; /* behind the image, in its block */
};

/* A package that passed the inspection is one heap block: this and the path,
 * then the modules, the manifest, the sites, the records, the catalog and the
 * strings. */
struct rvx_package {
    Pkg *next;
    struct rvx_manifest *manifest;
    const struct rvx_site *sites;
    const struct module_record *records;
    const char *strings;
    struct entry *catalog;
    u32 entries, state;
    /* owner: FNV-1a of id; bytes and hash: the file's size and body hash. */
    u32 owner, bytes, hash;
    struct rvx_module *modules;
    struct rvx_block *heap;
    File *files;
    struct rvx_timer *timers;
    struct rvx_value *settings;
    void **preloaded;
    u32 resource_base, resource_count;
    struct rvx_resource_text *resource_texts;
    u32 live, peak; /* heap it holds now and the most it held */
    Pkg *holder;    /* the extension holding what a conflict lost, NULL for the core */
    /* Its text pool in the iPod's language from its start, the newest first
     * (text.c). One turned off at startup holds only its name and description
     * from boot. NULL for a refused file or without a readable pool. */
    struct rvx_pool *pool;
    uint8_t failure, library; /* enum rvx_failure; the manifest's library it names */
    /* Its Logging switch as reprise_extension_logging reports it, kept here so
     * a log write on any task needs no settings read (log.c). */
    uint8_t logging;
    /* The Startup switch, as the file holds it, and as it was at boot
     * (startup.c). */
    uint8_t disabled, saved_disabled, boot_disabled;
    uint8_t startup_tried; /* a write of its switch runs or failed */
    uint8_t logging_unsaved; /* its record waits for rvx_logging_save */
    uint8_t settings_loaded; /* `settings` holds every stored one (values.c) */
    uint8_t described; /* reprise_extension gave out the manifest's description */
    uint16_t core_libraries; /* bit n: a module imports from core library n */
    struct rvx_log *log; /* its log buffer, NULL until logging writes */
    char id[33], path[];
};

/* Why a package is not running, in the order the reprise library reports
 * it. A package rejected at inspection keeps its record with no manifest. */
enum rvx_failure {
    RVX_RUNNING,
    RVX_FAIL_CONFLICT,       /* a content folder or hook site another one holds */
    RVX_FAIL_NO_LIBRARY,     /* a required library missing or not running */
    RVX_FAIL_LIBRARY_SYMBOL, /* a required library without a function it imports */
    RVX_FAIL_NO_MEMORY,
    RVX_FAIL_SITE_MISMATCH, /* a hook site whose firmware word differs */
    RVX_FAIL_LOAD,          /* any other load failure */
    RVX_FAIL_CRASHED,       /* reserved: skipped after a crash until the file changes */
    RVX_FAIL_INCOMPATIBLE,  /* packed for another API layout or firmware */
    RVX_FAIL_TOO_NEW,       /* needs a newer API than this core's */
    RVX_FAIL_UNREADABLE,    /* damaged, or a manifest the runtime refuses */
    RVX_FAIL_DUPLICATE,     /* an earlier file has the same id */
    RVX_FAIL_DISABLED       /* turned off for this boot in Settings > Extensions */
};

Pkg *rvx_extension_at(u32 index);
extern Pkg *rvx_packages, *rvx_rejected;

/* RVX format 1 and RVMF version 5. */
struct rvx_header {
    uint32_t magic, format, sdk_api, firmware, manifest_bytes, entries, hash;
};

/* The module at the start of its catalog entry: the bytes of the image's parts,
 * the counts of the tables behind them and the entry function. */
struct module_header {
    u32 text, data, bss, relocs, entry, imports, exports;
};

enum { MAX_MANIFEST = 1024, MAX_IMAGE = 2 * 1024 * 1024 };

/* Fills rvx_packages and rvx_rejected from the extension folders (inspect.c). */
void rvx_find_packages(void);
/* Once the packages that start have their text pools: gives back the English
 * descriptions of the manifests. */
void rvx_trim_packages(void);

/* Counts an Apple heap block of `bytes` to `p`, or to the core for NULL. */
void rvx_count_alloc(Pkg *p, u32 bytes);
void rvx_count_free(Pkg *p, u32 bytes);
/* The runtime image without what only the boot uses. */
u32 rvx_kept_bytes(void);
void rvx_boot_end(void);
/* That and the heap of the runtime's own screens. */
u32 rvx_core_bytes(void);

int rvx_bind(Pkg *, const struct rvx_hook *);
/* rvx_bind that records why a refusal fails the package in its failure and
 * holder. */
int rvx_bind_reason(Pkg *, const struct rvx_hook *);
int rvx_bind_core(const struct rvx_hook *);
void rvx_unbind_core(const struct rvx_hook *);
int rvx_unbind(Pkg *, const struct rvx_hook *);
void rvx_remove_hooks(Pkg *, const struct rvx_module *);
/* Resident (core/resident/dispatch.c). */
u32 rvx_next(const void *, u32, u32, u32, u32, u32, u32);
/* Runs the handlers of named CALL site `id` (RV_SITE_*) from the first down to
 * Apple's callee, as Apple's call there does. Only for a site over a BL with
 * at most three register arguments; 0 for any other. The pushed word is 0. */
u32 rvx_site_call(u32 id, u32 a, u32 b, u32 c);
/* What a filter on named site `id` receives (rv_debug_site_argc); -1 for an
 * unknown id and for word, inserted, observed and no-return sites. */
int rvx_site_argc(u32 id);
u32 rvx_lock(void);
void rvx_unlock(u32);
void rvx_sync(const void *, const void *);
void rvx_write(uintptr_t, u32);

/* 1 for a flash adapter, 0 for a hard disk or when `identify` (the 256 words of
 * ATA IDENTIFY) is empty. */
int rvx_storage_is_flash(const uint16_t *identify);
/* That answer for the iPod's disk, taken at boot. */
int rvx_flash_disk(void);
/* The disk finished a transfer within the last second, is still held or counting
 * down to standby, and disk mode is off. */
int rvx_disk_running(void);
/* Apple's memory policy, adjusted at boot (memory.c). */
void rvx_memory_bind(void);
/* The Now Playing model takes the player's current item, or none (memory.c). UI task. */
void rvx_refresh_now_playing(void);
/* Shares identical ArtworkDB thumbnail chains while the database loads (artwork.c). */
void rvx_artwork_bind(void);
/* Drive wake retries and the UI grace timer for unclaimed transfers. */
void rvx_disk_bind(void);
/* The free space and the last cluster of a FAT disk (fat_info.c). */
void rvx_fat_info_bind(void);
/* Lets Apple's disk-mode screen show again below a step's (library_step.c). */
void rvx_library_step_bind(void);
/* After the extensions start (fat_names.c). */
void rvx_fat_names_bind(void);
int rvx_disk_idle_tick(void);

u32 rvx_hash(const char *);
int rvx_load(Pkg *, u32);
/* `caller` is the address rv_module_unload returns to. */
void rvx_unload(Pkg *, u32, u32 caller);
/* Releases the modules whose unload waited for their own code to return. On
 * the grace tick. */
void rvx_unload_pending(void);
const void *rvx_service(Pkg *, u32);
const void *rvx_extension_service(const char *);
void *rvx_alloc(Pkg *, u32);
void rvx_free(Pkg *, void *);
void rvx_cleanup(Pkg *);
void rvx_resources_relabel(Pkg *);
int rvx_file_open(Pkg *, const char *, int, File **);
int rvx_file_read(Pkg *, File *, void *, u32, u32 *);
int rvx_file_write(Pkg *, File *, const void *, u32);
int rvx_file_seek(Pkg *, File *, u32);
int rvx_file_size(Pkg *, File *, u32 *);
void rvx_file_close(Pkg *, File *);
typedef void (*ReadDone)(void *, int, u32);
/* Reads on the reader task; `done` runs on the UI task (files.c). */
int rvx_file_read_async(Pkg *, File *, void *, u32, ReadDone, void *);
/* Core interrupt handlers, for the files of the core library usb
 * (libraries/usb/irq.c). */
int rvx_irq_attach(u32 number, void (*core)(void (*apple)(void)));
void rvx_irq_detach(u32 number);
/* The USB connection and its restart (usb.c). */
enum {
    /* How long the host sees the disconnect of a restart. */
    RVX_USB_RESTART_MS = 500,
};
int rvx_usb_connected(void);
int rvx_usb_cable_in(void);
int rvx_usb_hid_active(void);
int rvx_usb_restart_local(void);
int rvx_usb_restarting(void);
/* The two halves of a restart, RVX_USB_RESTART_MS apart. The UI task and an
 * accessory task may both ask to stop, and one gets it. An accessory session
 * passes its flag, which is set until the start, and needs a connected host.
 * The picker passes NULL and needs only the cable, as a host that went quiet
 * leaves no session on the controller. */
int rvx_usb_stop_connection(volatile uint8_t *restarting);
void rvx_usb_start_connection(void);
/* Both halves on the UI task, the start from a timer. */
int rvx_usb_restart(volatile uint8_t *restarting);
/* The start of a restart keeps an accessory session's switch for the device
 * task's next configuration pick; a plug clears it. */
extern volatile uint8_t rvx_usb_keep_switch;
extern u32 rvx_usb_keep_us;
/* An extension's USB function, the core library usb
 * (libraries/usb/function.c): its functions for the picker, the `calls` of
 * its descriptor. */
struct rvx_usb_function_calls {
    int (*connect)(void);
    int (*connected)(void);
    void (*disconnect)(int reconnect);
    void (*tick)(void);
};
/* 0 while the library is not loaded (usb.c). */
int rvx_usb_function_connected(void);
/* The USB connection picker and the disk holder (usb.c). */
void rvx_usb_function_ended(void);
void rvx_usb_forget(Pkg *, const struct rvx_module *);
/* Wait for running reads and discard callbacks matching the file or module. */
void rvx_drop_reads(Pkg *, const File *, const struct rvx_module *);
/* Writes the changed Startup and Logging switches on the reader task (reads.c).
 * rvx_finish_saves waits until they are on the disk or have failed. */
void rvx_save_soon(void);
void rvx_finish_saves(void);
/* The two saves, for the reader task. */
void rvx_startup_save(void);
void rvx_logging_save(void);
/* Finish the reads and saves and close the files before a computer takes the disk. */
void rvx_finish_reads(void);
int rvx_file_delete(Pkg *, const char *);
int rvx_folder_list(Pkg *, const char *, ListFn, void *);
/* The same in the extension's cache folder. */
int rvx_cache_file_open(Pkg *, const char *, int, File **);
int rvx_cache_file_delete(Pkg *, const char *);
int rvx_cache_folder_list(Pkg *, const char *, ListFn, void *);
int rvx_content_list(Pkg *, const char *, ListFn, void *);
int rvx_content_open(Pkg *, const char *, File **);
void rvx_content_create(Pkg *);
int rvx_firmware_open(Pkg *, File **);
int rvx_volume_open(Pkg *, const char *, File **);
int rvx_asset_open(Pkg *, const char *, File **);
void *rvx_asset_load(Pkg *, const char *, u32 *);
int rvx_asset_read(Pkg *, const char *, u32, void *, u32, u32 *);
/* open_entry reads from the boot's memory when that has the entry, else from
 * the disk. open_held takes the first or the cache, open_stored only the disk. */
int rvx_open_entry(Pkg *, const struct entry *, File **);
int rvx_open_held(Pkg *, const struct entry *, File **);
int rvx_open_stored(Pkg *, const struct entry *, File **);
/* Module `i`, read from the file only while that is the one that runs. */
int rvx_open_module(Pkg *, u32 i, File **);
/* The package files the boot holds in memory (loader/boot_files.c). read: the
 * whole file, `bytes` long, from its start, checked against the hash of what
 * follows `header`. moved: the package's record has a new place. take: the start
 * of the file in memory when it has the entry, until the release. bytes: the heap
 * the files take now. */
void rvx_boot_files_begin(void);
void rvx_boot_files_end(void);
void rvx_boot_moved(const Pkg *from, const Pkg *to);
int rvx_boot_read(Pkg *, void *file, u32 bytes, u32 header, u32 hash);
u32 rvx_boot_files_bytes(void);
const uint8_t *rvx_boot_take(const Pkg *, const struct entry *);
void rvx_boot_release(void);
/* reprise.bin open on its asset trailer (files.c) and the trailer's entries
 * with file offsets, on the heap until the close. Without a valid trailer the
 * open returns 0 and leaves every field zero, which the close accepts. */
struct core_assets {
    void *file;
    struct entry *catalog;
    u32 count;
};
int rvx_core_assets_open(struct core_assets *);
void rvx_core_assets_close(struct core_assets *);
/* A core overlay (overlay.c): runtime screens kept in the asset trailer as a
 * module. Its image starts with this descriptor. */
#define RVX_OVERLAY_MAGIC 0x4c564f52u /* ROVL */
struct screen;
struct rvx_overlay {
    u32 magic;
    const struct screen *screens;
    u32 count;
};
/* The module `name` of the asset trailer in a heap block of *bytes, counted
 * to the core: its words point into itself and into the runtime. NULL for a
 * missing one, one linked against another runtime or without memory. */
uint8_t *rvx_trailer_module(u32 name, u32 *bytes, u32 *stored);
/* The overlay screen `id`, its overlay loaded; NULL when no overlay has it. */
const struct screen *rvx_overlay_screen(const char *id);
/* Frees the overlay once no core frame shows one of its screens. */
void rvx_overlay_retire(void);
/* A core library (library.c): functions of the library core that few
 * extensions import, kept in the asset trailer as a module. It loads with the
 * first module that imports one of them. After the boot started the
 * extensions it is freed when none that started imports from it and it is
 * idle; from then on it stays. The indicators library loads for a
 * descriptor instead (rvx_indicators_bind), the log library for a Logging
 * switch (rvx_log_library). Its image starts with this
 * descriptor. The libraries and their indices come from the folders of
 * core/runtime/libraries (rvx_libraries.inc). */
#define RVX_LIBRARY_MAGIC 0x42494c52u /* RLIB */
struct rvx_library {
    u32 magic;
    /* By name hash, ended by a zero entry. The build writes the table. */
    const struct rvx_library_export {
        u32 name;
        const void *function;
    } *exports;
    /* release() of package.c: `m` of `p` unloads. NULL for a library that
     * keeps nothing of an extension's. */
    void (*forget)(Pkg *, const struct rvx_module *);
    /* 1 when it started no task and holds nothing that outlives its image.
     * NULL for a library that is always so. */
    int (*idle)(void);
    /* The library's functions for the runtime, a struct of its own. */
    const void *calls;
};
extern const struct rvx_library_export rvx_library_exports[];
/* The loaded library `index`, or NULL. */
const struct rvx_library *rvx_library_at(u32 index);
/* The export of name hash `symbol` in library `index`, which loads for it;
 * 0 when the library does not load or lacks it. */
u32 rvx_library_export(u32 index, u32 symbol);
void rvx_libraries_forget(Pkg *, const struct rvx_module *);
/* Frees the idle libraries no started package imports from. After the boot
 * started the extensions. */
void rvx_libraries_settle(void);
/* The library pager's functions for the runtime (libraries/pager). */
struct rvx_pager_calls {
    /* A library starts to import. `orders`: read the sorted orders Apple's
     * importer skips (RVX_STORED_ORDER_TRACKS). */
    void (*begin)(int orders);
    /* The heap is low during the import. Moves parts of `track_data` and the
     * records of `artwork`, the music ArtworkDB or NULL, until it has room.
     * With `descriptions` the descriptions move in any case. */
    void (*make_room)(uint8_t *track_data, uint8_t *artwork, int descriptions);
    /* The heap is low after the import built every list of `owner`, a
     * MediaBrowser, or the import moved titles. */
    void (*imported)(uint8_t *owner, uint8_t *artwork);
    /* The music ArtworkDB is gone. */
    void (*artwork_gone)(void);
};
/* The pager library, which loads for `load_it`; NULL when it is not loaded. */
const struct rvx_pager_calls *rvx_pager_library(int load_it);
/* Sets the handler that sees every data abort first, or NULL. It answers 1
 * when the access can run again (resident/panic/panic.S). */
void rvx_pager_abort(int (*handler)(uint32_t *frame));
int rvx_read_exact(Pkg *, File *, void *, u32);
void rvx_settings_load(Pkg *);
int32_t rvx_get_int(Pkg *, uint16_t);
int rvx_set_int(Pkg *, uint16_t, int32_t);
u32 rvx_read_setting(Pkg *, uint16_t, void *, u32);
int rvx_write_setting(Pkg *, uint16_t, uint8_t, const void *, u32);
void rvx_flush(void);
/* The saving of Apple's alarms, and Sleep Timer (alarms.c). */
void rvx_alarms_bind(void);
void rvx_alarms_flush(void);
int rvx_sleep_timer_count(void);
int rvx_sleep_timer_minutes(int);
int rvx_sleep_timer_get(int *, u32 *);
int rvx_sleep_timer_set(int);
/* Copies `text` (NULL reads as "") into `out`, cut at a character boundary
 * and NUL-terminated within `capacity`; the bytes written before the NUL. */
static inline u32 rvx_copy_text(char *out, u32 capacity, const char *text)
{
    u32 n = 0;
    if (!capacity)
        return 0;
    if (text)
        while (text[n] && n + 1 < capacity)
            n++;
    while (n && text[n] && ((uint8_t)text[n] & 0xc0) == 0x80)
        n--;
    for (u32 i = 0; i < n; i++)
        out[i] = text[i];
    out[n] = 0;
    return n;
}
/* The extension log (log.c). rvx_log_refresh reads the Logging switch into
 * p->logging after a start or a settings change (UI task); rvx_log_drain
 * writes the buffer to the file and returns OK when nothing is left, on a
 * task that may use the disk. */
void rvx_log_refresh(Pkg *);
int rvx_log_drain(Pkg *);
/* The calls of the core library log, which no extension imports from.
 * rvx_log_library (library.c) gives them, NULL while it is unloaded; with
 * `load` it reads the library first (UI task). */
struct rvx_log_calls {
    u32 (*write)(Pkg *, u32 level, const char *format, va_list);
    void (*start)(Pkg *);
    int (*drain)(Pkg *);
    void (*resume)(Pkg *);
};
extern const struct rvx_log_calls rvx_log_calls;
const struct rvx_log_calls *rvx_log_library(int load);
int rvx_set_logging(Pkg *, int on);
void rvx_stop_timers(Pkg *, const struct rvx_module *);
/* The calls rv_ui_post queued for the UI task (services.c). */
void rvx_posts_bind(void);
void rvx_drop_posts(Pkg *, const struct rvx_module *);

_Static_assert(sizeof(struct rvx_descriptor) == 56 &&
                   sizeof(struct rvx_file_manifest) == 56 && sizeof(struct entry) == 20,
               "RVX ABI");
int rvx_load_module(Pkg *, u32);
void rvx_install_menus(void);
/* The status indicators on Now Playing are the core library indicators, and
 * these its calls. No extension imports from it: rvx_indicators_bind
 * (library.c) loads it when a started extension declares indicators. */
struct rvx_indicators_calls {
    /* Binds the filter that adds the indicators to Now Playing's shuffle
     * image. */
    void (*bind)(void);
    void (*refresh)(Pkg *p);
};
/* Once, after the boot starts the extensions. */
void rvx_indicators_bind(void);
/* Now Playing asks for its shuffle image again: `p`'s indicators changed, or
 * for NULL every extension's, as after an asset provider change. */
void rvx_indicators_refresh(Pkg *p);

/* The running marker names the extension whose code the runtime calls
 * directly, with the task that makes the call (crash.c). A crash on that task
 * outside every extension image is attributed to it. One task holds the
 * marker at a time: rvx_enter on another task leaves it alone. Pass
 * rvx_enter's result to rvx_leave on the same task. */
extern u32 rvx_running;
u32 rvx_enter(const Pkg *p);
void rvx_leave(u32 outer);
struct panic_frame;
struct reprise_crash_owner;
int rvx_crash_owner(const struct panic_frame *, struct reprise_crash_owner *);
/* Skips the package the crash mark names while its file is unchanged, and
 * releases the mark once the package is missing or its file differs. */
void rvx_quarantine(void);
/* The entries of a main module are valid: a hosted one names another
 * extension's screen and at most one menu, a stock one at least one menu and
 * no host. */
struct menu_entry;
int rvx_entries_valid(const Pkg *, const struct menu_entry *, u32);
/* The stock Settings rows (RV_ROW_STOCK) of a module's list screens are
 * valid: in the main module, in a list with an id, rows of the Settings
 * table, each once in the extension and in no started extension. */
struct screen;
int rvx_stock_rows_valid(const Pkg *, const struct screen *, u32, int main_module);
void rvx_release_screen(Pkg *p, u32 index);
void *rvx_bitmap_load(Pkg *, const char *, u32 *);
/* 1 for a BMap whose bounds, rows and palette fit its payload. */
int rvx_bmap_whole(const void *);
uint32_t rvx_stock_view(uint32_t view);

void rvx_preload_assets(Pkg *);
/* The stored icons and modules in memory (loader/cache.c). find and take hold
 * the cache in *held until rvx_cache_release, or leave it NULL and return NULL.
 * tick: UI task only. */
struct bitmap_cache;
struct stored_bitmap;
void rvx_cache_bitmaps(void);
void rvx_cache_renew(void);
void rvx_cache_tick(void);
int rvx_trim_bitmaps(u32 request);
const struct stored_bitmap *rvx_cache_find(const Pkg *, u32 name, int themed,
                                           struct bitmap_cache **held);
const uint8_t *rvx_cache_take(const Pkg *, const struct entry *,
                              struct bitmap_cache **held);
void rvx_cache_release(struct bitmap_cache *);
/* The theme's bitmap for an asset (NULL package: the runtime's) and its bytes. */
int rvx_replacement(const Pkg *, u32 name, struct entry *out);
int rvx_replacement_read(const Pkg *, const struct entry *, void *out);

void rvx_forget_provider(Pkg *, const void *, u32);
void rvx_forget_colors(Pkg *, const void *, u32);
/* The selection bar back to square when `p` shaped it. */
void rvx_forget_selection_shape(Pkg *);
/* The music reload behind the runtime's loading screen, and its dialog
 * (reload.c). */
int rvx_library_reload(Pkg *);
int rvx_library_reload_offer(Pkg *, const char *, const char *, void (*)(void *), void *);
void rvx_forget_reload(Pkg *, const void *, u32);
void rvx_reload_register(void);
/* Work before the library loads (library_step.c). */
struct rv_library_step;
int rvx_library_step(Pkg *, const struct rv_library_step *);
int rvx_library_step_stop(void);
void rvx_forget_step(const Pkg *, const struct rvx_module *);
void rvx_library_disk_mode(void);
void rvx_library_reloading(Pkg *);
/* The lock around the glyph work of Apple's fonts (font_lock.c). */
void rvx_font_lock_bind(void);
/* boot_progress.c */
void rvx_boot_progress_bind(int safe);
void rvx_boot_progress_extensions(u32 done, u32 total);
void rvx_boot_progress_layout(void);
void rvx_boot_progress_disk(void);
void rvx_boot_progress_end(void);
/* The panel before the UI's first frame, for start-up code. */
enum { RVX_PANEL_UI, RVX_PANEL_OFF, RVX_PANEL_WRITTEN };
int rvx_boot_panel_write(u32 x, u32 y, u32 width, u32 height, u32 (*pixel)(u32, u32));
u32 rvx_boot_blend(u32 below, u32 above);
/* The start without extensions (safe_mode.c). */
void rvx_safe_mode_start(void);
void rvx_safe_mode_note(void);
void rvx_safe_mode_menu(void);
/* The core pool's and every extension's characters in every font. UI task. */
void rvx_text_build(void);
int rvx_decode(const uint8_t *, u32, uint8_t *, u32);

/* Tracepoints: the runtime reports its own work (rv_trace_kind) to the probe a
 * debugger stored through rv_debug_trace_slot; nothing when none is. A
 * tracepoint reads the slot once. */
extern void (*volatile rvx_trace_probe)(u32 kind, u32 argument);

static inline void rvx_trace(u32 kind, u32 argument)
{
    void (*probe)(u32, u32) = rvx_trace_probe;
    if (probe)
        probe(kind, argument);
}

void rvx_setting_updated(Pkg *, uint16_t);
void rvx_menus_settings_reset(void);
