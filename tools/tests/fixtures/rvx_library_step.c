/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#define _Static_assert(...)
#include "../../../core/runtime/internal.h"
#include "../../../core/runtime/ui/screen.h"
#include "../../../core/resident/patch.h"
#include "../../../rvx-sdk/osos-2.0.5.h"
#undef _Static_assert
#undef NATIVE_CALL
#define NATIVE_CALL(name) test_##name
static int mounted, skip_result, skips, busy_posts, posted, pauses, loads, unloads, drains;
static int load_fails, no_service, accept = 1, runs, order;
static enum rv_library_load seen;
static Pkg *ran;
static char pushed[8];

static void *test_Semaphore_Create(void) { return &posted; }
static void test_Semaphore_Post(void *s) { assert(s); posted++; }
static void test_Semaphore_Wait(void *s) { assert(s && posted-- == 1); }
static int test_Semaphore_WaitTimeout(void *s, uint32_t t) { assert(s && t); return !++pauses; }
static int test_Library_MountBuiltInVolume(void) { return mounted++; }
static int connected;
static int test_DiskModeController_ShowConnected(void) { return ++connected; }
static int stop_after = -1; /* stop checks until a computer waits */
static int test_App_CancelLoadingForDiskMode(void *app)
{
    (void)app;
    return stop_after >= 0 && !(stop_after && stop_after--);
}
#undef ADDR_App
static void *app_object;
#define ADDR_App (&app_object)
/* The hook holds its handler in 32 bits, too few for a host address. */
struct test_hook {
    uintptr_t site, value;
    int priority, mode, reserved;
};
#define rvx_hook test_hook
#define u32 uintptr_t
#define rvx_bind_core(hook) ((void)(hook))
#include "../../../core/runtime/loader/library_step.c"
#undef u32
#undef rvx_hook
#undef rvx_bind_core
static int stops;
u32 rvx_next(const void *next, u32 a, u32 b, u32 c, u32 d, u32 e, u32 f)
{
    assert(!next && a && !b && !c && !d && !e && !f);
    return ++stops;
}

static int selections;

void rvx_selection_reset(void)
{
    selections++;
}
static struct rvx_manifest manifest = {.modules = 2};
static const struct module_record records[] = {{.trigger = 0}, {.trigger = 2}};
static struct rvx_module modules[2][2];
static Pkg first = {.manifest = &manifest, .records = records, .modules = modules[0]};
static Pkg second = {.manifest = &manifest, .records = records, .modules = modules[1]};
static Pkg *loading;

int rv_ui_post(rv_extension_handle self, void (*callback)(void *), void *arg)
{
    assert(self);
    if (busy_posts) {
        busy_posts--;
        return NO_MEMORY;
    }
    callback(arg);
    return OK;
}
void rvx_text_build(void) { assert(mounted); }
static int no_screen;
void *rvx_top_controller(void) { return &no_screen; }
int rvx_open(Pkg *p, const char *id, void *arg, void *controller)
{
    assert(p && !arg && !controller);
    strcpy(pushed, id);
    return no_screen ? NOT_FOUND : OK;
}
static int closes, screen_open;
int rvx_close(Pkg *p, const char *id)
{
    assert(p && id);
    closes++;
    return screen_open ? OK : NOT_FOUND;
}
int rvx_load(Pkg *p, u32 i)
{
    assert(i == 1 && mounted);
    if (load_fails)
        return NOT_FOUND;
    loading = p;
    loads++;
    return OK;
}
static void run(enum rv_library_load reason)
{
    seen = reason;
    ran = loading;
    runs++;
    order = order * 10 + (loading == &first ? 1 : 2);
}
static const struct rv_library_work work = {run};
const void *rvx_service(Pkg *p, u32 i)
{
    (void)p;
    (void)i;
    return no_service ? NULL : &work;
}
void rvx_unload(Pkg *p, u32 i, u32 caller)
{
    assert(p == loading && i == 1 && !caller);
    unloads++;
}
u32 rvx_enter(const Pkg *p) { (void)p; return 0; }
void rvx_leave(u32 outer) { (void)outer; }
int rvx_log_drain(Pkg *p) { (void)p; return drains++; }

static int logged;
uint32_t rv_log_write(rv_extension_handle self, uint32_t level, const char *format, ...)
{
    assert(self && level == RV_LOG_LEVEL_ERROR && format);
    return ++logged;
}

