/* SPDX-License-Identifier: GPL-3.0-only */

/* Core libraries: see struct rvx_library. A library is read from reprise.bin
 * while a module that imports from it loads, which is a time the disk already
 * turns: at boot, or behind the read of the module's own file. Nothing later
 * reads it again. A library may bind hooks and start timers and tasks: an
 * extension stays loaded until the restart, and so does the library it
 * imports from. The indicators library has no importer: see
 * rvx_indicators_bind. */

#include "internal.h"
#include "osos.h"
#include "rvx_libraries.inc"

static struct {
    uint8_t *image;
    u32 bytes;
} loaded[RVX_LIBRARIES];

static const u32 names[RVX_LIBRARIES] = {RVX_LIBRARY_NAMES};
_Static_assert(RVX_LIBRARIES <= 8, "rvx_package.core_libraries has a bit per library");

const struct rvx_library *rvx_library_at(u32 index)
{
    return index < RVX_LIBRARIES ? (const struct rvx_library *)loaded[index].image : NULL;
}

static void unload(u32 index)
{
    rvx_count_free(NULL, loaded[index].bytes);
    osos_import_free(loaded[index].image);
    loaded[index].image = NULL;
}

static int inside(u32 index, const void *pointer, u32 stored)
{
    return (uintptr_t)pointer - (uintptr_t)loaded[index].image < stored;
}

/* Library `index`, read from the trailer when it is new; NULL on failure. */
static const struct rvx_library *load(u32 index)
{
    if (index >= RVX_LIBRARIES)
        return NULL;
    if (!loaded[index].image) {
        u32 stored;
        loaded[index].image = rvx_trailer_module(names[index], &loaded[index].bytes, &stored);
        if (!loaded[index].image)
            return NULL;
        const struct rvx_library *l = rvx_library_at(index);
        if (stored < sizeof *l || l->magic != RVX_LIBRARY_MAGIC ||
            !inside(index, l->exports, stored) ||
            (l->forget && !inside(index, l->forget, stored)) ||
            (l->idle && !inside(index, l->idle, stored)) ||
            (l->calls && !inside(index, l->calls, stored))) {
            unload(index);
            return NULL;
        }
    }
    return rvx_library_at(index);
}

u32 rvx_library_export(u32 index, u32 symbol)
{
    const struct rvx_library *l = load(index);
    if (!l)
        return 0;
    for (const struct rvx_library_export *e = l->exports; e->name; e++)
        if (e->name == symbol)
            return (u32)e->function;
    return 0;
}

void rvx_libraries_forget(Pkg *p, const struct rvx_module *m)
{
    /* The USB function closes before the PCM output it feeds. */
    for (u32 i = RVX_LIBRARIES; i--;)
        if (loaded[i].image && rvx_library_at(i)->forget)
            rvx_library_at(i)->forget(p, m);
}

void rvx_libraries_settle(void)
{
    for (u32 i = 0; i < RVX_LIBRARIES; i++) {
        if (!loaded[i].image)
            continue;
        int used = 0;
        for (const Pkg *p = rvx_packages; p && !used; p = p->next)
            used = p->state == 2 && (p->core_libraries >> i & 1);
        if (!used && (!rvx_library_at(i)->idle || rvx_library_at(i)->idle()))
            unload(i);
    }
}

/* The indicators library has no importer. It loads here, behind the boot's
 * extension loads and so after rvx_libraries_settle, and stays: its idle
 * answers 0 once the filter is bound. */
void rvx_indicators_bind(void)
{
    for (const Pkg *p = rvx_packages; p; p = p->next) {
        const struct rvx_descriptor *d =
            p->state == 2 && !p->modules[0].loading ? p->modules[0].desc : NULL;
        if (!d || !d->indicators || !d->indicator_count)
            continue;
        const struct rvx_library *l = load(RVX_LIBRARY_INDICATORS);
        if (l && l->calls)
            ((const struct rvx_indicators_calls *)l->calls)->bind();
        return;
    }
}

void rvx_indicators_refresh(Pkg *p)
{
    const struct rvx_library *l = rvx_library_at(RVX_LIBRARY_INDICATORS);
    if (l && l->calls)
        ((const struct rvx_indicators_calls *)l->calls)->refresh(p);
}
