/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/loader/package.h"
#include "runtime/loader/manifest_lists.h"
#include "runtime/runtime.h"
#include "runtime/services/text.h"
#include "resident/cfw.h"
#include "resident/settings/store.h"
#include "osos.h"
#include "rvx_libraries.inc"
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
    rvx_count_free(p, m->image_bytes);
    osos_import_free(m->image);
    m->image = NULL;
    m->image_bytes = 0;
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
        rv_log_error((rv_extension_handle)p, "%s has events and no event callback",
                     p->strings + p->records[i].name);
        return 0;
    }
    if (rvx_events_add(p, m, events, rvx_lists_can(&lists, RVX_CAPABILITY_BACKGROUND)))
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
    rvx_trace(RV_TRACE_KIND_LOAD_BEGIN, p->owner);
    File *file;
    int ok = 0;
    /* A file in the cache holds it, and a drop would then free nothing. */
    rvx_trim_bitmaps(p->catalog[i].size);
    if (rvx_open_module(p, i, &file)) {
        struct module_header header;
        ok = rvx_read_exact(p, file, &header, sizeof header) &&
             rvx_link_module(p, i, &header, &file);
        rvx_file_close(p, file);
    }
    if (ok)
        ok = listen(p, i);
    /* A module that never ran has no timers, hooks or posts. Any task may load one,
     * and only the UI task may walk the timers. */
    if (!ok && m->loading == RVX_READING)
        free_image(p, m);
    else if (!ok)
        release(p, m);
    m->loading = 0;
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
        if (cfw_string_equal(p->id, id))
            return p->state == 2 && !p->modules[0].loading ? rvx_service(p, 0) : NULL;
    return NULL;
}

static void stop(Pkg *p)
{
    for (u32 i = p->manifest->modules; i; i--)
        release(p, p->modules + i - 1);
    rvx_cleanup(p);
    rvx_text_release(p);
}

static int start(Pkg *p)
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
                if (cfw_string_equal(folder, name)) {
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
static int in_use(const Pkg *lib)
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
static const struct rvx_trial_calls *trial_of_boot(void)
{
    const Pkg *p = rvx_packages;
    while (p && (p->state || !rvx_is_interface(p)))
        p = p->next;
    return p ? rvx_trial_library(1) : NULL;
}

/* Finds, checks and starts the extensions. */
static void load_extensions(void)
{
    rvx_boot_files_begin();
    rvx_scan(&rvx_packages, "/Reprise/Extensions");
    Pkg **rejected = &rvx_rejected;
    for (Pkg **link = &rvx_packages; *link;) {
        Pkg *p = *link;
        struct osos_path path;
        osos_path_init(&path, p->path);
        void *f;
        int failure = RVX_FAIL_UNREADABLE;
        if (!osos_file_open(&path, 1, &f)) {
            failure = rvx_inspect(p, f);
            osos_file_close(f);
        }
        for (Pkg *prior = rvx_packages; !failure && prior != p; prior = prior->next)
            if (cfw_string_equal(prior->id, p->id))
                failure = RVX_FAIL_DUPLICATE;
        if (!failure) {
            link = &p->next;
            continue;
        }
        /* A rejected file keeps its record, without the manifest, to name
         * the file and why it was refused; the record counts to the core. */
        *link = p->next;
        if (p->manifest)
            osos_import_free(p->manifest);
        if (p->modules)
            osos_import_free(p->modules);
        u32 record = sizeof *p + 1;
        for (const char *c = p->path; *c; c++)
            record++;
        p->live = p->peak = 0;
        rvx_count_alloc(NULL, record);
        p->manifest = NULL;
        p->modules = NULL;
        p->sites = NULL;
        p->records = NULL;
        p->strings = NULL;
        p->catalog = NULL;
        p->failure = (uint8_t)failure;
        p->state = 3;
        p->next = NULL;
        *rejected = p;
        rejected = &p->next;
    }
    rvx_quarantine();
    cfw_rvx_refresh_startup();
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
    const struct rvx_trial_calls *trial = trial_of_boot();
    if (trial)
        trial->boot();
    /* A library starts with the first extension that lists it, and stops
     * again when every such extension failed. */
    for (Pkg *p = rvx_packages; p; p = p->next)
        if (!rvx_is_library(p->manifest))
            start(p);
    for (Pkg *p = rvx_packages; p; p = p->next)
        if (p->state == 2 && rvx_is_library(p->manifest) && !in_use(p)) {
            stop(p);
            p->state = 0;
        }
    rvx_libraries_settle();
    if (trial)
        trial->started();
}

void cfw_rvx_boot(const void *preferences)
{
    static int scanned;
    struct cfw_interface stored;
    const struct rvx_trial_calls *trial;
    if (scanned)
        return;
    scanned = 1;
    rvx_note_ui_task();
    rvx_text_boot(preferences);
    rvx_memory_bind();
    rvx_artwork_bind();
    rvx_disk_bind();
    rvx_fat_info_bind();
    rvx_library_step_bind();
    rvx_alarms_bind();
    rvx_posts_bind();
    rvx_ready_bind();
    /* The wheel interrupt keeps the pressed buttons in WheelState; Previous
     * held at start boots without extensions. */
    if (!(*(volatile u32 *)(ADDR_WheelState + WheelState_buttons) &
          WheelButton_Previous))
        load_extensions();
    else if (cfw_store_get(CFW_STORE_INTERFACES, &stored, sizeof stored) &&
             (trial = rvx_trial_library(1)))
        trial->ask_again();
    rvx_fat_names_bind();
    rvx_install_menus();
    rvx_indicators_bind();
    rvx_cache_bitmaps();
    rvx_boot_files_end();
}

void rvx_release_screen(Pkg *p, u32 index)
{
    release(p, p->modules + index);
}
