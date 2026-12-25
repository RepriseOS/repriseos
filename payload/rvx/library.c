/* SPDX-License-Identifier: GPL-3.0-only */

/* Core libraries: see struct rvx_library. A library is read from reprise.bin
 * while a module that imports from it loads, which is a time the disk already
 * turns: at boot, or behind the read of the module's own file. Nothing later
 * reads it again. A library may bind hooks and start timers and tasks: an
 * extension stays loaded until the restart, and so does the library it
 * imports from. */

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

u32 rvx_library_export(u32 index, u32 symbol)
{
    if (index >= RVX_LIBRARIES)
        return 0;
    if (!loaded[index].image) {
        u32 stored;
        loaded[index].image = rvx_trailer_module(names[index], &loaded[index].bytes, &stored);
        if (!loaded[index].image)
            return 0;
        const struct rvx_library *l = rvx_library_at(index);
        if (stored < sizeof *l || l->magic != RVX_LIBRARY_MAGIC ||
            !inside(index, l->exports, stored) ||
            (l->forget && !inside(index, l->forget, stored)) ||
            (l->idle && !inside(index, l->idle, stored))) {
            unload(index);
            return 0;
        }
    }
    for (const struct rvx_library_export *e = rvx_library_at(index)->exports; e->name; e++)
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
