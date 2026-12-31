/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/loader/package.h"
#include "resident/string_equal.h"
#include "osos.h"
#include "rvx_libraries.inc"
#include "rv_debug.h"
#include "rv_usb.h"
#include "reprise.h"

/* Bit 0 of an import's image offset: it may stay 0. */
enum { IMPORT_WEAK = 1 };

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

int rvx_is_runtime_library(u32 hash)
{
    return hash == REPRISE_LIBRARY_HASH;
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

/* Whether the manifest's library at `index` is optional: the package starts
 * without it. */
int rvx_optional(const Pkg *p, unsigned index)
{
    return index >=
           (unsigned)(p->manifest->library_count - p->manifest->optional_count);
}

/* A check of module loading failed. The package's log names it. */
static int refuse(Pkg *p, const char *reason)
{
    p->refused = reason;
    p->refused_at = 0;
    return 0;
}

/* The same for the screen or hook at `index`. */
static int refuse_at(Pkg *p, const char *reason, u32 index)
{
    p->refused = reason;
    p->refused_at = (uint16_t)(index + 1);
    return 0;
}

/* An import from the manifest's library at `index` found nothing: a weak one
 * stays 0, another fails the package for that library. */
static int unresolved(Pkg *p, unsigned index, int weak)
{
    if (weak)
        return 1;
    p->failure = RVX_FAIL_LIBRARY_SYMBOL;
    p->library = (uint8_t)index;
    return 0;
}

/* No manifest lists the library core. A package that needs an export this core
 * lacks is too new for it. An import from a core library fails the package
 * when the library does not load. */
static int resolve(Pkg *p, const struct symbol_import *imp, u32 *value)
{
    int weak = imp->offset & IMPORT_WEAK;
    *value = 0;
    if (imp->library == CORE_LIBRARY_HASH) {
        *value = find_export(core_exports, sizeof core_exports / sizeof *core_exports,
                             imp->symbol);
        if (*value - 1 < RVX_LIBRARIES) {
            u32 index = *value - 1;
            *value = rvx_library_export(index, imp->symbol);
            if (!*value)
                return refuse(p, "a core library did not load");
            if (!(p->core_libraries >> index & 1))
                rvx_cost(RVX_COST_USE, p, 0, index);
            p->core_libraries |= 1u << index;
        }
        if (!*value && !weak) {
            p->failure = RVX_FAIL_TOO_NEW;
            return 0;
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
                     *value == (u32)reprise_extension_startup_set) &&
                    !reprise_string_equal(p->id, RVX_MANAGER_ID))
                    *value = 0;
                return *value || unresolved(p, i, weak);
            }
            Pkg *lib = rvx_library(imp->library);
            if (lib && lib->state == 2) {
                const struct rvx_module *m = lib->modules;
                for (unsigned j = 0; j < m->export_count; j++)
                    if (m->exports[j].name == imp->symbol) {
                        *value = (u32)m->image + m->exports[j].offset;
                        return 1;
                    }
            }
            return unresolved(p, i, weak);
        }
        while (*s++) {
        }
    }
    return refuse(p, "it imports from a library the manifest does not list");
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

static const char bad_header[] = "its header is damaged";
static const char bad_relocation[] = "its relocations are damaged";
static const char unreadable[] = "the file could not be read";

static int screen_valid(Pkg *p, const struct rvx_module *m, const struct screen *s, u32 i)
{
    if (s->kind == RV_SCREEN_KIND_NONE || s->kind > RV_SCREEN_KIND_STATUS)
        return refuse_at(p, "unknown kind of screen", i);
    if (s->kind == RV_SCREEN_KIND_LIST &&
        !within(m, s->list.rows, s->list.count, sizeof(struct row)))
        return refuse_at(p, "rows outside the module in screen", i);
    if (s->kind == RV_SCREEN_KIND_CANVAS && !valid_background(m, s->canvas.background))
        return refuse_at(p, "bad canvas.background in screen", i);
    if ((s->kind == RV_SCREEN_KIND_CHOICE || s->kind == RV_SCREEN_KIND_SLIDER ||
         s->kind == RV_SCREEN_KIND_MULTI_CHOICE) &&
        !s->choice.labels && s->choice.count)
        return refuse_at(p, "no labels in screen", i);
    if (s->kind == RV_SCREEN_KIND_TEXT && !s->text.lines && s->text.count)
        return refuse_at(p, "no lines in screen", i);
    return 1;
}

