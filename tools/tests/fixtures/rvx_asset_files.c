/* SPDX-License-Identifier: GPL-3.0-only */
/* Opening an asset reads no disk. The first read opens the file, on its own task. */
/* macOS wraps memcpy in a macro, which rv_libc.h declares. */
#define _FORTIFY_SOURCE 0
#include <assert.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/resident/patch.h"
#include "../../../core/runtime/services/directory.h"
#include "../../../core/runtime/services/files.h"
#include "../../../rvx-sdk/osos-2.0.5.h"
#include "../../../rvx-sdk/rv_api.h"
#undef _Static_assert
#undef PATCH_ARM
#define PATCH_ARM
#undef NATIVE_CALL
#define NATIVE_CALL(name) name

enum { BASE = 100, STORED = 50 };

static uint8_t disk[BASE + STORED + 20];
static uint32_t position;
static int opened, closed, calls, fail_open, fail_seek, opened_on_worker;

static int fake_open(const struct osos_path *path, int write, void **handle)
{
    calls++;
    if (fail_open)
        return FileStatus_NotFound;
    assert(!strcmp(path->text, "/a.rvx") && !write && opened == closed);
    opened++;
    opened_on_worker = rvx_on_file_task();
    position = 0;
    *handle = disk;
    return 0;
}

static int fake_seek(void *handle, uint64_t offset, int origin)
{
    calls++;
    assert(handle == disk && !origin && opened == closed + 1);
    position = (uint32_t)offset;
    return fail_seek;
}

static int fake_read(void *handle, void *out, u32 bytes, u32 *got)
{
    calls++;
    assert(handle == disk && opened == closed + 1);
    memcpy(out, disk + position, bytes);
    position += bytes;
    *got = bytes;
    return 0;
}

static void fake_close(void *handle)
{
    calls++;
    assert(handle == disk && opened == closed + 1);
    closed++;
}

/* Assets are read alone. */
static int fake_write(void *handle, const void *data, u32 bytes, u32 *written)
{
    (void)handle, (void)data, (void)bytes, (void)written;
    abort();
}

static int fake_size(void *handle, u32 *bytes)
{
    (void)handle, (void)bytes;
    abort();
}

static int fake_delete(const struct osos_path *path)
{
    (void)path;
    abort();
}

#include "files_host.h"

static int fake_create_folder(const char *path, u32 flags)
{
    (void)path, (void)flags;
    abort();
}

void Scheduler_YieldOrDelay(u32 delay)
{
    (void)delay;
    assert(0);
}

static Pkg *p;
static File *f;
static uint8_t out[STORED + 8];
static int results, last;
static u32 last_got;

/* What an extension does with rv_file_async. */
static int read_four(void *arg)
{
    (void)arg;
    return rvx_file_read(p, f, out, 4, &last_got);
}

static void done(void *arg, int result)
{
    (void)arg;
    results++;
    last = result;
}

static int queue(void)
{
    return rvx_file_async(p, RV_FILE_WHEN_NOW, read_four, done, NULL);
}

#define OPEN(name) rvx_file_open(p, "asset:" name, RV_FILE_READ, &f)

