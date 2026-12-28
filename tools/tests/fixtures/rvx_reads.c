/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <setjmp.h>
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
#include "../../../core/runtime/services/reads.c"

u32 rvx_enter(const Pkg *p)
{
    (void)p;
    return 0;
}

void rvx_leave(u32 outer)
{
    (void)outer;
}

u32 cfw_rvx_lock(void)
{
    return 0;
}

void cfw_rvx_unlock(u32 s)
{
    (void)s;
}

int rvx_file_ready(File *f)
{
    (void)f;
    return 1;
}

void rvx_file_lose(File *f)
{
    (void)f;
}

static int posts, immediate, callbacks;
static jmp_buf idle;

void *Semaphore_Create(void)
{
    return &posts;
}

void *Process_SpawnLevel(const char *name, int (*fn)(int, char **), u32 stack,
                         u32 level)
{
    assert(name && fn == reader_main && stack && level);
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
    assert(sem == &posts);
    posts++;
    if (!immediate)
        return;
    if (!setjmp(idle))
        reader_main(0, NULL);
}

static int startup_saves, logging_saves;

void rvx_startup_save(void)
{
    /* A request made during a save gets a save of its own. */
    if (++startup_saves == 1 && !immediate)
        rvx_save_soon();
}

void rvx_logging_save(void)
{
    logging_saves++;
}

void rvx_ui_timer_arm(struct rvx_ui_timer *timer, u32 ms)
{
    assert(timer == &read_timer && ms);
    timer->armed = 1;
}

/* The core clears `armed` before the call. */
static void fire(void)
{
    read_timer.armed = 0;
    read_timer.fired(&read_timer);
}

void Scheduler_YieldOrDelay(u32 delay)
{
    assert(delay);
    if (saves_done != saves_asked) {
        if (!setjmp(idle))
            reader_main(0, NULL);
        return;
    }
    assert(reads[0].state == READ_RUNNING);
    reads[0].got = 1;
    reads[0].state = READ_DONE;
}

static File file;
static Pkg pkg = {.files = &file};

static void done(void *arg, int result, u32 got)
{
    assert(!arg && result == OK && !got && !file.busy);
    if (++callbacks == 1)
        assert(rvx_file_read_async(&pkg, &file, NULL, 0, done, NULL) == OK);
}

int main(void)
{
    uint8_t context[2];
    struct rvx_manifest manifest = {.modules = 2};
    struct rvx_module modules[] = {
        {.image = (uint8_t *)done, .text = 1, .size = 1},
        {.image = context, .size = sizeof context},
    };
    pkg.modules = modules;
    pkg.manifest = &manifest;
    assert(rvx_file_read_async(&pkg, &file, NULL, 0, done, context + 1) == OK);
    assert(rvx_file_read_async(&pkg, &file, NULL, 0, done, NULL) == CONFLICT);
    modules[1].loading = 1;
    rvx_drop_reads(&pkg, NULL, modules + 1);
    assert(!file.busy && !callbacks);
    assert(rvx_file_read_async(&pkg, &file, NULL, 0, done, context) == BAD_ARGUMENT);
    assert(rvx_file_read_async(&pkg, &file, context, 1, done, NULL) == BAD_ARGUMENT);
    modules[1].loading = 0;
    assert(rvx_file_read_async(&pkg, &file, context, 1, done, NULL) == OK);
    reads[0].state = READ_RUNNING;
    rvx_drop_reads(&pkg, NULL, modules + 1);
    assert(!file.busy && file.pos == 1 && !callbacks);

    rvx_save_soon();
    assert(!startup_saves);
    rvx_finish_reads();
    assert(startup_saves == 2 && logging_saves == 2 && saves_done == 2);

    /* Complete even a reentrant submission before its caller returns. */
    immediate = 1;
    read_seq = UINT32_MAX - 1;
    assert(rvx_file_read_async(&pkg, &file, NULL, 0, done, NULL) == OK);
    fire();
    assert(callbacks == 1 && file.busy && read_timer.armed);
    fire();
    assert(callbacks == 2 && !file.busy && !read_timer.armed);
    return 0;
}
