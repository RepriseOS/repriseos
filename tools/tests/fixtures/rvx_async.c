/* SPDX-License-Identifier: GPL-3.0-only */
/* The queue of rv_file_async: when work runs, what a cancel and an unload drop,
 * what a save waits for, and disk mode. */
#include <assert.h>
#include <setjmp.h>
#include <stdlib.h>
#define _Static_assert(...)
#include "../../../core/runtime/services/files.h"
#include "../../../core/apple/osos.h"
#include "../../../core/resident/patch.h"
#include "../../../rvx-sdk/osos-2.0.5.h"
#include "../../../rvx-sdk/rv_api.h"
#undef _Static_assert
#undef PATCH_ARM
#define PATCH_ARM
#undef NATIVE_CALL
#define NATIVE_CALL(name) name
static uint8_t app_state[App_disk_mode_state + 1];
static void *app = app_state;
#undef ADDR_App
#define ADDR_App ((uintptr_t)&app)
#define osos_import_alloc(bytes) (no_memory ? NULL : calloc(1, bytes))
#define osos_import_free free
static int no_memory;
#include "../../../core/runtime/services/async.c"

Pkg *rvx_packages;

static int locked;

u32 rvx_lock(void)
{
    assert(!locked);
    locked = 1;
    return 0;
}

void rvx_unlock(u32 s)
{
    (void)s;
    assert(locked);
    locked = 0;
}

static const Pkg *entered;

u32 rvx_enter(const Pkg *p)
{
    entered = p;
    return 0;
}

void rvx_leave(u32 outer)
{
    (void)outer;
    entered = NULL;
}

static u32 core_bytes;

void rvx_count_alloc(Pkg *p, u32 bytes)
{
    *(p ? &p->live : &core_bytes) += bytes;
}

void rvx_count_free(Pkg *p, u32 bytes)
{
    *(p ? &p->live : &core_bytes) -= bytes;
}

static int on_worker, noted, detached, disk_runs, log_lines;

void rvx_note_file_task(void)
{
    noted = 1;
}

int rvx_on_file_task(void)
{
    return on_worker;
}

void rvx_files_detach(Pkg *p)
{
    assert(p && hold == HOLD_BEGUN);
    detached++;
}

int rvx_disk_running(void)
{
    return disk_runs;
}

static const void *logged;

uint32_t(rv_log_write)(rv_extension_handle self, uint32_t level, const char *format, ...)
{
    assert(level == RV_LOG_LEVEL_ERROR && format);
    logged = self;
    log_lines++;
    return 0;
}

/* The post waits until deliver() plays the UI task's next event. */
static void (*posted)(void);

void rvx_post_core(enum rvx_core_post place, void (*call)(void))
{
    assert(place == RVX_CORE_POST_FILES && on_worker && !locked);
    posted = call;
}

static void deliver(void)
{
    void (*call)(void) = posted;
    posted = NULL;
    if (call)
        call();
}

static int posts;
static jmp_buf idle;

void *Semaphore_Create(void)
{
    return &posts;
}

void *Process_SpawnLevel(const char *name, int (*fn)(int, char **), u32 stack, u32 level)
{
    assert(name && fn == worker_main && stack && level == 1);
    return &posts;
}

void Semaphore_Wait(void *sem)
{
    assert(sem == &posts);
    if (!posts)
        longjmp(idle, 1);
    posts--;
}

void Semaphore_Post(void *sem)
{
    assert(sem == &posts && !locked);
    posts++;
}

static void run_worker(void)
{
    on_worker = 1;
    if (!setjmp(idle))
        worker_main(0, NULL);
    on_worker = 0;
}

static u32 clock_us;
static int stuck; /* the work that runs does not end */
static struct job *running_job;

uint32_t Clock_GetMicroseconds(void)
{
    return clock_us;
}

