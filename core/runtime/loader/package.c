/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/ui/screen.h"
#include "runtime/services/files.h"
#include "runtime/runtime.h"
#include "runtime/host.h"
#include "runtime/services/text.h"
#include "resident/string_equal.h"
#include "osos.h"
#include "resident/settings/store.h"
#include "resident/panic/recovery.h"
#include "runtime/services/directory.h"
#include "rvx_libraries.inc"
#include "rv_api.h"
#include "rv_debug.h"
#include "rv_usb.h"
#include "reprise.h"
#include "osos-2.0.5.h"

_Static_assert(RVX_API == RV_API_VERSION, "RVX runtime and SDK versions must match");

struct symbol_import {
    u32 offset, library, symbol;
};

Pkg *rvx_packages, *rvx_rejected;

u32 rvx_hash(const char *s)
{
    u32 h = 2166136261u;
    while (*s)
        h = (h ^ (uint8_t)*s++) * 16777619u;
    return h;
}

/* Whether a manifest describes a library, as any SDK packs one. */
static int is_library(const struct rvx_manifest *m)
{
    return (m->flags & RVX_MANIFEST_LIBRARY) || m->category == RVX_CATEGORY_OLD_LIBRARY;
}

static Pkg *library(u32 hash)
{
    for (Pkg *p = rvx_packages; p; p = p->next)
        if (is_library(p->manifest) && rvx_hash(p->id) == hash)
            return p;
    return NULL;
}

static int optional(const Pkg *p, unsigned index);

/* Installed packages, including idle libraries, then rejected files. */
Pkg *rvx_extension_at(u32 index)
{
    for (Pkg *p = rvx_packages; p; p = p->next)
        if (!index--)
            return p;
    for (Pkg *p = rvx_rejected; p; p = p->next)
        if (!index--)
            return p;
    return NULL;
}

uint32_t reprise_extension_count(void)
{
    u32 count = 0;
    while (rvx_extension_at(count))
        count++;
    return count;
}

/* Manifest text `field`; "" when the manifest has none. The name (1) and the
 * description (2) come from the pool in the iPod's language. */
static const char *manifest_text(const Pkg *p, unsigned field)
{
    if (p->pool && (field == 1 || field == 2))
        return rvx_text(p, (uint16_t)field);
    return p->manifest ? p->manifest->text[field] : "";
}

/* The manifest's library at `index`, NULL past the last. */
static const char *library_id(const Pkg *p, u32 index, int *is_optional)
{
    if (!p || !p->manifest || index >= p->manifest->library_count)
        return NULL;
    const char *s = p->strings + p->manifest->libraries;
    for (u32 i = 0; i < index; i++)
        while (*s++) {
        }
    if (is_optional)
        *is_optional = optional(p, index);
    return s;
}

int reprise_extension(uint32_t index, struct reprise_extension *out)
{
    Pkg *p = rvx_extension_at(index);
    if (!p || !out)
        return 0;
    int failed = p->state == 3;
    out->path = p->path;
    out->id = p->id;
    out->name = manifest_text(p, 1);
    out->description = manifest_text(p, 2);
    p->described |= !p->pool;
    out->version = manifest_text(p, 3);
    out->author = manifest_text(p, 4);
    out->note = manifest_text(p, 7);
    /* A category past a byte reads as 255, one Extensions does not know. */
    u32 category = p->manifest && !is_library(p->manifest) ? p->manifest->category : 0;
    out->category = category > 0xff ? 0xff : (uint8_t)category;
    out->stability = p->manifest ? (uint8_t)(p->manifest->flags & 3) : 0;
    out->state = failed ? p->failure : RVX_RUNNING;
    out->kind = p->manifest && is_library(p->manifest) ? REPRISE_KIND_LIBRARY
                                                       : REPRISE_KIND_EXTENSION;
    int library = failed && (p->failure == RVX_FAIL_NO_LIBRARY ||
                             p->failure == RVX_FAIL_LIBRARY_SYMBOL);
    out->library = library ? library_id(p, p->library, NULL) : NULL;
    out->holder = failed && p->failure == RVX_FAIL_CONFLICT && p->holder
                      ? manifest_text(p->holder, 1)
                      : NULL;
    out->live = p->live;
    out->peak = p->peak;
    return 1;
}

