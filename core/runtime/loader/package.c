/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/loader/package.h"
#include "runtime/loader/manifest_lists.h"
#include "runtime/runtime.h"
#include "runtime/host.h"
#include "runtime/services/text.h"
#include "resident/string_equal.h"
#include "resident/settings/store.h"
#include "resident/panic/recovery.h"
#include "osos.h"
#include "rv_debug.h"

_Static_assert(RVX_API == RV_API_VERSION, "RVX runtime and SDK versions must match");

Pkg *rvx_packages, *rvx_rejected;

u32 rvx_hash(const char *s)
{
    u32 h = 2166136261u;
    while (*s)
        h = (h ^ (uint8_t)*s++) * 16777619u;
    return h;
}

int rvx_is_library(const struct rvx_manifest *m)
{
    return (m->flags & RVX_MANIFEST_LIBRARY) != 0;
}

Pkg *rvx_library(u32 hash)
{
    for (Pkg *p = rvx_packages; p; p = p->next)
        if (rvx_is_library(p->manifest) && rvx_hash(p->id) == hash)
            return p;
    return NULL;
}

static void free_image(Pkg *p, struct rvx_module *m)
{
    if (!m->image)
        return;
    rvx_cost(RVX_COST_MODULE_GONE, p, (u32)(m - p->modules), m->size);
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
    rvx_trace(RV_TRACE_KIND_UNLOAD, p->owner);
    /* The `done` of work that saves may call the SDK, and may unload the module. */
    rvx_files_save(p, m);
    if (!m->image)
        return;
    m->loading = 1;
    /* The other jobs stop before unload, which may free what they use. The
     * module takes no new ones while it unloads. */
    rvx_drop_jobs(p, m);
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
        rvx_forget_look(p);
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

/* Hands the module the events its manifest lists. */
static int listen(Pkg *p, u32 i)
{
    struct rvx_lists lists;
    rvx_package_lists(p, &lists);
    u32 events = rvx_lists_events(&lists, i);
    const struct rvx_module *m = p->modules + i;
    if (!events)
        return 1;
    if (!m->desc || !m->desc->event) {
        p->refused = "it has events and no event callback";
        p->refused_at = 0;
        return 0;
    }
    if (rvx_events_add(p, m, events, p->background))
        return 1;
    p->failure = RVX_FAIL_NO_MEMORY;
    return 0;
}

int rvx_load_module(Pkg *p, u32 i)
{
    struct rvx_module *m = p->modules + i;
    if (m->loading)
        return CONFLICT;
    if (m->image)
        return OK;
    m->loading = RVX_READING;
    p->refused = NULL;
    p->refused_at = 0;
    rvx_trace(RV_TRACE_KIND_LOAD_BEGIN, p->owner);
    File *file;
    int ok = 0;
    /* A file in the cache holds it, and a drop would then free nothing. */
    rvx_trim_bitmaps(p->catalog[i].size);
    if (rvx_open_module(p, i, &file)) {
        struct module_header header;
        if (rvx_read_exact(p, file, &header, sizeof header))
            ok = rvx_link_module(p, i, &header, &file);
        else
            p->refused = "the file could not be read";
        rvx_file_close(p, file);
    } else {
        p->refused = "the file changed or could not be read";
    }
    if (ok)
        ok = listen(p, i);
    if (!ok)
        rvx_log_refused(p, i, p->state != 2);
    /* A module that never ran has no timers, hooks or posts. Any task may load one,
     * and only the UI task may walk the timers. */
    if (!ok && m->loading == RVX_READING)
        free_image(p, m);
    else if (!ok)
        release(p, m);
    m->loading = 0;
    rvx_cost(RVX_COST_MODULE, p, i, ok ? m->size : 0);
    rvx_trace(RV_TRACE_KIND_LOAD_END, p->owner);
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
        Pkg *lib = rvx_library(hash);
        if (!rvx_is_runtime_library(hash) && (!lib || !start(lib)) &&
            !rvx_optional(p, i)) {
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
    rvx_smooth_motion_refresh(p);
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

int rvx_is_interface(const Pkg *p)
{
    struct rvx_lists lists;
    return p->manifest && rvx_package_lists(p, &lists) == RVX_LISTS_OK &&
           rvx_lists_can(&lists, RVX_CAPABILITY_INTERFACE);
}

/* The library trial when an extension that may become an interface is about to
 * start. One that crashed or is turned off has a state by now and does not count. */
RVX_BOOT static const struct rvx_trial_calls *trial_of_boot(void)
{
    const Pkg *p = rvx_packages;
    while (p && (p->state || !rvx_is_interface(p)))
        p = p->next;
    return p ? rvx_trial_library(1) : NULL;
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
            p->failure = RVX_FAIL_DISABLED;
        }
    }
    const struct rvx_trial_calls *trial = trial_of_boot();
    if (trial)
        trial->boot(); /* turns off more of them */
    for (Pkg *p = rvx_packages; p; p = p->next)
        if (p->failure == RVX_FAIL_DISABLED) {
            /* Extensions names it from the pool; a failed read leaves the
             * manifest's English. */
            rvx_text_load(p);
            p->failure = RVX_FAIL_DISABLED;
        }
    u32 total = 0, done = 0;
    for (Pkg *p = rvx_packages; p; p = p->next)
        total++;
    /* A library starts with the first extension that lists it, and stops
     * again when every such extension failed. */
    for (Pkg *p = rvx_packages; p; p = p->next) {
        if (!rvx_is_library(p->manifest))
            start(p);
        rvx_boot_progress_extensions(++done, total);
    }
    for (Pkg *p = rvx_packages; p; p = p->next)
        if (p->state == 2 && rvx_is_library(p->manifest) && !in_use(p)) {
            stop(p);
            p->state = 0;
        }
    rvx_libraries_settle();
    if (trial)
        trial->started();
    rvx_trim_packages();
}

RVX_BOOT static void boot(const void *preferences)
{
    struct reprise_interface stored;
    const struct rvx_trial_calls *trial;
    rvx_note_ui_task();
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
    rvx_ready_bind();
    if (safe) {
        rvx_safe_mode_start();
        if (reprise_store_get(REPRISE_STORE_INTERFACES, &stored, sizeof stored) &&
            (trial = rvx_trial_library(1)))
            trial->ask_again();
    } else
        load_extensions();
    rvx_fat_names_bind();
    rvx_install_menus();
    rvx_indicators_bind();
    rvx_controls_bind();
    rvx_places_bind();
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
    rvx_cost(RVX_COST_MARK, NULL, 0, rvx_kept_bytes());
}

void rvx_release_screen(Pkg *p, u32 index)
{
    release(p, p->modules + index);
}