static int descriptor_valid(Pkg *p, u32 index, const struct rvx_module *m,
                            const struct rvx_descriptor *d)
{
    if (!within(m, d, 1, sizeof *d))
        return refuse(p, "the descriptor lies outside the module");
    if (d->size != sizeof *d)
        return refuse(p, "the descriptor has the size of another API");
    if (!within(m, d->hooks, d->count, sizeof *d->hooks))
        return refuse(p, "the hooks lie outside the module");
    if (!within(m, d->settings, d->setting_count, sizeof *d->settings))
        return refuse(p, "the settings lie outside the module");
    if (!within(m, d->screens, d->screen_count, sizeof(struct screen)))
        return refuse(p, "the screens lie outside the module");
    if (!within(m, d->entries, d->entry_count, sizeof(struct menu_entry)))
        return refuse(p, "the menu entries lie outside the module");
    if (index == 0 && !rvx_entries_valid(p, d->entries, d->entry_count))
        return refuse(p, "a menu entry has a bad place");
    if (index && (d->indicator_count || d->control_count || d->ready))
        return refuse(p, "only the main module may have indicators, controls and ready");
    if (!within(m, d->indicators, d->indicator_count, sizeof(struct rv_indicator)))
        return refuse(p, "the indicators lie outside the module");
    if (!within(m, d->controls, d->control_count, sizeof(struct rv_control)))
        return refuse(p, "the controls lie outside the module");
    const struct screen *screens = d->screens;
    for (u32 i = 0; i < d->screen_count; i++)
        if (!screen_valid(p, m, screens + i, i))
            return 0;
    return rvx_stock_rows_valid(p, screens, d->screen_count, index == 0) ||
           refuse(p, "a stock row is unknown, listed twice or taken");
}

int rvx_link_module(Pkg *p, u32 index, const struct module_header *h, File **source)
{
    File *file = *source;
    struct rvx_module *m = p->modules + index;
    u32 bytes = p->catalog[index].size - sizeof *h;
    if ((h->text | h->data | h->bss) & 3 || h->text < 4 || h->text > MAX_IMAGE ||
        h->data > MAX_IMAGE - h->text || h->bss > MAX_IMAGE - h->text - h->data ||
        h->entry >= h->text || (h->entry & 3) == 2)
        return refuse(p, bad_header);
    u32 code = h->text + h->data;
    if (code > bytes || h->relocs > (bytes - code) / 4)
        return refuse(p, bad_header);
    bytes -= code + 4 * h->relocs;
    if (h->imports > bytes / sizeof(struct symbol_import))
        return refuse(p, bad_header);
    bytes -= h->imports * sizeof(struct symbol_import);
    if (bytes % 8 || h->exports != bytes / 8 || h->exports > UINT16_MAX)
        return refuse(p, bad_header);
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
        return refuse(p, unreadable);
    u32 offsets[32], previous = 0;
    for (u32 done = 0; done < h->relocs;) {
        u32 count = h->relocs - done;
        if (count > sizeof offsets / sizeof *offsets)
            count = sizeof offsets / sizeof *offsets;
        if (!rvx_read_exact(p, file, offsets, count * sizeof *offsets))
            return refuse(p, unreadable);
        for (u32 i = 0; i < count; i++) {
            u32 off = offsets[i];
            if ((off & 3) || off > code - 4 || ((done || i) && off <= previous))
                return refuse(p, bad_relocation);
            u32 *word = (void *)(m->image + off);
            if (*word > m->size)
                return refuse(p, bad_relocation);
            *word += (uintptr_t)m->image;
            previous = off;
        }
        done += count;
    }
    for (u32 i = 0; i < h->imports; i++) {
        struct symbol_import imp;
        if (!rvx_read_exact(p, file, &imp, sizeof imp))
            return refuse(p, unreadable);
        if ((imp.offset & 2) || (imp.offset & ~3u) > code - 4)
            return refuse(p, "an import lies outside the module");
        if (!resolve(p, &imp, (u32 *)(m->image + (imp.offset & ~3u))))
            return 0;
    }
    m->exports = (void *)(m->image + m->size);
    if (bytes && !rvx_read_exact(p, file, m->exports, bytes))
        return refuse(p, unreadable);
    for (u32 i = 0; i < h->exports; i++)
        if (m->exports[i].offset >= m->size)
            return refuse(p, "an export lies outside the module");
    rvx_file_close(p, file);
    *source = NULL;
    rvx_sync(m->image, m->image + code);
    typedef const struct rvx_descriptor *(*entry_fn)(Pkg *);
    m->loading = RVX_RUNNING_CODE;
    u32 outer = rvx_enter(p);
    const struct rvx_descriptor *d = ((entry_fn)(m->image + h->entry))(p);
    rvx_leave(outer);
    p->failure = RVX_RUNNING; /* what the entry tried and carried on without */
    if (!d)
        return index != 0 || rvx_is_library(p->manifest) ||
               refuse(p, "rv_module_entry returned NULL");
    if (!descriptor_valid(p, index, m, d))
        return 0;
    m->desc = d;
    rvx_moves_need(p, d->screens, d->screen_count);
    for (u32 i = 0; i < d->count; i++)
        if (rvx_bind_reason(p, d->hooks + i) != OK)
            return refuse_at(p, "could not bind hook", i);
    return 1;
}
