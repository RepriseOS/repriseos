/* SPDX-License-Identifier: GPL-3.0-only */
/* rv_asset_open reads no disk. The first read opens the file, on its own task. */
#include <assert.h>
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/runtime/services/files.h"
#include "../../../core/resident/patch.h"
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
static int opened, closed, calls, fail_open, fail_seek, on_reader, opened_on_reader;

static int fake_open(const struct osos_path *path, u32 mode, void **handle)
{
    calls++;
    if (fail_open)
        return -43;
    assert(!strcmp(path->text, "/a.rvx") && mode == 1 && opened == closed);
    opened++;
    opened_on_reader = on_reader;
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

#define osos_file_open fake_open
#define osos_file_seek fake_seek
#define osos_file_read fake_read
#define osos_file_close fake_close
#define osos_import_alloc(bytes) calloc(1, bytes)
#define osos_import_free free
#include "../../../core/runtime/services/files.c"
#include "../../../core/runtime/services/reads.c"

void rvx_startup_save(void)
{
}

void rvx_logging_save(void)
{
}

/* The parts of the core that asset files do not reach. */
const unsigned char __payload_start[1], __payload_limit[1];
const struct rvx_trailer_spec rvx_trailer;
void (*volatile rvx_trace_probe)(u32 kind, u32 argument);

u32 cfw_rvx_lock(void)
{
    return 0;
}

void cfw_rvx_unlock(u32 s)
{
    (void)s;
}

u32 rvx_enter(const Pkg *p)
{
    (void)p;
    return 0;
}

void rvx_leave(u32 outer)
{
    (void)outer;
}

u32 rvx_hash(const char *s)
{
    return *s;
}

void rvx_count_alloc(Pkg *p, u32 bytes)
{
    p->live += bytes;
}

void rvx_count_free(Pkg *p, u32 bytes)
{
    p->live -= bytes;
}

void *rvx_alloc(Pkg *p, u32 bytes)
{
    (void)p;
    return malloc(bytes);
}

void rvx_free(Pkg *p, void *block)
{
    (void)p;
    free(block);
}

int rvx_decode(const uint8_t *in, u32 stored, uint8_t *out, u32 size)
{
    (void)in, (void)stored, (void)out, (void)size;
    return 0;
}

const uint8_t *rvx_boot_take(const Pkg *p, const struct entry *e)
{
    (void)p, (void)e;
    return NULL;
}

void rvx_boot_release(void)
{
}

const uint8_t *rvx_cache_take(const Pkg *p, const struct entry *e,
                              struct bitmap_cache **held)
{
    (void)p, (void)e, (void)held;
    return NULL;
}

const struct stored_bitmap *rvx_cache_find(const Pkg *p, u32 name, int theme,
                                           struct bitmap_cache **held)
{
    (void)p, (void)name, (void)theme, (void)held;
    return NULL;
}

void rvx_cache_release(struct bitmap_cache *cache)
{
    (void)cache;
}

void rvx_cache_renew(void)
{
}

void rvx_theme_changed(void)
{
}

static int posts, yields;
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

static void run_reader(void);
static File *in_call; /* until the next yield */

void Scheduler_YieldOrDelay(u32 delay)
{
    assert(delay == 1 && yields);
    yields--;
    if (in_call)
        in_call->busy = FILE_IDLE;
    in_call = NULL;
    run_reader();
}

static void run_reader(void)
{
    on_reader = 1;
    if (!setjmp(idle))
        reader_main(0, NULL);
    on_reader = 0;
}

static int results, last;
static u32 last_got;

static void done(void *arg, int result, u32 got)
{
    (void)arg;
    results++;
    last = result;
    last_got = got;
}

int main(void)
{
    static struct entry catalog[] = {
        {.name = 'm'},
        {.name = 'a', .kind = 0, .preload = 2, .offset = BASE, .stored = STORED},
        {.name = 'b', .kind = 0, .preload = 0, .offset = BASE, .stored = STORED},
    };
    struct rvx_manifest manifest = {.modules = 1};
    struct rvx_module module = {.image = (uint8_t *)done, .text = 1, .size = 1};
    Pkg *p = calloc(1, sizeof *p + 16);
    assert(p);
    strcpy(p->path, "/a.rvx");
    p->manifest = &manifest;
    p->modules = &module;
    p->catalog = catalog;
    p->entries = 3;
    for (unsigned i = 0; i < sizeof disk; i++)
        disk[i] = (uint8_t)i;

    /* Opening, seeking, the size and closing leave the disk alone. */
    File *f;
    u32 bytes, got;
    uint8_t out[STORED + 8];
    assert(rvx_asset_open(p, "missing", &f) == NOT_FOUND && !f);
    assert(rvx_asset_open(p, "b", &f) == BAD_ARGUMENT);
    assert(rvx_asset_open(p, "a", &f) == OK);
    assert(rvx_file_size(p, f, &bytes) == OK && bytes == STORED);
    assert(rvx_file_seek(p, f, 7) == OK);
    assert(rvx_file_seek(p, f, STORED + 1) == BAD_ARGUMENT);
    assert(rvx_file_read(p, f, out, 0, &got) == OK && !got);
    rvx_file_close(p, f);
    assert(!calls && !p->files && !p->live);

    /* A read on the caller's task opens the file once, at the position. */
    assert(rvx_asset_open(p, "a", &f) == OK && rvx_file_seek(p, f, 7) == OK);
    assert(rvx_file_read(p, f, out, 3, &got) == OK && got == 3 && out[0] == BASE + 7);
    assert(rvx_file_read(p, f, out, 99, &got) == OK && got == STORED - 10);
    assert(out[0] == BASE + 10 && opened == 1 && !opened_on_reader);
    rvx_file_close(p, f);
    assert(closed == 1);

    /* An asynchronous one opens it on the reader. */
    calls = 0;
    assert(rvx_asset_open(p, "a", &f) == OK && rvx_file_seek(p, f, 5) == OK);
    assert(rvx_file_read_async(p, f, out, 4, done, NULL) == OK && !calls);
    run_reader();
    assert(opened == 2 && opened_on_reader);
    fire();
    assert(results == 1 && last == OK && last_got == 4 && out[0] == BASE + 5);
    assert(rvx_file_read_async(p, f, out, 4, done, NULL) == OK);
    run_reader();
    fire();
    assert(results == 2 && out[0] == BASE + 9 && opened == 2);
    rvx_file_close(p, f);
    assert(closed == 2);

    /* Closed while its first read waits: nothing opens. */
    calls = 0;
    assert(rvx_asset_open(p, "a", &f) == OK);
    assert(rvx_file_read_async(p, f, out, 4, done, NULL) == OK);
    rvx_file_close(p, f);
    run_reader();
    fire();
    assert(!calls && results == 2);

    /* A failed open or seek fails the read and leaves no file open. The next
     * read tries again. */
    assert(rvx_asset_open(p, "a", &f) == OK);
    fail_open = 1;
    assert(rvx_file_read(p, f, out, 4, &got) == NOT_FOUND && !got);
    assert(rvx_file_read_async(p, f, out, 4, done, NULL) == OK);
    run_reader();
    fire();
    assert(results == 3 && last == NOT_FOUND && !last_got && opened == closed);
    fail_open = 0;
    fail_seek = 1;
    assert(rvx_file_read(p, f, out, 4, &got) == NOT_FOUND && opened == closed);
    fail_seek = 0;
    assert(rvx_file_read(p, f, out, 4, &got) == OK && out[0] == BASE);
    rvx_file_close(p, f);
    assert(opened == closed && !p->files && !p->live);

    /* A computer takes the disk: a queued read finishes, its file closes and the
     * callback still gets the bytes. The handle fails from then on. */
    results = 0;
    assert(rvx_asset_open(p, "a", &f) == OK);
    assert(rvx_file_read_async(p, f, out, 4, done, NULL) == OK);
    yields = 1;
    rvx_finish_reads();
    assert(!yields && !results && f->busy && opened == closed);
    /* Again right before the volume goes. */
    rvx_finish_reads();
    fire();
    assert(results == 1 && last == OK && last_got == 4 && out[0] == BASE);
    calls = 0;
    assert(rvx_file_read(p, f, out, 4, &got) == NOT_FOUND && !got);
    assert(rvx_file_seek(p, f, 0) == NOT_FOUND);
    assert(rvx_file_read_async(p, f, out, 4, done, NULL) == OK);
    run_reader();
    fire();
    assert(results == 2 && last == NOT_FOUND && !last_got);
    f->bounded = 0;
    f->writable = 1;
    assert(rvx_file_size(p, f, &bytes) == NOT_FOUND);
    assert(rvx_file_write(p, f, out, 4) == NOT_FOUND);
    rvx_file_close(p, f);
    assert(!calls && !p->files && !p->live);
    /* rvx_finish_reads leaves a file without a read open. */
    assert(rvx_asset_open(p, "a", &f) == OK);
    assert(rvx_file_read(p, f, out, 4, &got) == OK);
    rvx_finish_reads();
    assert(opened == closed + 1 && rvx_file_read(p, f, out, 4, &got) == OK);
    /* rvx_files_detach closes it, and its handle fails from then on. */
    rvx_files_detach(p);
    assert(opened == closed && p->files == f && !f->busy);
    calls = 0;
    assert(rvx_file_read(p, f, out, 4, &got) == NOT_FOUND && !got);
    assert(rvx_file_seek(p, f, 0) == NOT_FOUND);
    rvx_files_detach(p);
    rvx_file_close(p, f);
    assert(!calls && !p->files && !p->live);

    /* It waits for the call of another task, which finds the file taken. */
    assert(rvx_asset_open(p, "a", &f) == OK);
    assert(rvx_file_read(p, f, out, 4, &got) == OK);
    f->busy = FILE_CALL;
    assert(rvx_file_read(p, f, out, 4, &got) == CONFLICT && !got);
    assert(rvx_file_seek(p, f, 0) == CONFLICT);
    assert(rvx_file_size(p, f, &bytes) == CONFLICT);
    assert(rvx_file_write(p, f, out, 4) == CONFLICT);
    assert(rvx_file_read_async(p, f, out, 4, done, NULL) == CONFLICT);
    in_call = f;
    yields = 1;
    rvx_files_detach(p);
    assert(!yields && opened == closed);
    /* So does a close. */
    f->busy = FILE_CALL;
    in_call = f;
    yields = 1;
    rvx_file_close(p, f);
    assert(!yields && !p->files && !p->live);

    /* It does not wait for a finished read whose callback has not run. */
    results = 0;
    assert(rvx_asset_open(p, "a", &f) == OK);
    assert(rvx_file_read_async(p, f, out, 4, done, NULL) == OK);
    run_reader();
    assert(opened == closed + 1);
    rvx_files_detach(p);
    assert(opened == closed && f->busy == FILE_READING);
    fire();
    assert(results == 1 && last == OK && last_got == 4 && !f->busy);
    /* A file in memory and one that never opened stay usable. */
    File *memory, *unopened;
    rvx_file_close(p, f);
    assert(rvx_asset_open(p, "a", &memory) == OK);
    memory->unopened = NULL;
    memory->memory = disk;
    assert(rvx_asset_open(p, "a", &unopened) == OK);
    rvx_files_detach(p);
    assert(rvx_file_read(p, memory, out, 4, &got) == OK && got == 4);
    assert(rvx_file_read(p, unopened, out, 4, &got) == OK && got == 4);
    rvx_file_close(p, unopened);
    rvx_file_close(p, memory);
    rvx_file_close(p, memory);
    assert(opened == closed && !p->files && !p->live);

    /* A name leads into the folder of its call and never out of it. */
    struct osos_path path;
    strcpy(p->id, "eq");
    assert(build_path(p, "a/b", ROOT_DATA, 0, &path));
    assert(!strcmp(path.text, "/Reprise/Data/Extensions/eq/a/b"));
    assert(build_path(p, "a/b", ROOT_CACHE, 0, &path));
    assert(!strcmp(path.text, "/Reprise/Cache/Extensions/eq/a/b"));
    assert(build_path(p, "", ROOT_CACHE, 1, &path));
    assert(!strcmp(path.text, "/Reprise/Cache/Extensions/eq"));
    assert(!build_path(p, "", ROOT_CACHE, 0, &path));
    assert(!build_path(p, "../x", ROOT_CACHE, 0, &path));
    assert(rvx_cache_file_open(p, "..", 1, &f) == BAD_ARGUMENT);
    free(p);
    return 0;
}
