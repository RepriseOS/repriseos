/* SPDX-License-Identifier: GPL-3.0-only */
#include "files.h"
#include "osos.h"
#include "resident/patch.h"
#include "osos-2.0.5.h"
#include "rv_api.h"
#include "rv_debug.h"

/* Work off the UI task (rv_file_async). One task at Apple's level 1, below the
 * UI task, runs it in order, so a disk that spins up holds that task and
 * leaves the UI running. It starts with the first call and runs from then on. */
enum {
    WORKER_STACK = 0x5000, /* Apple's StreamCacheReadTask has the same */
    WORKER_LEVEL = 1,
    SAVE_ROUNDS = 4, /* a `done` may queue more work */
    /* A sleep or a restart waits this long for work that does not return. */
    SAVE_US = 10 * 1000 * 1000,
    /* App_EnterDiskMode leaves Idle before it hands the volumes over, and
     * App_ExitDiskMode sets Idle last. A hand over that finds Idle and keeps it
     * this long is of no disk mode. */
    GIVEN_UP_US = 2 * 1000 * 1000,
};

enum { JOB_WAITS, JOB_QUEUED, JOB_RUNNING, JOB_ENDED, JOB_DUE };
enum { HOLD_NONE, HOLD_BEGUN, HOLD_AWAY };

/* In the order of the calls. The list and every state change under
 * rvx_lock: the worker takes QUEUED to RUNNING to ENDED, the UI task
 * everything else. */
struct job {
    struct job *next;
    Pkg *pkg; /* NULL for the core's own */
    int (*work)(void *);
    void (*done)(void *, int);
    void *arg;
    int result;
    volatile uint8_t state;
    uint8_t save;
};

static struct job *jobs;
static void *work_ready, *worker;
static volatile uint8_t hold;
static volatile uint8_t resting; /* from before a sleep to after it: no job starts */
static volatile u32 waits; /* jobs in JOB_WAITS */
/* HOLD_BEGUN: Idle was seen, first at `idle_at`. */
static uint8_t idle_seen;
static u32 idle_at;
static uint8_t save_late; /* the last save ran out of time */

static void finish(void);

/* The file task. */
static PATCH_ARM int worker_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    rvx_note_file_task();
    for (;;) {
        NATIVE_CALL(Semaphore_Wait)(work_ready);
        struct job *next = NULL;
        u32 s = rvx_lock();
        /* A job to save goes first: the UI task may wait for it. */
        for (struct job *j = jobs; j && !hold && !resting; j = j->next)
            if (j->state == JOB_QUEUED && (!next || (j->save && !next->save)))
                next = j;
        if (next)
            next->state = JOB_RUNNING;
        rvx_unlock(s);
        /* A dropped or held job leaves its post behind. */
        if (!next)
            continue;
        int result = next->work(next->arg);
        s = rvx_lock();
        next->result = result;
        next->state = JOB_ENDED;
        rvx_unlock(s);
        rvx_post_core(RVX_CORE_POST_FILES, finish);
    }
    return 0;
}

static int refers(const struct rvx_module *m, const void *to)
{
    return (uintptr_t)to - (uintptr_t)m->image < m->size;
}

/* Of `p` and `m`, or of all for NULL. */
static int belongs(const struct job *j, const Pkg *p, const struct rvx_module *m)
{
    return (!p || j->pkg == p) &&
           (!m || refers(m, (const void *)j->work) || refers(m, (const void *)j->done) ||
            refers(m, j->arg));
}

static void release(struct job *j)
{
    rvx_count_free(j->pkg, sizeof *j);
    osos_import_free(j);
}

/* UI task. Runs the `done` of the jobs that had ended when it began. */
static void finish(void)
{
    save_late = 0;
    u32 s = rvx_lock();
    for (struct job *j = jobs; j; j = j->next)
        if (j->state == JOB_ENDED)
            j->state = JOB_DUE;
    rvx_unlock(s);
    for (;;) {
        /* From the start each time: a `done` can add and cancel. */
        s = rvx_lock();
        struct job **at = &jobs, *j;
        while ((j = *at) && j->state != JOB_DUE)
            at = &j->next;
        if (j)
            *at = j->next;
        rvx_unlock(s);
        if (!j)
            return;
        struct job ended = *j;
        release(j);
        if (!ended.done)
            continue;
        u32 outer = rvx_enter(ended.pkg);
        ended.done(ended.arg, ended.result);
        rvx_leave(outer);
    }
}

static void wake(u32 count)
{
    while (count--)
        NATIVE_CALL(Semaphore_Post)(work_ready);
}

/* Queues what waits for the disk, of `p` and `m` or of all. */
static void queue_waiting(const Pkg *p, const struct rvx_module *m)
{
    u32 count = 0;
    u32 s = rvx_lock();
    for (struct job *j = jobs; j; j = j->next)
        if (j->state == JOB_WAITS && belongs(j, p, m)) {
            j->state = JOB_QUEUED;
            waits--;
            count++;
        }
    rvx_unlock(s);
    wake(count);
}