/* The UI task waits: the file task runs, or ends what a test left running. */
void Scheduler_YieldOrDelay(u32 delay)
{
    assert(delay == 1 && !on_worker && !locked);
    clock_us += 1000;
    if (stuck)
        return;
    if (running_job) {
        running_job->state = JOB_ENDED;
        running_job = NULL;
        return;
    }
    run_worker();
}

static Pkg pkg, other;
static int works, dones, last_result;
static void *order[16];
static unsigned ordered;

static int work(void *arg)
{
    assert(on_worker && !locked && !hold && !resting);
    order[ordered++ % 16] = arg;
    return ++works;
}

static void done(void *arg, int result)
{
    (void)arg;
    assert(!on_worker && !locked && entered == &pkg);
    dones++;
    last_result = result;
}

static char data[4], second[4];
static int again;

static void more(void *arg, int result)
{
    done(arg, result);
    if (again) {
        again--;
        assert(rvx_file_async(&pkg, RV_FILE_WHEN_DISK_RUNS, work, more, arg) == OK);
    }
}

static int startup_saves, logging_saves, asks_again;

void rvx_startup_save(void)
{
    startup_saves++;
    if (asks_again) {
        asks_again = 0;
        saves_asked++; /* a switch moves while the file is written */
    }
}

void rvx_switches_save(void)
{
    logging_saves++;
}

/* The switches of Settings > Extensions. */
static void test_switches(void)
{
    rvx_save_soon();
    rvx_save_soon(); /* one pass serves both */
    assert(!startup_saves);
    assert(rvx_finish_saves());
    assert(startup_saves == 1 && logging_saves == 1 && saves_done == saves_asked);
    rvx_finish_saves();
    assert(startup_saves == 1);

    /* A request made during a save gets a save of its own. */
    asks_again = 1;
    rvx_save_soon();
    run_worker();
    assert(startup_saves == 2 && saves_done != saves_asked);
    rvx_save_soon();
    rvx_finish_saves();
    assert(startup_saves == 3 && saves_done == saves_asked);

    /* A sleep holds the job and nobody waits for it. */
    resting = 1;
    rvx_save_soon();
    assert(!rvx_finish_saves() && startup_saves == 3);
    rvx_files_wake();
    rvx_finish_saves();
    assert(startup_saves == 4);

    /* A disk that hangs does not hold the UI task for good. */
    stuck = 1;
    rvx_save_soon();
    u32 began = clock_us;
    assert(!rvx_finish_saves() && clock_us - began == SAVE_US);
    /* One flush waits once for a disk that hangs. */
    began = clock_us;
    rvx_files_save(NULL, NULL);
    assert(!rvx_finish_saves() && clock_us - began == SAVE_US);
    stuck = 0;
    rvx_files_save(NULL, NULL); /* the next save runs it */
    assert(startup_saves == 5 && saves_done == saves_asked);

    no_memory = 1;
    rvx_save_soon();
    assert(startup_saves == 6);
    no_memory = 0;
    deliver();
    assert(!jobs && !core_bytes);
}

static void cancels(void *arg, int result)
{
    done(arg, result);
    rvx_file_async_cancel(&pkg, second);
}

static int core_dones;

static void core_done(void *arg, int result)
{
    (void)arg, (void)result;
    assert(!entered);
    core_dones++;
}

/* Every job ended and freed. */
static void clean(void)
{
    assert(!jobs && !waits && !pkg.live && !other.live && !core_bytes && !running_job);
    works = dones = core_dones = 0;
    ordered = 0;
    posts = 0;
}

static struct job *job_at(unsigned i)
{
    struct job *j = jobs;
    while (i--)
        j = j->next;
    return j;
}

