/* SPDX-License-Identifier: GPL-3.0-only */
#include "files.h"
#include "ui_timer.h"
#include "osos.h"
#include "resident/patch.h"
#include "osos-2.0.5.h"
#include "rv_api.h"

/* Reads and saves off the UI task. One worker task at Apple's level 1, below
 * the UI task, reads into the caller's buffer, so a disk that spins up holds
 * the worker and leaves the UI running. A UI timer hands finished reads to
 * their callbacks. The worker starts with the first read or save and runs
 * from then on. */
enum {
    READS = 8,
    READ_POLL_MS = 16,
    READER_STACK = 0x5000, /* Apple's StreamCacheReadTask has the same */
    READER_LEVEL = 1,
    READ_CHUNK = 32 * 1024,
};

/* Apple's status for a missing file. */
enum { FILE_NOT_FOUND = -43 };

enum { READ_FREE, READ_QUEUED, READ_RUNNING, READ_DONE };

/* state changes under cfw_rvx_lock: the worker takes QUEUED to RUNNING to DONE,
 * the UI task everything else. */
static struct read {
    Pkg *pkg;
    File *file;
    void *out;
    u32 bytes, got, seq;
    int result;
    ReadDone done;
    void *arg;
    volatile uint8_t state;
} reads[READS];

static u32 read_seq;
static void *reader_work, *reader_task;

/* The saves asked for and the last one the worker finished. */
static volatile u32 saves_asked, saves_done;

/* Writes the switches of Settings > Extensions that changed. One pass serves
 * every request made before it. */
static void save(void)
{
    u32 asked = saves_asked;
    if (asked == saves_done)
        return;
    rvx_startup_save();
    rvx_logging_save();
    saves_done = asked;
}

static PATCH_ARM int reader_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    for (;;) {
        NATIVE_CALL(Semaphore_Wait)(reader_work);
        save();
        u32 s = cfw_rvx_lock();
        struct read *r = NULL;
        for (struct read *it = reads; it < reads + READS; it++)
            if (it->state == READ_QUEUED && (!r || (int32_t)(it->seq - r->seq) < 0))
                r = it;
        if (r)
            r->state = READ_RUNNING;
        cfw_rvx_unlock(s);
        /* A read dropped while queued leaves its post behind. */
        if (!r)
            continue;
        /* In chunks: Apple's volume lock holds for each call, and the UI's own
         * file calls wait for it. */
        u32 got = 0;
        int e = !r->bytes || rvx_file_ready(r->file) ? 0 : FILE_NOT_FOUND;
        while (!e && got < r->bytes) {
            u32 n = r->bytes - got < READ_CHUNK ? r->bytes - got : READ_CHUNK, part = 0;
            e = osos_file_read(r->file->handle, (uint8_t *)r->out + got, n, &part);
            got += part;
            if (e || part < n)
                break;
        }
        s = cfw_rvx_lock();
        r->got = got;
        r->result = e && e != -39 ? NOT_FOUND : OK;
        r->state = READ_DONE;
        cfw_rvx_unlock(s);
    }
    return 0;
}

static void read_event(struct rvx_ui_timer *);
static struct rvx_ui_timer read_timer = {.fired = read_event};

/* On the UI task: each finished read leaves the ring before its callback, so
 * a callback can queue the next read on the same handle. */
static void read_event(struct rvx_ui_timer *timer)
{
    /* A callback may enqueue another read. Leave those completions for the
     * next tick so a chain of cached reads cannot monopolize the UI. */
    u32 cutoff = read_seq;
    int pending;
    for (;;) {
        struct read done = {0};
        pending = 0;
        u32 s = cfw_rvx_lock();
        struct read *r = NULL;
        for (struct read *it = reads; it < reads + READS; it++) {
            if (it->state == READ_DONE && (int32_t)(it->seq - cutoff) > 0) {
                pending = 1;
                continue;
            }
            if (it->state == READ_DONE && (!r || (int32_t)(it->seq - r->seq) < 0))
                r = it;
            pending |= it->state == READ_QUEUED || it->state == READ_RUNNING;
        }
        if (r) {
            done = *r;
            r->state = READ_FREE;
            r->file->busy = FILE_IDLE;
            r->file->pos += r->got;
        }
        cfw_rvx_unlock(s);
        if (!r)
            break;
        u32 outer = rvx_enter(done.pkg);
        done.done(done.arg, done.result, done.got);
        rvx_leave(outer);
    }
    if (pending)
        rvx_ui_timer_arm(timer, READ_POLL_MS);
}