/* `save`: an unload, a sleep and a restart run it first, except in disk mode. */
static int add(Pkg *p, int when, int save, int (*work)(void *), void (*done)(void *, int),
               void *arg)
{
    if (!work_ready && !(work_ready = NATIVE_CALL(Semaphore_Create)()))
        return NO_MEMORY;
    if (!worker && !(worker = NATIVE_CALL(Process_SpawnLevel)(
                         "RVXFiles", worker_main, WORKER_STACK, WORKER_LEVEL)))
        return NO_MEMORY;
    struct job *j = osos_import_alloc(sizeof *j);
    if (!j)
        return NO_MEMORY;
    *j = (struct job){NULL, p, work, done, arg, OK,
                      when == RV_FILE_WHEN_NOW ? JOB_QUEUED : JOB_WAITS,
                      (uint8_t)save};
    u32 post = when == RV_FILE_WHEN_NOW;
    u32 s = rvx_lock();
    struct job **at = &jobs, *it;
    for (; (it = *at); at = &it->next)
        if (it->state <= JOB_QUEUED && it->pkg == p && it->work == work &&
            it->done == done && it->arg == arg)
            break;
    if (it)
        it->save |= j->save;
    if (!it) {
        *at = j;
        waits += !post;
    } else if (post && it->state == JOB_WAITS) {
        it->state = JOB_QUEUED;
        waits--;
    } else {
        post = 0;
    }
    rvx_unlock(s);
    if (it)
        osos_import_free(j);
    else
        rvx_count_alloc(p, sizeof *j);
    rvx_cost(RVX_COST_WORK, p, (uintptr_t)work, !it);
    wake(post);
    return OK;
}

static int holds_code(const struct rvx_module *m, uintptr_t to)
{
    return to - (uintptr_t)m->image < m->text;
}

int rvx_file_async(Pkg *p, int when, int (*work)(void *), void (*done)(void *, int),
                   void *arg)
{
    if (!p || !work || (when != RV_FILE_WHEN_NOW && when != RV_FILE_WHEN_DISK_RUNS))
        return BAD_ARGUMENT;
    int found = 0;
    for (u32 i = 0; i < p->manifest->modules; i++) {
        const struct rvx_module *m = p->modules + i;
        if (!m->image)
            continue;
        int ours = holds_code(m, (uintptr_t)work) + (done && holds_code(m, (uintptr_t)done));
        /* A module that unloads has had its jobs dropped. */
        if (m->loading && (ours || refers(m, arg)))
            return BAD_ARGUMENT;
        found += ours;
    }
    if (found != 1 + (done != NULL))
        return BAD_ARGUMENT;
    return add(p, when, when == RV_FILE_WHEN_DISK_RUNS, work, done, arg);
}

int rvx_core_async(int (*work)(void *), void (*done)(void *, int), void *arg)
{
    return add(NULL, RV_FILE_WHEN_NOW, 0, work, done, arg);
}

/* The saves asked for, and the last one that has run. */
static volatile u32 saves_asked, saves_done;

/* Writes the switches of Settings > Extensions that changed. One pass serves
 * every request made before it. */
static int save_switches(void *arg)
{
    (void)arg;
    u32 asked = saves_asked;
    if (asked != saves_done) {
        rvx_startup_save();
        rvx_switches_save();
        saves_done = asked;
    }
    return OK;
}

/* Without memory for the job the caller saves. UI task. */
void rvx_save_soon(void)
{
    saves_asked++;
    if (add(NULL, RV_FILE_WHEN_NOW, 1, save_switches, NULL, NULL) != OK)
        save_switches(NULL);
}

/* In disk mode and during a sleep the job waits for the end of those. After a
 * save that ran out of time the file task is busy: no second wait. */
int rvx_finish_saves(void)
{
    u32 began = NATIVE_CALL(Clock_GetMicroseconds)();
    while (saves_done != saves_asked && !hold && !resting && !save_late &&
           !rvx_on_file_task() &&
           NATIVE_CALL(Clock_GetMicroseconds)() - began < SAVE_US)
        NATIVE_CALL(Scheduler_YieldOrDelay)(1);
    return saves_done == saves_asked;
}

/* Drops the jobs of `p` with `arg`, or those of `p` that refer to `m`, without
 * their `done`. Waits for the one that runs. UI task. */
static void drop(Pkg *p, const void *arg, const struct rvx_module *m)
{
    for (;;) {
        struct job *dropped = NULL;
        int running = 0;
        u32 s = rvx_lock();
        for (struct job **at = &jobs, *j; (j = *at);) {
            if (j->pkg != p || (m ? !belongs(j, p, m) : j->arg != arg)) {
                at = &j->next;
            } else if (j->state == JOB_RUNNING) {
                running = 1;
                at = &j->next;
            } else {
                *at = j->next;
                waits -= j->state == JOB_WAITS;
                j->next = dropped;
                dropped = j;
            }
        }
        rvx_unlock(s);
        while (dropped) {
            struct job *j = dropped;
            dropped = j->next;
            release(j);
        }
        if (!running)
            return;
        NATIVE_CALL(Scheduler_YieldOrDelay)(1);
    }
}