const char *reprise_extension_library(uint32_t index, uint32_t n, int *is_optional)
{
    return library_id(rvx_extension_at(index), n, is_optional);
}

int reprise_extension_loaded(uint32_t index)
{
    Pkg *p = rvx_extension_at(index);
    return p && p->state == 2;
}

uint32_t reprise_core_bytes(void)
{
    return rvx_core_bytes();
}

int reprise_extension_logging(uint32_t index)
{
    Pkg *p = rvx_extension_at(index);
    return p && p->state == 2 ? p->logging : 0;
}

int reprise_extension_set_logging(uint32_t index, int state)
{
    Pkg *p = rvx_extension_at(index);
    if (state != REPRISE_SWITCH_OFF && state != REPRISE_SWITCH_ON)
        return BAD_ARGUMENT;
    return p && p->state == 2 ? rvx_set_logging(p, state == REPRISE_SWITCH_ON)
                              : NOT_FOUND;
}

/* The exports of the libraries core (rvx-sdk/core.toml) and reprise
 * (rvx-sdk/reprise.toml), sorted by name hash. The runtime answers both
 * libraries itself. The firmware build generates the lists
 * (tools/recipe/rvx_exports.py). */
struct export {
    u32 hash;
    const void *function;
};
#define CORE_EXPORT(hash, function) {hash, (const void *)function},
/* An export of core library `index` (library.c): the index from 1 in place
 * of the function. */
#define CORE_LIBRARY_EXPORT(hash, index) {hash, (const void *)(index + 1)},
#define REPRISE_EXPORT CORE_EXPORT
static const struct export core_exports[] = {
#include "rvx_core_exports.inc"
};
static const struct export reprise_exports[] = {
#include "rvx_reprise_exports.inc"
};
#undef CORE_EXPORT
#undef CORE_LIBRARY_EXPORT
#undef REPRISE_EXPORT

uint32_t reprise_legacy_preference(uint32_t key, void *data, uint32_t capacity)
{
    return reprise_store_get(key, data, capacity);
}

/* The export of name hash `symbol` in `table`, 0 when it has none. */
static u32 find_export(const struct export *table, u32 count, u32 symbol)
{
    u32 low = 0, high = count;
    while (low < high) {
        u32 middle = (low + high) / 2;
        if (table[middle].hash == symbol)
            return (u32)table[middle].function;
        if (table[middle].hash < symbol)
            low = middle + 1;
        else
            high = middle;
    }
    return 0;
}

/* Whether the manifest's library at `index` is optional: its imports stay 0
 * when it is missing, not running or lacks the function. */
static int optional(const Pkg *p, unsigned index)
{
    return index >= (unsigned)(p->manifest->library_count - p->manifest->optional_count);
}

/* Whether an import from the manifest's library at `index` that found nothing
 * may stay 0; a required one fails the package for that library. */
static int unresolved(Pkg *p, unsigned index)
{
    if (optional(p, index))
        return 1;
    p->failure = RVX_FAIL_LIBRARY_SYMBOL;
    p->library = (uint8_t)index;
    return 0;
}

/* An import of the library core, which no manifest lists, stays 0 for an
 * export this core lacks. One from a core library fails the package when the
 * library does not load. */
static int resolve(Pkg *p, const struct symbol_import *imp, u32 *value)
{
    if (imp->library == CORE_LIBRARY_HASH) {
        *value = find_export(core_exports, sizeof core_exports / sizeof *core_exports,
                             imp->symbol);
        if (*value - 1 < RVX_LIBRARIES) {
            u32 index = *value - 1;
            *value = rvx_library_export(index, imp->symbol);
            if (!*value)
                return 0;
            p->core_libraries |= (uint16_t)(1u << index);
        }
        return 1;
    }
    const char *s = p->strings + p->manifest->libraries;
    for (unsigned i = 0; i < p->manifest->library_count; i++) {
        if (rvx_hash(s) == imp->library) {
            if (imp->library == REPRISE_LIBRARY_HASH) {
                *value = find_export(reprise_exports,
                                     sizeof reprise_exports / sizeof *reprise_exports,
                                     imp->symbol);
                if ((*value == (u32)reprise_restart ||
                     *value == (u32)reprise_extension_set_startup) &&
                    !reprise_string_equal(p->id, RVX_MANAGER_ID))
                    *value = 0;
                return *value || unresolved(p, i);
            }
            Pkg *lib = library(imp->library);
            if (lib && lib->state == 2) {
                const struct rvx_module *m = lib->modules;
                for (unsigned j = 0; j < m->export_count; j++)
                    if (m->exports[j].name == imp->symbol) {
                        *value = (u32)m->image + m->exports[j].offset;
                        return 1;
                    }
            }
            *value = 0;
            return unresolved(p, i);
        }
        while (*s++) {
        }
    }
    return 0;
}