static int wanted(enum rv_library_load reason) { (void)reason; return accept; }
static int skip(void *arg)
{
    assert(arg == &skips && mounted);
    skips++;
    return skip_result;
}
static int load(void)
{
    runs = loads = unloads = mounted = skips = order = 0;
    rvx_library_steps(skip, &skips);
    assert(loads == unloads && posted == 0);
    return runs;
}

int main(void)
{
    struct rv_library_step step = {sizeof step, 1, "import", wanted};
    /* No step: the load stays as Apple's, without a mount. */
    rvx_library_disk_mode();
    assert(selections == 1);
    assert(!load() && !mounted && !skips);

    struct rv_library_step bad = step;
    bad.module = 0;
    assert(rvx_library_step(&first, &bad) == BAD_ARGUMENT);
    bad = step;
    bad.wanted = NULL;
    assert(rvx_library_step(&first, &bad) == BAD_ARGUMENT);
    assert(rvx_library_step(&first, &step) == OK);
    assert(rvx_library_step(&first, &step) == CONFLICT);
    assert(rvx_library_step(&second, &step) == OK);

    /* Disk mode runs every step in turn, once. */
    closes = connected = 0;
    rvx_library_disk_mode();
    assert(closes == 2 && !connected);
    /* An interrupted step's screen gives way to Connected. */
    screen_open = 1;
    rvx_library_disk_mode();
    assert(connected == 1);
    screen_open = 0;
    assert(load() == 2 && order == 12 && seen == RV_LIBRARY_LOAD_DISK_MODE);
    assert(!strcmp(pushed, "import") && drains == 2);
    assert(!load() && !mounted);

    /* A reload runs only its own extension's step. */
    rvx_library_reloading(&second);
    assert(load() == 1 && ran == &second && seen == RV_LIBRARY_LOAD_RELOAD);
    static Pkg other;
    rvx_library_reloading(&other);
    assert(!load() && !mounted);
    /* A computer that interrupts the reload makes it a disk-mode load. */
    rvx_library_reloading(&second);
    rvx_library_disk_mode();
    assert(load() == 2 && seen == RV_LIBRARY_LOAD_DISK_MODE);

    /* A restart request drops the work for this load only. */
    skip_result = 1;
    rvx_library_disk_mode();
    assert(!load() && mounted && skips == 1);
    skip_result = 0;
    assert(!load());

    /* Declined, a module that does not load, one without the service. */
    accept = 0;
    rvx_library_disk_mode();
    assert(!load() && !loads);
    accept = 1;
    load_fails = 1;
    rvx_library_disk_mode();
    assert(!load());
    load_fails = 0;
    no_service = 1;
    rvx_library_disk_mode();
    assert(!load() && loads == 2);
    no_service = 0;

    /* A full queue is tried again, then skipped without a wait. */
    busy_posts = 3;
    pauses = 0;
    rvx_library_disk_mode();
    assert(load() == 2 && pauses == 3);
    rvx_forget_step(&second, &modules[1][1]);
    rvx_forget_step(&second, &modules[1][0]);
    busy_posts = RETRIES;
    rvx_library_disk_mode();
    assert(!load());

    /* A screen that does not open is logged, and the work still runs. */
    logged = 0;
    no_screen = 1;
    rvx_library_disk_mode();
    assert(load() == 1 && logged == 1);
    no_screen = 0;

    /* A computer that waits already: nothing opens or runs. Once it comes
     * while the module loads: the module goes again without its work. */
    assert(rvx_library_step(&second, &step) == OK);
    app_object = &app_object;
    stop_after = 0;
    *pushed = 0;
    rvx_library_disk_mode();
    assert(!load() && !loads && !*pushed);
    stop_after = 1;
    rvx_library_disk_mode();
    assert(!load() && loads == 1);
    /* During the first of two steps: the second does not start. */
    stop_after = 2;
    rvx_library_disk_mode();
    assert(load() == 1 && order == 1);
    app_object = NULL;
    stop_after = 0;

    /* The unloaded artwork provider is not stopped a second time. */
    static uint8_t provider[MediaArtworkProvider_state + 1];
    stop_artwork(provider, NULL);
    assert(!stops);
    provider[MediaArtworkProvider_state] = 1;
    stop_artwork(provider, NULL);
    assert(stops == 1);

    assert(!rvx_library_step_stop());
    app_object = &app_object;
    assert(rvx_library_step_stop() == 1);
    return 0;
}
