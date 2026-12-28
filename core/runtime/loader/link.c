/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/loader/package.h"
#include "resident/cfw.h"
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
                return 0;
            p->core_libraries |= (uint16_t)(1u << index);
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
                    !cfw_string_equal(p->id, RVX_MANAGER_ID))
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

int rvx_link_module(Pkg *p, u32 index, const struct module_header *h, File **source)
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
        if (!rvx_read_exact(p, file, &imp, sizeof imp) || (imp.offset & 2) ||
            (imp.offset & ~3u) > code - 4 ||
            !resolve(p, &imp, (u32 *)(m->image + (imp.offset & ~3u))))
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
    cfw_rvx_sync(m->image, m->image + code);
    typedef const struct rvx_descriptor *(*entry_fn)(Pkg *);
    m->loading = RVX_RUNNING_CODE;
    u32 outer = rvx_enter(p);
    const struct rvx_descriptor *d = ((entry_fn)(m->image + h->entry))(p);
    rvx_leave(outer);
    p->failure = RVX_RUNNING; /* what the entry tried and carried on without */
    if (!d)
        return index != 0 || rvx_is_library(p->manifest);
    if (!within(m, d, 1, sizeof *d) || d->size != sizeof *d ||
        !within(m, d->hooks, d->count, sizeof *d->hooks) ||
        !within(m, d->settings, d->setting_count, sizeof *d->settings) ||
        !within(m, d->screens, d->screen_count, sizeof(struct screen)) ||
        !within(m, d->entries, d->entry_count, sizeof(struct menu_entry)) ||
        (index == 0 && !rvx_entries_valid(p, d->entries, d->entry_count)) ||
        (index && (d->indicator_count || d->ready)) ||
        !within(m, d->indicators, d->indicator_count, sizeof(struct rv_indicator)))
        return 0;
    const struct screen *screens = d->screens;
    for (u32 i = 0; i < d->screen_count; i++)
        if (screens[i].kind == RV_SCREEN_KIND_NONE ||
            screens[i].kind > RV_SCREEN_KIND_STATUS ||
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