static int within(const struct rvx_module *m, const void *ptr, u32 count, u32 stride)
{
    u32 offset = (uintptr_t)ptr - (uintptr_t)m->image;
    return !count ||
           (!(offset & 3) && offset < m->size && count <= (m->size - offset) / stride);
}

/* A canvas's background: none, a colour role, a named bitmap or the About
 * gradient. */
static int valid_background(const struct rvx_module *m, const struct background *b)
{
    if (!b)
        return 1;
    if (!within(m, b, 1, sizeof *b))
        return 0;
    return (b->kind == RV_BACKGROUND_KIND_ROLE && b->role < RV_COLOR_ROLE_COUNT) ||
           (b->kind == RV_BACKGROUND_KIND_BITMAP && b->bitmap &&
            within(m, b->bitmap, 1, sizeof *b->bitmap) && b->bitmap->name) ||
           b->kind == RV_BACKGROUND_KIND_ABOUT;
}

/* What `loading` holds while a module loads, before and after its first call. */
enum { READING = 1, RUNNING_CODE };

/* Closes *source once all is read, before the module's first call. */
static int link_module(Pkg *p, u32 index, const struct module_header *h, File **source)
{
    File *file = *source;
    struct rvx_module *m = p->modules + index;
    u32 bytes = p->catalog[index].size - sizeof *h;
    if ((h->text | h->data | h->bss) & 3 || h->text < 4 || h->text > MAX_IMAGE ||
        h->data > MAX_IMAGE - h->text || h->bss > MAX_IMAGE - h->text - h->data ||
        h->entry >= h->text || (h->entry & 3) == 2)
        return 0;
    u32 code = h->text + h->data;
    if (code > bytes || h->relocs > (bytes - code) / 4)
        return 0;
    bytes -= code + 4 * h->relocs;
    if (h->imports > bytes / sizeof(struct symbol_import))
        return 0;
    bytes -= h->imports * sizeof(struct symbol_import);
    if (bytes % 8 || h->exports != bytes / 8 || h->exports > UINT16_MAX)
        return 0;
    m->size = code + h->bss;
    m->text = h->text;
    rvx_trim_bitmaps(m->size + bytes);
    m->image = osos_import_alloc(m->size + bytes);
    if (!m->image) {
        p->failure = RVX_FAIL_NO_MEMORY;
        return 0;
    }
    m->export_count = (uint16_t)h->exports;
    rvx_count_alloc(p, m->size + bytes);
    if (!rvx_read_exact(p, file, m->image, code))
        return 0;
    u32 offsets[32], previous = 0;
    for (u32 done = 0; done < h->relocs;) {
        u32 count = h->relocs - done;
        if (count > sizeof offsets / sizeof *offsets)
            count = sizeof offsets / sizeof *offsets;
        if (!rvx_read_exact(p, file, offsets, count * sizeof *offsets))
            return 0;
        for (u32 i = 0; i < count; i++) {
            u32 off = offsets[i];
            if ((off & 3) || off > code - 4 || ((done || i) && off <= previous))
                return 0;
            u32 *word = (void *)(m->image + off);
            if (*word > m->size)
                return 0;
            *word += (uintptr_t)m->image;
            previous = off;
        }
        done += count;
    }
    for (u32 i = 0; i < h->imports; i++) {
        struct symbol_import imp;
        if (!rvx_read_exact(p, file, &imp, sizeof imp) || (imp.offset & 3) ||
            imp.offset > code - 4 || !resolve(p, &imp, (u32 *)(m->image + imp.offset)))
            return 0;
    }
    m->exports = (void *)(m->image + m->size);
    if (bytes && !rvx_read_exact(p, file, m->exports, bytes))
        return 0;
    for (u32 i = 0; i < h->exports; i++)
        if (m->exports[i].offset >= m->size)
            return 0;
    rvx_file_close(p, file);
    *source = NULL;
    rvx_sync(m->image, m->image + code);
    typedef const struct rvx_descriptor *(*entry_fn)(Pkg *);
    m->loading = RUNNING_CODE;
    u32 outer = rvx_enter(p);
    const struct rvx_descriptor *d = ((entry_fn)(m->image + h->entry))(p);
    rvx_leave(outer);
    p->failure = RVX_RUNNING; /* what the entry tried and carried on without */
    if (!d)
        return index != 0 || is_library(p->manifest);
    if (!within(m, d, 1, sizeof *d) || d->size != sizeof *d ||
        !within(m, d->hooks, d->count, sizeof *d->hooks) ||
        !within(m, d->settings, d->setting_count, sizeof *d->settings) ||
        !within(m, d->screens, d->screen_count, sizeof(struct screen)) ||
        !within(m, d->entries, d->entry_count, sizeof(struct menu_entry)) ||
        (index == 0 && !rvx_entries_valid(p, d->entries, d->entry_count)) ||
        (index && d->indicator_count) ||
        !within(m, d->indicators, d->indicator_count, sizeof(struct rv_indicator)))
        return 0;
    const struct screen *screens = d->screens;
    for (u32 i = 0; i < d->screen_count; i++)
        if (screens[i].kind > RV_SCREEN_KIND_STATUS ||
            (screens[i].kind == RV_SCREEN_KIND_LIST &&
             !within(m, screens[i].list.rows, screens[i].list.count,
                     sizeof(struct row))) ||
            (screens[i].kind == RV_SCREEN_KIND_CANVAS &&
             !valid_background(m, screens[i].canvas.background)) ||
            ((screens[i].kind == RV_SCREEN_KIND_CHOICE ||
              screens[i].kind == RV_SCREEN_KIND_SLIDER ||
              screens[i].kind == RV_SCREEN_KIND_MULTI_CHOICE) &&
             !screens[i].choice.labels && screens[i].choice.count) ||
            (screens[i].kind == RV_SCREEN_KIND_TEXT && !screens[i].text.lines &&
             screens[i].text.count))
            return 0;
    if (!rvx_stock_rows_valid(p, screens, d->screen_count, index == 0))
        return 0;
    m->desc = d;
    for (u32 i = 0; i < d->count; i++)
        if (rvx_bind_reason(p, d->hooks + i) != OK)
            return 0;
    return 1;
}

