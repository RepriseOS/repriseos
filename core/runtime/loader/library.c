/* SPDX-License-Identifier: GPL-3.0-only */

/* Core libraries: see struct rvx_library. A library is read from reprise.bin
 * while a module that imports from it loads: at boot, or behind the read of the
 * module's own file. A sleeping disk starts for it when the module comes from
 * the cache (cache.c). Nothing later
 * reads it again, except for medialist: a screen in place of a media list
 * needs it too. The moves library loads with a module that declares such a move. A
 * library may bind hooks and start timers and tasks: an
 * extension stays loaded until the restart, and so does the library it
 * imports from. The indicators, controls, events, log, trial and pager libraries need no
 * importer: see rvx_indicators_bind, rvx_controls_bind, rvx_places_bind, rvx_events_add, rvx_log_library, rvx_trial_library and
 * rvx_pager_library. The log library is the one a Logging switch reads after the
 * boot. */

#include "runtime/internal.h"
#include "runtime/ui/pages.h"
#include "runtime/ui/screens.h"
#include "runtime/services/dark.h"
#include "runtime/services/ui_timer.h"
#include "osos.h"
#include "rv_events.h"
#include "manifest_lists.h"
#include "rvx_libraries.inc"

static struct {
    uint8_t *image;
    u32 bytes;
} loaded[RVX_LIBRARIES];

static const u32 names[RVX_LIBRARIES] = {RVX_LIBRARY_NAMES};
_Static_assert(RVX_LIBRARIES <= 32, "rvx_package.core_libraries has a bit per library");

const struct rvx_library *rvx_library_at(u32 index)
{
    return index < RVX_LIBRARIES ? (const struct rvx_library *)loaded[index].image
                                 : NULL;
}

RVX_BOOT static void unload(u32 index)
{
    rvx_cost(RVX_COST_LIBRARY_GONE, NULL, names[index], loaded[index].bytes);
    rvx_count_free(NULL, loaded[index].bytes);
    osos_import_free(loaded[index].image);
    loaded[index].image = NULL;
}

static int inside(const uint8_t *image, const void *pointer, u32 stored)
{
    return (uintptr_t)pointer - (uintptr_t)image < stored;
}