void rvx_file_async_cancel(Pkg *p, const void *arg)
{
    /* The file task would wait for itself. */
    if (p && !rvx_on_file_task())
        drop(p, arg, NULL);
}

/* Whether a job to save is left in one of the states up to `state`, of `p` and
 * `m` or of all. */
static int unsaved(const Pkg *p, const struct rvx_module *m, int state)
{
    int found = 0;
    u32 s = rvx_lock();
    for (const struct job *j = jobs; j && !found; j = j->next)
        found = j->save && j->state <= state && belongs(j, p, m);
    rvx_unlock(s);
    return found;
}

/* One line for work that did not return in time, with the extension it is of. */
static void overdue(void)
{
    Pkg *p = NULL;
    u32 s = rvx_lock();
    for (const struct job *j = jobs; j && !p; j = j->next)
        if (j->state == JOB_RUNNING)
            p = j->pkg;
    rvx_unlock(s);
    if (p)
        rv_log_error((rv_extension_handle)p,
                     "work of rv_file_async did not end within %u seconds",
                     (unsigned)(SAVE_US / (1000 * 1000)));
}

/* Runs the work of `p` and `m`, or of all, that waits for the disk now, and its
 * `done`. Before a sleep, disk mode and a restart, and for the module that
 * unloads. UI task. */
void rvx_files_save(Pkg *p, const struct rvx_module *m)
{
    u32 began = NATIVE_CALL(Clock_GetMicroseconds)();
    save_late = 0;
    for (u32 i = 0; i < SAVE_ROUNDS && unsaved(p, m, JOB_DUE); i++) {
        if (hold) {
            /* Nothing starts. What has ended still gets its `done`. */
            finish();
            return;
        }
        queue_waiting(p, m);
        while (unsaved(p, m, JOB_RUNNING)) {
            if (NATIVE_CALL(Clock_GetMicroseconds)() - began >= SAVE_US) {
                overdue();
                finish();
                save_late = 1;
                return;
            }
            NATIVE_CALL(Scheduler_YieldOrDelay)(1);
        }
        finish();
    }
}

/* Drops the jobs that refer to `m`. */
void rvx_drop_jobs(Pkg *p, const struct rvx_module *m)
{
    drop(p, NULL, m);
}

static int running(void)
{
    int found = 0;
    u32 s = rvx_lock();
    for (const struct job *j = jobs; j && !found; j = j->next)
        found = j->state == JOB_RUNNING;
    rvx_unlock(s);
    return found;
}

/* Starts what was queued while no job could. */
static void resume(volatile uint8_t *reason)
{
    u32 count = 0;
    u32 s = rvx_lock();
    *reason = 0;
    for (const struct job *j = jobs; j; j = j->next)
        count += j->state == JOB_QUEUED;
    rvx_unlock(s);
    wake(count);
}

/* The native sleep powers the disk down, so the job that runs ends first and
 * none starts until the iPod is awake. The save before the sleep may have waited
 * for it in vain. UI task. */
void rvx_files_sleep(void)
{
    resting = 1;
    if (save_late)
        return;
    u32 began = NATIVE_CALL(Clock_GetMicroseconds)();
    while (running()) {
        if (NATIVE_CALL(Clock_GetMicroseconds)() - began >= SAVE_US) {
            overdue();
            return;
        }
        NATIVE_CALL(Scheduler_YieldOrDelay)(1);
    }
}

void rvx_files_wake(void)
{
    resume(&resting);
}

/* Apple hands the volumes to the computer and waits without a limit for every
 * open file: no job starts from here on, and the open handles close. */
void rvx_files_hand_over(void)
{
    idle_seen = 0;
    hold = HOLD_BEGUN;
    while (running())
        NATIVE_CALL(Scheduler_YieldOrDelay)(1);
    for (Pkg *p = rvx_packages; p; p = p->next)
        rvx_files_detach(p);
}

int rvx_files_held(void)
{
    return hold != 0;
}

/* Whether disk mode has been and gone, or never came. */
static int volumes_back(void)
{
    if (RV_FIELD(*(void **)ADDR_App, App_disk_mode_state, uint8_t) != DiskModeState_Idle) {
        hold = HOLD_AWAY;
        return 0;
    }
    if (hold == HOLD_AWAY)
        return 1;
    u32 now = NATIVE_CALL(Clock_GetMicroseconds)();
    if (!idle_seen) {
        idle_seen = 1;
        idle_at = now;
    }
    return now - idle_at >= GIVEN_UP_US;
}

/* Each pass of the UI task. */
void rvx_files_tick(void)
{
    if (hold) {
        if (volumes_back())
            resume(&hold);
    } else if (waits && rvx_disk_running()) {
        queue_waiting(NULL, NULL);
    }
}