int main(void)
{
    enum { NOW = RV_FILE_WHEN_NOW, DISK = RV_FILE_WHEN_DISK_RUNS };
    struct rvx_manifest manifest = {.modules = 2}, one = {.modules = 1};
    /* The functions of this program as one module, the data as another. */
    uintptr_t low = (uintptr_t)work, high = low;
    const uintptr_t code[] = {(uintptr_t)done, (uintptr_t)more, (uintptr_t)cancels};
    for (unsigned i = 0; i < 3; i++) {
        low = code[i] < low ? code[i] : low;
        high = code[i] > high ? code[i] : high;
    }
    struct rvx_module modules[] = {
        {.image = (uint8_t *)low, .text = (u32)(high - low) + 1,
         .size = (u32)(high - low) + 1},
        {.image = (uint8_t *)data, .size = sizeof data},
    };
    struct rvx_module foreign = {.image = (uint8_t *)second, .text = 1, .size = 1};
    pkg.modules = modules;
    pkg.manifest = &manifest;
    other.modules = &foreign;
    other.manifest = &one;
    pkg.next = &other;
    rvx_packages = &pkg;
    app_state[App_disk_mode_state] = DiskModeState_Idle;

    /* Refused. */
    assert(rvx_file_async(NULL, NOW, work, NULL, NULL) == BAD_ARGUMENT);
    assert(rvx_file_async(&pkg, RV_FILE_WHEN_NONE, work, NULL, NULL) == BAD_ARGUMENT);
    assert(rvx_file_async(&pkg, 3, work, NULL, NULL) == BAD_ARGUMENT);
    assert(rvx_file_async(&pkg, NOW, NULL, done, NULL) == BAD_ARGUMENT);
    assert(rvx_file_async(&other, NOW, work, NULL, NULL) == BAD_ARGUMENT);
    /* `done` outside every module, and a function in a module's data. */
    if ((uintptr_t)core_done - low >= modules[0].text)
        assert(rvx_file_async(&pkg, NOW, work, core_done, NULL) == BAD_ARGUMENT);
    assert(rvx_file_async(&pkg, NOW, (int (*)(void *))(uintptr_t)data, NULL, NULL) ==
           BAD_ARGUMENT);
    for (unsigned i = 0; i < 2; i++) {
        modules[i].loading = 1;
        assert(rvx_file_async(&pkg, NOW, work, done, data) == BAD_ARGUMENT);
        modules[i].loading = 0;
    }
    no_memory = 1;
    assert(rvx_file_async(&pkg, NOW, work, done, data) == NO_MEMORY);
    no_memory = 0;
    clean();

    /* The same call twice runs once. `done` once, with the result. */
    assert(rvx_file_async(&pkg, NOW, work, done, data) == OK);
    assert(rvx_file_async(&pkg, NOW, work, done, data) == OK);
    assert(rvx_file_async(&pkg, NOW, work, NULL, data) == OK);
    run_worker();
    assert(noted && works == 2 && !dones);
    deliver();
    assert(dones == 1 && last_result == 1);
    clean();

    /* One that waits for the disk runs with the disk. */
    assert(rvx_file_async(&pkg, DISK, work, done, data) == OK && waits == 1);
    rvx_files_tick();
    run_worker();
    assert(!works);
    disk_runs = 1;
    rvx_files_tick();
    disk_runs = 0;
    run_worker();
    deliver();
    assert(works == 1 && dones == 1);
    clean();

    /* A second call with NOW ends the wait. The job still counts as a save. */
    assert(rvx_file_async(&pkg, DISK, work, done, data) == OK);
    assert(rvx_file_async(&pkg, NOW, work, done, data) == OK && !waits);
    assert(jobs->save && !jobs->next);
    run_worker();
    deliver();
    assert(works == 1 && dones == 1);
    clean();

    /* A save runs what waits before other work, and what its `done` adds, four
     * times at most. */
    assert(rvx_file_async(&pkg, NOW, work, done, data) == OK);
    assert(rvx_file_async(&pkg, DISK, work, more, second) == OK);
    again = 5;
    rvx_files_save(NULL, NULL);
    assert(order[0] == second && works == 5 && dones == 5 && again == 1);
    assert(waits == 1 && jobs && !jobs->next);
    again = 0;
    rvx_files_save(NULL, NULL);
    assert(works == 6 && dones == 6);
    clean();
    rvx_files_save(NULL, NULL);
    assert(!works);

    /* A cancel drops work that waits, that is queued and that has ended, and only
     * with its `arg`. */
    assert(rvx_file_async(&pkg, DISK, work, done, data) == OK);
    assert(rvx_file_async(&pkg, NOW, work, done, data) == OK);
    assert(rvx_file_async(&pkg, NOW, work, done, NULL) == OK);
    rvx_file_async_cancel(&pkg, data);
    assert(jobs && !jobs->next && !jobs->arg);
    run_worker();
    rvx_file_async_cancel(&other, NULL);
    assert(jobs);
    rvx_file_async_cancel(&pkg, NULL);
    deliver();
    assert(works == 1 && !dones);
    clean();

    /* A cancel waits for work that runs. Work that cancels itself does not wait. */
    assert(rvx_file_async(&pkg, NOW, work, done, data) == OK);
    jobs->state = JOB_RUNNING;
    on_worker = 1;
    rvx_file_async_cancel(&pkg, data);
    on_worker = 0;
    assert(jobs);
    running_job = jobs;
    rvx_file_async_cancel(&pkg, data);
    assert(!dones);
    clean();

    /* A `done` cancels the next one. */
    assert(rvx_file_async(&pkg, NOW, work, cancels, data) == OK);
    assert(rvx_file_async(&pkg, NOW, work, done, second) == OK);
    run_worker();
    deliver();
    assert(works == 2 && dones == 1);
    clean();

    /* An unload saves one kind and drops the other, of the module alone. */
    assert(rvx_file_async(&pkg, DISK, work, done, data) == OK);
    assert(rvx_file_async(&pkg, NOW, work, more, data + 1) == OK);
    assert(rvx_file_async(&pkg, DISK, work, done, second) == OK);
    rvx_files_save(&pkg, modules + 1);
    assert(order[0] == data && dones >= 1 && waits == 1);
    modules[1].loading = 1;
    rvx_drop_jobs(&pkg, modules + 1);
    modules[1].loading = 0;
    assert(jobs == job_at(0) && jobs->arg == second && !jobs->next);
    rvx_drop_jobs(&pkg, modules);
    clean();

    /* Work that does not return: the save gives up after ten seconds and names
     * the extension. */
    assert(rvx_file_async(&pkg, DISK, work, done, data) == OK);
    assert(rvx_file_async(&pkg, NOW, work, done, second) == OK);
    job_at(1)->state = JOB_RUNNING;
    stuck = 1;
    u32 began = clock_us = 0xfffff000u;
    rvx_files_save(NULL, NULL);
    assert(clock_us - began == 10000000 && log_lines == 1 && logged == &pkg);
    assert(!works && !dones && jobs->state == JOB_QUEUED);
    stuck = 0;
    running_job = job_at(1);
    rvx_files_save(NULL, NULL);
    run_worker();
    deliver();
    assert(works == 1 && dones == 2 && log_lines == 1);
    clean();

    /* A save that has ended gets its `done`, not the unload's drop. */
    assert(rvx_file_async(&pkg, DISK, work, done, data) == OK);
    disk_runs = 1;
    rvx_files_tick();
    disk_runs = 0;
    run_worker();
    assert(works == 1 && !dones && jobs->state == JOB_ENDED);
    rvx_files_save(&pkg, modules + 1);
    rvx_drop_jobs(&pkg, modules + 1);
    assert(dones == 1);
    deliver();
    assert(dones == 1);
    clean();

    /* A sleep waits for the work that runs, of either kind, and starts none.
     * The rest runs after it. */
    assert(rvx_file_async(&pkg, NOW, work, done, data) == OK);
    assert(rvx_file_async(&pkg, NOW, work, done, second) == OK);
    jobs->state = JOB_RUNNING;
    running_job = jobs;
    rvx_files_sleep();
    assert(!running_job && jobs->state == JOB_ENDED);
    run_worker();
    assert(!works && !posts && job_at(1)->state == JOB_QUEUED);
    finish();
    rvx_files_wake();
    run_worker();
    deliver();
    assert(works == 1 && dones == 2);
    clean();

    /* Work that does not return holds a sleep for ten seconds. */
    assert(rvx_file_async(&pkg, NOW, work, done, data) == OK);
    jobs->state = JOB_RUNNING;
    stuck = 1;
    began = clock_us;
    rvx_files_sleep();
    assert(clock_us - began == 10000000 && log_lines == 2 && logged == &pkg);
    rvx_files_wake();

    /* So do the save before the sleep and the sleep together. */
    assert(rvx_file_async(&pkg, DISK, work, done, second) == OK);
    began = clock_us;
    rvx_files_save(NULL, NULL);
    rvx_files_sleep();
    assert(clock_us - began == 10000000 && log_lines == 3 && logged == &pkg);
    stuck = 0;
    jobs->state = JOB_ENDED;
    finish();
    rvx_files_wake();
    run_worker();
    deliver();
    assert(works == 1 && dones == 2);
    clean();

    /* The core's own work: no extension. */
    assert(rvx_core_async(work, core_done, data) == OK && core_bytes);
    assert(rvx_file_async(&pkg, NOW, work, done, data) == OK);
    rvx_file_async_cancel(&pkg, data);
    rvx_drop_jobs(&pkg, modules + 1);
    assert(jobs && !jobs->next);
    run_worker();
    deliver();
    assert(works == 1 && core_dones == 1 && !dones);
    clean();

    /* Disk mode: the work that runs ends first, then every extension's handles
     * close. What is queued waits for the way back to Idle. */
    assert(rvx_file_async(&pkg, NOW, work, done, data) == OK);
    jobs->state = JOB_RUNNING;
    running_job = jobs;
    rvx_files_hand_over();
    assert(detached == 2 && !running_job && jobs->state == JOB_ENDED);
    finish();
    posts = 0;
    assert(rvx_file_async(&pkg, NOW, work, done, data) == OK);
    assert(rvx_file_async(&pkg, DISK, work, done, second) == OK);
    disk_runs = 1;
    app_state[App_disk_mode_state] = DiskModeState_Waiting;
    rvx_files_tick();
    rvx_files_save(NULL, NULL);
    run_worker();
    clock_us += 60000000;
    rvx_files_tick();
    run_worker();
    assert(!works);
    app_state[App_disk_mode_state] = DiskModeState_Idle;
    rvx_files_tick();
    run_worker();
    assert(works == 1);
    rvx_files_tick();
    run_worker();
    deliver();
    disk_runs = 0;
    assert(works == 2 && dones == 3);
    clean();

    /* The hand over finds disk mode entered. Its end ends the wait at once, and
     * a save meanwhile runs only the `done` of what has ended. */
    assert(rvx_file_async(&pkg, DISK, work, done, data) == OK);
    assert(rvx_file_async(&pkg, DISK, work, done, second) == OK);
    waits--;
    jobs->state = JOB_RUNNING;
    running_job = jobs;
    app_state[App_disk_mode_state] = DiskModeState_Entering;
    rvx_files_hand_over();
    rvx_files_save(NULL, NULL);
    assert(dones == 1 && !works && jobs && !jobs->next && waits == 1);
    rvx_files_tick();
    assert(hold == HOLD_AWAY);
    app_state[App_disk_mode_state] = DiskModeState_Idle;
    rvx_files_tick();
    assert(!hold);
    rvx_files_save(NULL, NULL);
    assert(works == 1 && dones == 2);
    clean();

    /* A hand over outside disk mode: Idle all the time ends the wait. */
    rvx_files_hand_over();
    assert(rvx_file_async(&pkg, NOW, work, done, data) == OK);
    clock_us = 0xffffff00u;
    rvx_files_tick();
    clock_us += 1999999;
    rvx_files_tick();
    run_worker();
    assert(!works && hold);
    clock_us += 1;
    rvx_files_tick();
    assert(!hold);
    run_worker();
    deliver();
    assert(works == 1 && dones == 1);
    clean();
    test_switches();
    return 0;
}