/* Library `index`, read from the trailer when it is new; NULL on failure. */
static const struct rvx_library *load(u32 index)
{
    if (index >= RVX_LIBRARIES)
        return NULL;
    if (!loaded[index].image) {
        u32 bytes, stored;
        uint8_t *image = rvx_trailer_module(names[index], &bytes, &stored);
        if (!image)
            return NULL;
        const struct rvx_library *l = (const struct rvx_library *)image;
        if (stored < sizeof *l || l->magic != RVX_LIBRARY_MAGIC ||
            !inside(image, l->exports, stored) ||
            (l->forget && !inside(image, l->forget, stored)) ||
            (l->idle && !inside(image, l->idle, stored)) ||
            (l->calls && !inside(image, l->calls, stored))) {
            rvx_count_free(NULL, bytes);
            osos_import_free(image);
            return NULL;
        }
        /* Another task may ask for the library from here on (rvx_log_drain). */
        loaded[index].bytes = bytes;
        loaded[index].image = image;
        rvx_cost(RVX_COST_LIBRARY, NULL, names[index], bytes);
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

RVX_BOOT void rvx_libraries_settle(void)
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
RVX_BOOT void rvx_indicators_bind(void)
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

RVX_BOOT void rvx_controls_bind(void)
{
    for (const Pkg *p = rvx_packages; p; p = p->next) {
        const struct rvx_descriptor *d =
            p->state == 2 && !p->modules[0].loading ? p->modules[0].desc : NULL;
        if (!d || !d->controls || !d->control_count)
            continue;
        const struct rvx_library *l = load(RVX_LIBRARY_CONTROLS);
        if (l && l->calls)
            ((const struct rvx_controls_calls *)l->calls)->bind();
        return;
    }
}

void rvx_controls_ready(void)
{
    const struct rvx_library *l = rvx_library_at(RVX_LIBRARY_CONTROLS);
    if (l && l->calls)
        ((const struct rvx_controls_calls *)l->calls)->build();
}

void rvx_controls_refresh(Pkg *p)
{
    const struct rvx_library *l = rvx_library_at(RVX_LIBRARY_CONTROLS);
    if (l && l->calls)
        ((const struct rvx_controls_calls *)l->calls)->refresh(p);
}

void rvx_controls_page_left(struct frame *f, int back)
{
    const struct rvx_library *l = rvx_library_at(RVX_LIBRARY_CONTROLS);
    if (l && l->calls)
        ((const struct rvx_controls_calls *)l->calls)->page_left(f, back);
}

RVX_BOOT void rvx_places_bind(void)
{
    for (Pkg *p = rvx_packages; p; p = p->next) {
        const struct rvx_descriptor *d =
            p->state == 2 && !p->modules[0].loading ? p->modules[0].desc : NULL;
        if (d && d->bindings && d->binding_count && load(RVX_LIBRARY_PAGES))
            rvx_pages_library()->bind_places(p);
    }
}

_Static_assert((int)RVX_EVENT_COUNT == (int)RV_EVENT_COUNT,
               "the loader knows every event");

int rvx_events_add(Pkg *p, const struct rvx_module *m, uint32_t events, int background)
{
    const struct rvx_library *l = load(RVX_LIBRARY_EVENTS);
    return l &&
           ((const struct rvx_events_calls *)l->calls)->add(p, m, events, background);
}

void rvx_event_feed(uint32_t event, uint32_t value)
{
    const struct rvx_library *l = rvx_library_at(RVX_LIBRARY_EVENTS);
    if (l)
        ((const struct rvx_events_calls *)l->calls)->feed(event, value);
}

void rvx_events_deliver(void)
{
    const struct rvx_library *l = rvx_library_at(RVX_LIBRARY_EVENTS);
    if (l)
        ((const struct rvx_events_calls *)l->calls)->deliver();
}

void rvx_events_dark(int dark)
{
    const struct rvx_library *l = rvx_library_at(RVX_LIBRARY_EVENTS);
    if (l)
        ((const struct rvx_events_calls *)l->calls)->dark(dark);
}

void rvx_covers_rest(void)
{
    const struct rvx_library *l = rvx_library_at(RVX_LIBRARY_COVERS);
    if (l)
        ((const struct rvx_covers_calls *)l->calls)->rest();
}

void rvx_sleeps(void)
{
    rvx_files_sleep();
    rvx_ui_timers_sleep();
}

void rvx_woke(void)
{
    rvx_ui_timers_wake();
    rvx_files_wake();
    rvx_event_feed(RV_EVENT_WAKE, 0);
}

const struct rvx_media_list_calls *rvx_media_list_library(void)
{
    const struct rvx_library *l = rvx_library_at(RVX_LIBRARY_MEDIALIST);
    return l ? l->calls : NULL;
}

int rvx_media_list_need(Pkg *p)
{
    if (!load(RVX_LIBRARY_MEDIALIST))
        return 0;
    p->core_libraries |= 1u << RVX_LIBRARY_MEDIALIST;
    return 1;
}

const struct rvx_moves_calls *rvx_moves_library(void)
{
    const struct rvx_library *l = rvx_library_at(RVX_LIBRARY_MOVES);
    return l ? l->calls : NULL;
}

/* With the module, while the disk runs for it. A push never reads for a move. */
void rvx_moves_need(Pkg *p, const struct screen *screens, u32 count)
{
    for (const struct screen *s = screens; count--; s++)
        if (rvx_layers_wanted(s)) {
            if (load(RVX_LIBRARY_MOVES))
                p->core_libraries |= 1u << RVX_LIBRARY_MOVES;
            return;
        }
}

const struct rvx_pages_calls *rvx_pages_library(void)
{
    const struct rvx_library *l = rvx_library_at(RVX_LIBRARY_PAGES);
    return l ? l->calls : NULL;
}

int rvx_interface_role(const Pkg *p)
{
    const struct rvx_pages_calls *pages = rvx_pages_library();
    return pages ? pages->role(p) : RVX_INTERFACE_NONE;
}

const struct rvx_trial_calls *rvx_trial_library(int load_it)
{
    const struct rvx_library *l =
        load_it ? load(RVX_LIBRARY_TRIAL) : rvx_library_at(RVX_LIBRARY_TRIAL);
    return l ? l->calls : NULL;
}

/* The log library has no importer either: rvx_log_refresh (log.c) loads it
 * for a Logging switch that is on, and its idle answers 0. */
const struct rvx_log_calls *rvx_log_library(int load_it)
{
    const struct rvx_library *l =
        load_it ? load(RVX_LIBRARY_LOG) : rvx_library_at(RVX_LIBRARY_LOG);
    return l ? l->calls : NULL;
}

/* The pager library has no importer: paging.c loads it when a library that
 * pages starts to import, and its idle answers 0. */
const struct rvx_pager_calls *rvx_pager_library(int load_it)
{
    const struct rvx_library *l =
        load_it ? load(RVX_LIBRARY_PAGER) : rvx_library_at(RVX_LIBRARY_PAGER);
    return l ? l->calls : NULL;
}