static void free_image(Pkg *p, struct rvx_module *m)
{
    if (!m->image)
        return;
    rvx_count_free(p, m->size + m->export_count * sizeof *m->exports);
    osos_import_free(m->image);
    m->image = NULL;
    m->desc = NULL;
    m->exports = NULL;
    m->export_count = 0;
    m->size = m->text = 0;
    m->pending_unload = 0;
}

static void release(Pkg *p, struct rvx_module *m)
{
    if (!m->image)
        return;
    rvx_trace(RV_TRACE_UNLOAD, p->owner);
    m->loading = 1;
    /* Reads stop before unload, which may free their buffers; the module takes
     * no new ones while it unloads. */
    rvx_drop_reads(p, NULL, m);
    rvx_usb_forget(p, m);
    rvx_libraries_forget(p, m);
    if (m->desc && m->desc->unload) {
        u32 outer = rvx_enter(p);
        m->desc->unload();
        rvx_leave(outer);
    }
    rvx_stop_timers(p, m);
    rvx_drop_posts(p, m);
    rvx_remove_hooks(p, m);
    rvx_forget_colors(p, m->image, m->size);
    if (m == p->modules)
        rvx_forget_selection_shape(p);
    rvx_forget_provider(p, m->image, m->size);
    rvx_forget_reload(p, m->image, m->size);
    rvx_forget_step(p, m);
    free_image(p, m);
    m->loading = 0;
}

/* Opens module `i` in the package file. A computer can replace the file while
 * the extension runs: the offsets in memory then no longer fit it, and its
 * modules do not belong to the running main module. */
int rvx_open_module(Pkg *p, u32 i, File **file)
{
    const struct entry *e = p->catalog + i;
    struct rvx_header h;
    if (rvx_open_held(p, e, file) == OK)
        return 1;
    if (rvx_open_stored(p, &(struct entry){.stored = sizeof h}, file) != OK)
        return 0;
    File *f = *file;
    if (rvx_read_exact(p, f, &h, sizeof h) && h.hash == p->hash) {
        f->base = e->offset;
        f->size = e->stored;
        if (rvx_file_seek(p, f, 0) == OK)
            return 1;
    }
    rvx_file_close(p, f);
    return 0;
}