static int reader_start(void)
{
    if (!reader_work && !(reader_work = NATIVE_CALL(Semaphore_Create)()))
        return 0;
    return reader_task || (reader_task = NATIVE_CALL(Process_SpawnLevel)(
                               "RVXReader", reader_main, READER_STACK, READER_LEVEL));
}

/* Without memory for the worker the caller saves. UI task. */
void rvx_save_soon(void)
{
    saves_asked++;
    if (reader_start())
        NATIVE_CALL(Semaphore_Post)(reader_work);
    else
        save();
}

/* Any task but the worker. */
void rvx_finish_saves(void)
{
    while (saves_done != saves_asked)
        NATIVE_CALL(Scheduler_YieldOrDelay)(1);
}

static int references(const struct rvx_module *m, ReadDone done, void *out, void *arg)
{
    return (uintptr_t)done - (uintptr_t)m->image < m->text ||
           (uintptr_t)out - (uintptr_t)m->image < m->size ||
           (uintptr_t)arg - (uintptr_t)m->image < m->size;
}

int rvx_file_read_async(Pkg *p, File *f, void *out, u32 bytes, ReadDone done, void *arg)
{
    if (!f || !rvx_has_file(p, f) || !done || (!out && bytes))
        return BAD_ARGUMENT;
    int callback_found = 0;
    for (u32 i = 0; i < p->manifest->modules; i++) {
        const struct rvx_module *m = p->modules + i;
        if (!m->image)
            continue;
        /* An unload handler can call a service in another module after
         * its own reads have already been dropped. */
        if (m->loading && references(m, done, out, arg))
            return BAD_ARGUMENT;
        if ((uintptr_t)done - (uintptr_t)m->image < m->text)
            callback_found = 1;
    }
    if (!callback_found)
        return BAD_ARGUMENT;
    if (f->busy)
        return CONFLICT;
    if (f->bounded && bytes > f->size - f->pos)
        bytes = f->size - f->pos;
    if (!reader_start())
        return NO_MEMORY;
    struct read *r = NULL;
    u32 s = cfw_rvx_lock();
    /* Another task's call may have taken the file since the check above. */
    for (struct read *it = reads; it < reads + READS && !r && !f->busy; it++)
        if (it->state == READ_FREE)
            r = it;
    if (r) {
        *r = (struct read){p, f, out, bytes, 0, ++read_seq, OK, done, arg, READ_QUEUED};
        f->busy = FILE_READING;
    }
    cfw_rvx_unlock(s);
    if (!r)
        return CONFLICT;
    rvx_ui_timer_arm(&read_timer, READ_POLL_MS);
    NATIVE_CALL(Semaphore_Post)(reader_work);
    return OK;
}

/* A computer takes the disk. Apple releases the volume on the UI task and waits there for
 * open files. A callback that would close its file needs the UI task too. So the reads
 * finish here and their files close. The callbacks follow from the timer. The saves
 * finish too. UI task. */
void rvx_finish_reads(void)
{
    rvx_finish_saves();
    for (;;) {
        int pending = 0;
        u32 s = cfw_rvx_lock();
        for (const struct read *r = reads; r < reads + READS; r++)
            pending |= r->state == READ_QUEUED || r->state == READ_RUNNING;
        cfw_rvx_unlock(s);
        if (!pending)
            break;
        NATIVE_CALL(Scheduler_YieldOrDelay)(1);
    }
    for (struct read *r = reads; r < reads + READS; r++)
        if (r->state == READ_DONE)
            rvx_file_lose(r->file);
}

/* Drops `p`'s reads on `f`, or those whose callback, buffer or argument lies in `m`, or
 * all of them: a queued or finished read goes without its callback, a running one is
 * waited for, as the buffer may go once this returns. UI task. */
void rvx_drop_reads(Pkg *p, const File *f, const struct rvx_module *m)
{
    for (;;) {
        int running = 0;
        u32 s = cfw_rvx_lock();
        for (struct read *r = reads; r < reads + READS; r++) {
            if (r->state == READ_FREE || r->pkg != p || (f && r->file != f) ||
                (m && !references(m, r->done, r->out, r->arg)))
                continue;
            if (r->state == READ_RUNNING) {
                running = 1;
                continue;
            }
            /* The handle stays open on a module's unload: Apple's position
             * moved with a finished read. */
            if (r->state == READ_DONE)
                r->file->pos += r->got;
            r->state = READ_FREE;
            r->file->busy = FILE_IDLE;
        }
        cfw_rvx_unlock(s);
        if (!running)
            return;
        NATIVE_CALL(Scheduler_YieldOrDelay)(1);
    }
}
