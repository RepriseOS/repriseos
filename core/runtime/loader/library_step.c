/* SPDX-License-Identifier: GPL-3.0-only */

/* Work an extension does before the music library loads: after disk mode, or
 * in a reload it asked for itself (rv_media_library_step_set). Apple's loading
 * task calls rvx_library_steps from the patched Library_LoadDatabases call,
 * with no library in memory. Screens, glyphs
 * and modules belong to the UI task, which polls the loading task and never
 * blocks on it, so the loading task may wait for it. */

#include "runtime/internal.h"
#include "runtime/ui/screen.h"
#include "runtime/hooks/core_sites.h"
#include "resident/patch.h"
#include "runtime/runtime.h"
#include "osos-2.0.5.h"
#include "rv_api.h"

enum { STEPS = 4, RETRY_TICKS = 10, RETRIES = 100 };

static struct step {
    Pkg *pkg;
    struct rv_library_step step;
} steps[STEPS];
static u32 step_count;

/* Why the next load runs, and for a reload the extension that asked. */
static enum { LOAD_OTHER, LOAD_DISK_MODE, LOAD_RELOAD } next_load;
static Pkg *reloader;

/* What the UI task does for the loading task, one call at a time. */
static struct {
    const struct step *step;
    enum rv_library_load reason;
    void (*run)(enum rv_library_load reason);
} job;
static void *answered, *pause;

int rvx_library_step(Pkg *p, const struct rv_library_step *step)
{
    if (!p || !step || step->size < sizeof *step || !step->wanted || !step->module ||
        step->module >= p->manifest->modules || p->records[step->module].trigger != 2)
        return BAD_ARGUMENT;
    for (u32 i = 0; i < step_count; i++)
        if (steps[i].pkg == p)
            return CONFLICT;
    if (step_count == STEPS)
        return NO_MEMORY;
    if (!answered)
        answered = NATIVE_CALL(Semaphore_Create)();
    if (!pause)
        pause = NATIVE_CALL(Semaphore_Create)();
    if (!answered || !pause)
        return NO_MEMORY;
    steps[step_count].pkg = p;
    steps[step_count++].step = *step;
    return OK;
}

/* Drops the step of an extension whose main module goes. */
void rvx_forget_step(const Pkg *p, const struct rvx_module *m)
{
    if (m != p->modules)
        return;
    for (u32 i = 0; i < step_count; i++)
        if (steps[i].pkg == p) {
            step_count--;
            for (; i < step_count; i++)
                steps[i] = steps[i + 1];
        }
}

/* The disk-mode screen stops the artwork provider when it opens or shows again.
 * App_PrepareDiskMode has unloaded the provider until the library loads, and
 * Apple aborts on a stop then: its own screen never shows again before that. */
static u32 stop_artwork(void *provider, const void *next)
{
    if (!RV_FIELD(provider, MediaArtworkProvider_state, uint8_t))
        return 0;
    return rvx_next(next, (uintptr_t)provider, 0, 0, 0, 0, 0);
}

RVX_BOOT void rvx_library_step_bind(void)
{
    RVX_BOOT_DATA static const struct rvx_hook hook = {
        RV_CORE_SITE_DiskModeController_Activate_MediaArtworkProvider_Stop_call,
        (u32)stop_artwork, 0, RV_HOOK_MODE_FILTER, 0};
    rvx_bind_core(&hook);
}

/* A computer takes the disk: a reload it interrupted no longer counts. The
 * steps' screens cover Apple's disk-mode screen, which keeps its old text when
 * Apple switches it to Connected below them. */
void rvx_library_disk_mode(void)
{
    int closed = 0;
    for (u32 i = step_count; i--;)
        if (steps[i].step.screen && rvx_close(steps[i].pkg, steps[i].step.screen) == OK)
            closed = 1;
    if (closed)
        NATIVE_CALL(DiskModeController_ShowConnected)();
    next_load = LOAD_DISK_MODE;
    reloader = NULL;
    rvx_selection_reset();
}

void rvx_library_reloading(Pkg *p)
{
    next_load = LOAD_RELOAD;
    reloader = p;
    rvx_selection_reset();
}

/* UI task. Without the module the library loads as usual. Nothing opens over
 * Connected once a computer waits for the disk: the load after it runs the
 * steps. */
static void prepare(void *arg)
{
    (void)arg;
    const struct step *s = job.step;
    if (!rvx_library_step_stop() && s->step.wanted(job.reason)) {
        rv_extension_handle self = (rv_extension_handle)s->pkg;
        if (rvx_load(s->pkg, s->step.module) == OK) {
            const struct rv_library_work *work = rvx_service(s->pkg, s->step.module);
            if (work)
                job.run = work->run;
            if (!job.run)
                rvx_unload(s->pkg, s->step.module, 0);
        }
        if (!job.run) {
            rv_log_error(self, "library step: module %u did not load",
                         (unsigned)s->step.module);
        } else if (s->step.screen) {
            rvx_text_build();
            /* Also on a locked iPod: the end of the load closes the screen and opens the
             * lock screen. */
            if (!rvx_top_controller() ||
                rvx_open(s->pkg, s->step.screen, NULL, NULL) != OK)
                rv_log_error(self, "library step: screen %s did not open", s->step.screen);
        }
    }
    NATIVE_CALL(Semaphore_Post)(answered);
}

static void finish(void *arg)
{
    (void)arg;
    rvx_unload(job.step->pkg, job.step->step.module, 0);
    NATIVE_CALL(Semaphore_Post)(answered);
}

/* Runs `call` on the UI task and waits for it. 0 when the queue stays full. */
static int on_ui(void (*call)(void *))
{
    for (u32 i = 0; i < RETRIES; i++) {
        if (rv_ui_post((rv_extension_handle)job.step->pkg, call, NULL) == OK) {
            NATIVE_CALL(Semaphore_Wait)(answered);
            return 1;
        }
        NATIVE_CALL(Semaphore_WaitTimeout)(pause, RETRY_TICKS);
    }
    return 0;
}

static int pending(void)
{
    if (next_load == LOAD_OTHER)
        return 0;
    for (u32 i = 0; i < step_count; i++)
        if (next_load == LOAD_DISK_MODE || steps[i].pkg == reloader)
            return 1;
    return 0;
}

void rvx_library_steps(int (*skip)(void *), void *arg)
{
    int reload = next_load == LOAD_RELOAD, run = pending();
    /* Library_LoadDatabases mounts the volumes itself; a second mount is
     * harmless. The steps need them earlier. */
    if (run) {
        NATIVE_CALL(Library_MountBuiltInVolume)();
        run = !skip(arg);
    }
    next_load = LOAD_OTHER;
    for (u32 i = 0; run && i < step_count; i++) {
        Pkg *p = steps[i].pkg;
        if (reload && p != reloader)
            continue;
        job.step = steps + i;
        job.reason = reload ? RV_LIBRARY_LOAD_RELOAD : RV_LIBRARY_LOAD_DISK_MODE;
        job.run = NULL;
        if (!on_ui(prepare) || !job.run)
            continue;
        if (!rvx_library_step_stop()) {
            u32 outer = rvx_enter(p);
            job.run(job.reason);
            rvx_leave(outer);
        }
        rvx_log_drain(p);
        /* A module that stays costs memory until the next load. */
        on_ui(finish);
    }
    reloader = NULL;
}

/* Apple's importers ask the same way whether a computer wants the disk. */
int rvx_library_step_stop(void)
{
    void *app = *(void **)ADDR_App;
    return app && NATIVE_CALL(App_CancelLoadingForDiskMode)(app);
}