int rvx_load_module(Pkg *p, u32 i)
{
    struct rvx_module *m = p->modules + i;
    if (m->loading)
        return CONFLICT;
    if (m->image)
        return OK;
    m->loading = READING;
    rvx_trace(RV_TRACE_LOAD_BEGIN, p->owner);
    File *file;
    int ok = 0;
    /* A file in the cache holds it, and a drop would then free nothing. */
    rvx_trim_bitmaps(p->catalog[i].size);
    if (rvx_open_module(p, i, &file)) {
        struct module_header header;
        ok = rvx_read_exact(p, file, &header, sizeof header) &&
             link_module(p, i, &header, &file);
        rvx_file_close(p, file);
    }
    /* A module that never ran has no timers, hooks or posts. Any task may load one,
     * and only the UI task may walk the timers. */
    if (!ok && m->loading == READING)
        free_image(p, m);
    else if (!ok)
        release(p, m);
    m->loading = 0;
    rvx_trace(RV_TRACE_LOAD_END, p->owner);
    return ok ? OK : NOT_FOUND;
}

int rvx_load(Pkg *p, u32 i)
{
    if (i >= p->manifest->modules || p->records[i].trigger != 2)
        return BAD_ARGUMENT;
    p->modules[i].pending_unload = 0;
    return rvx_load_module(p, i);
}

void rvx_unload(Pkg *p, u32 i, u32 caller)
{
    if (i && i < p->manifest->modules && p->records[i].trigger == 2 &&
        p->records[i].preload != 0 && !p->modules[i].loading) {
        struct rvx_module *m = p->modules + i;
        /* The module's own code returns into its image after the call. */
        int own = caller - (u32)(uintptr_t)m->image < m->size;
        if (own || rvx_module_open(p, i)) {
            m->pending_unload = 1;
            if (own)
                rvx_retire_later();
            return;
        }
        release(p, m);
    }
}

void rvx_unload_pending(void)
{
    for (Pkg *p = rvx_packages; p; p = p->next)
        for (u32 i = 1; p->state == 2 && i < p->manifest->modules; i++)
            if (p->modules[i].pending_unload && !rvx_module_open(p, i))
                release(p, p->modules + i);
}

const void *rvx_service(Pkg *p, u32 i)
{
    return i < p->manifest->modules && p->modules[i].desc ? p->modules[i].desc->service
                                                          : NULL;
}

/* The main module's service of a running extension; NULL while it unloads. */
const void *rvx_extension_service(const char *id)
{
    for (Pkg *p = rvx_packages; id && p; p = p->next)
        if (reprise_string_equal(p->id, id))
            return p->state == 2 && !p->modules[0].loading ? rvx_service(p, 0) : NULL;
    return NULL;
}

RVX_BOOT static void stop(Pkg *p)
{
    for (u32 i = p->manifest->modules; i; i--)
        release(p, p->modules + i - 1);
    rvx_cleanup(p);
    rvx_text_release(p);
}

RVX_BOOT static int start(Pkg *p)
{
    if (p->state)
        return p->state == 2;
    p->state = 1;
    p->failure = RVX_RUNNING;
    p->holder = NULL;
    /* The pool stays when the start fails: Extensions names the package
     * from it. */
    if (!rvx_text_load(p))
        goto failed;
    const char *folder = p->strings + p->manifest->content;
    for (unsigned j = 0; j < p->manifest->content_count; j++) {
        for (Pkg *other = rvx_packages; other; other = other->next) {
            if (other->state != 2)
                continue;
            const char *name = other->strings + other->manifest->content;
            for (unsigned n = 0; n < other->manifest->content_count; n++) {
                if (reprise_string_equal(folder, name)) {
                    p->failure = RVX_FAIL_CONFLICT;
                    p->holder = other;
                    goto failed;
                }
                while (*name++) {
                }
            }
        }
        while (*folder++) {
        }
    }
    const char *s = p->strings + p->manifest->libraries;
    for (u32 i = 0; i < p->manifest->library_count; i++) {
        u32 hash = rvx_hash(s);
        Pkg *lib = library(hash);
        if (hash != REPRISE_LIBRARY_HASH && (!lib || !start(lib)) && !optional(p, i)) {
            p->failure = RVX_FAIL_NO_LIBRARY;
            p->library = (uint8_t)i;
            goto failed;
        }
        while (*s++) {
        }
    }
    rvx_settings_load(p);
    rvx_preload_assets(p);
    if (rvx_load_module(p, 0) != OK)
        goto failed;
    for (u32 i = 1; i < p->manifest->modules; i++)
        if (!p->records[i].preload && rvx_load_module(p, i) != OK)
            goto failed;
    p->state = 2;
    rvx_log_refresh(p);
    rvx_content_create(p);
    if (p->modules[0].desc && p->modules[0].desc->changed) {
        u32 outer = rvx_enter(p);
        p->modules[0].desc->changed(0xffff);
        rvx_leave(outer);
    }
    return 1;
failed:
    if (p->failure == RVX_RUNNING)
        p->failure = RVX_FAIL_LOAD;
    stop(p);
    p->state = 3;
    return 0;
}