int main(void)
{
    static struct entry catalog[] = {
        {.name = 'm'},
        {.name = 'a', .kind = 0, .preload = 2, .offset = BASE, .stored = STORED},
        {.name = 'b', .kind = 0, .preload = 0, .offset = BASE, .stored = STORED},
    };
    struct rvx_manifest manifest = {.modules = 1};
    uintptr_t low = (uintptr_t)read_four, high = (uintptr_t)done;
    if (low > high) {
        low = high;
        high = (uintptr_t)read_four;
    }
    u32 span = (u32)(high - low) + 1;
    struct rvx_module module = {.image = (uint8_t *)low, .text = span, .size = span};
    p = calloc(1, sizeof *p + 16);
    assert(p);
    strcpy(p->path, "/a.rvx");
    p->manifest = &manifest;
    p->modules = &module;
    p->catalog = catalog;
    p->entries = 3;
    for (unsigned i = 0; i < sizeof disk; i++)
        disk[i] = (uint8_t)i;

    /* Opening, seeking, the size and closing leave the disk alone. */
    u32 bytes, got;
    assert(OPEN("missing") == NOT_FOUND && !f);
    assert(OPEN("b") == BAD_ARGUMENT);
    assert(rvx_file_open(p, "asset:a", RV_FILE_WRITE, &f) == RV_READ_ONLY && !f);
    assert(rvx_file_open(p, "ASSET:a", RV_FILE_READ, &f) == OK);
    assert(rvx_file_write(p, f, "x", 1) == RV_READ_ONLY);
    rvx_file_close(p, f);
    assert(OPEN("a") == OK);
    assert(rvx_file_size(p, f, &bytes) == OK && bytes == STORED);
    assert(rvx_file_seek(p, f, 7) == OK);
    assert(rvx_file_seek(p, f, STORED + 1) == BAD_ARGUMENT);
    assert(rvx_file_read(p, f, out, 0, &got) == OK && !got);
    rvx_file_close(p, f);
    assert(!calls && !p->files && !p->live);

    /* A read on the caller's task opens the file once, at the position. */
    assert(OPEN("a") == OK && rvx_file_seek(p, f, 7) == OK);
    assert(rvx_file_read(p, f, out, 3, &got) == OK && got == 3 && out[0] == BASE + 7);
    assert(rvx_file_read(p, f, out, 99, &got) == OK && got == STORED - 10);
    assert(out[0] == BASE + 10 && opened == 1 && !opened_on_worker);
    rvx_file_close(p, f);
    assert(closed == 1);

    /* Work of rv_file_async opens it on the file task. */
    calls = 0;
    assert(OPEN("a") == OK && rvx_file_seek(p, f, 5) == OK);
    assert(queue() == OK && !calls);
    run_worker();
    assert(opened == 2 && opened_on_worker);
    deliver();
    assert(results == 1 && last == OK && last_got == 4 && out[0] == BASE + 5);
    assert(queue() == OK);
    run_worker();
    deliver();
    assert(results == 2 && out[0] == BASE + 9 && opened == 2);
    rvx_file_close(p, f);
    assert(closed == 2);

    /* Closed while its first read waits: nothing opens, and the read is refused. */
    calls = 0;
    assert(OPEN("a") == OK);
    assert(queue() == OK);
    rvx_file_close(p, f);
    run_worker();
    deliver();
    assert(!calls && results == 3 && last == BAD_ARGUMENT);

    /* Disk mode leaves an unopened file alone. It opens afterwards. */
    assert(OPEN("a") == OK);
    rvx_files_detach(p);
    assert(!calls && rvx_file_read(p, f, out, 4, &got) == OK && got == 4);
    rvx_files_detach(p);
    assert(opened == closed && rvx_file_read(p, f, out, 4, &got) == RV_DISK_ERROR);
    assert(rvx_file_size(p, f, &bytes) == RV_DISK_ERROR);
    assert(rvx_file_seek(p, f, 0) == RV_DISK_ERROR && !got);
    rvx_file_close(p, f);

    /* A failed open or seek fails the read and leaves no file open. The next
     * read tries again. */
    assert(OPEN("a") == OK);
    fail_open = 1;
    assert(rvx_file_read(p, f, out, 4, &got) == NOT_FOUND && !got);
    assert(queue() == OK);
    run_worker();
    deliver();
    assert(results == 4 && last == NOT_FOUND && !last_got && opened == closed);
    fail_open = 0;
    fail_seek = 1;
    assert(rvx_file_read(p, f, out, 4, &got) == RV_DISK_ERROR && opened == closed);
    fail_seek = 0;
    assert(rvx_file_read(p, f, out, 4, &got) == OK && out[0] == BASE);
    rvx_file_close(p, f);
    assert(opened == closed && !p->files && !p->live);
    free(p);
    return 0;
}