/* Whether a started package lists library `lib`. */
RVX_BOOT static int in_use(const Pkg *lib)
{
    u32 hash = rvx_hash(lib->id);
    for (const Pkg *p = rvx_packages; p; p = p->next) {
        if (p->state != 2)
            continue;
        const char *s = p->strings + p->manifest->libraries;
        for (u32 i = 0; i < p->manifest->library_count; i++) {
            if (rvx_hash(s) == hash)
                return 1;
            while (*s++) {
            }
        }
    }
    return 0;
}

/* Finds, checks and starts the extensions. */
RVX_BOOT static void load_extensions(void)
{
    rvx_find_packages();
    rvx_quarantine();
    rvx_refresh_startup();
    for (Pkg *p = rvx_packages; p; p = p->next) {
        p->boot_disabled = p->disabled;
        if (p->disabled && !p->state) {
            p->state = 3;
            /* Extensions names it from the pool; a failed read leaves the
             * manifest's English. */
            rvx_text_load(p);
            p->failure = RVX_FAIL_DISABLED;
        }
    }
    u32 total = 0, done = 0;
    for (Pkg *p = rvx_packages; p; p = p->next)
        total++;
    /* A library starts with the first extension that lists it, and stops
     * again when every such extension failed. */
    for (Pkg *p = rvx_packages; p; p = p->next) {
        if (!is_library(p->manifest))
            start(p);
        rvx_boot_progress_extensions(++done, total);
    }
    for (Pkg *p = rvx_packages; p; p = p->next)
        if (p->state == 2 && is_library(p->manifest) && !in_use(p)) {
            stop(p);
            p->state = 0;
        }
    rvx_libraries_settle();
    rvx_trim_packages();
}

RVX_BOOT static void boot(const void *preferences)
{
    rvx_text_boot(preferences);
    /* The interrupt can first report a held key after extensions start. */
    u32 polled = reprise_wheel_poll();
    u32 held = *(volatile u32 *)(ADDR_WheelState + WheelState_buttons);
    int safe = ((polled | held) & WheelButton_Previous) != 0;
    rvx_boot_progress_bind(safe);
    rvx_font_lock_bind();
    rvx_memory_bind();
    rvx_artwork_bind();
    rvx_disk_bind();
    rvx_fat_info_bind();
    rvx_library_step_bind();
    rvx_alarms_bind();
    rvx_posts_bind();
    if (safe)
        rvx_safe_mode_start();
    else
        load_extensions();
    rvx_fat_names_bind();
    rvx_install_menus();
    rvx_indicators_bind();
    rvx_cache_bitmaps();
    rvx_boot_files_end();
}

/* The start-up code is in memory. */
static uint8_t boot_code;

void rvx_boot(const void *preferences)
{
    static int booted;
    if (booted)
        return;
    booted = 1;
    boot(preferences);
    boot_code = 1;
}

/* At the UI task's first message, after the start. */
void rvx_boot_end(void)
{
    if (!boot_code)
        return;
    boot_code = 0;
    rvx_boot_progress_end();
    rvx_safe_mode_menu();
    /* gate.c rounds the image up to 8 bytes, as Apple's heap already does. */
    osos_import_shrink((void *)&rvx_exports, rvx_kept_bytes());
}

void rvx_release_screen(Pkg *p, u32 index)
{
    release(p, p->modules + index);
}
