/* SPDX-License-Identifier: GPL-3.0-only */
/* The files of an extension: results, handles that two tasks use, and disk mode. */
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

enum { SIZE = 100 * 1024 };

static uint8_t disk[SIZE];
static u32 size, position;
static char path_seen[260], folder_seen[260];
static int opened, closed, status, largest, deleted;
/* Runs inside the next native read, as another task does meanwhile. */
static void (*during)(void);

static int fake_open(const struct osos_path *path, int write, void **handle)
{
    strcpy(path_seen, path->text);
    assert(!path->volume);
    if (status)
        return status;
    if (write && !size)
        size = 0;
    opened++;
    position = 0;
    *handle = disk;
    return 0;
}

static int fake_seek(void *handle, uint64_t offset, int origin)
{
    assert(handle == disk && !origin);
    if (status)
        return status;
    if (offset > size)
        return FileStatus_EndOfFile;
    position = (u32)offset;
    return 0;
}

static int fake_read(void *handle, void *out, u32 bytes, u32 *got)
{
    assert(handle == disk);
    if (during) {
        void (*call)(void) = during;
        during = NULL;
        call();
    }
    if ((int)bytes > largest)
        largest = (int)bytes;
    if (status)
        return status;
    *got = size - position < bytes ? size - position : bytes;
    memcpy(out, disk + position, *got);
    position += *got;
    return *got < bytes ? (int)FileError_EndOfFile : 0;
}

static int short_write;

static int fake_write(void *handle, const void *data, u32 bytes, u32 *written)
{
    assert(handle == disk);
    if (status)
        return status;
    if (short_write)
        bytes /= 2;
    assert(position + bytes <= SIZE);
    if (bytes)
        memcpy(disk + position, data, bytes);
    position += bytes;
    if (position > size)
        size = position;
    *written = bytes;
    return 0;
}

static int fake_size(void *handle, u32 *bytes)
{
    assert(handle == disk);
    *bytes = size;
    return status;
}

static void fake_close(void *handle)
{
    assert(handle == disk && opened > closed);
    closed++;
}

static int fake_delete(const struct osos_path *path)
{
    strcpy(path_seen, path->text);
    deleted++;
    return status;
}

/* A folder with three entries. */
static unsigned listed;
#define osos_path_string_init(string) ((void)(string))
#define osos_path_string_text(string) ((void)(string), names[listed - 1])
#define osos_path_string_destroy(string) ((void)(string))
#define osos_directory_init(dir, path, recursive)                                      \
    ((void)(dir), assert(!(recursive)), strcpy(path_seen, path), listed = 0)
#define osos_directory_next(dir, string, is_dir)                                       \
    (*(is_dir) = listed == 1, listed++ < sizeof names / sizeof names[0])
#define osos_directory_destroy(dir) ((void)(dir))
static const char *const names[] = {"a", "folder", "b"};

#include "files_host.h"

static int fake_create_folder(const char *path, u32 flags)
{
    assert(!flags && *path);
    strcpy(folder_seen, path);
    return 0;
}

static Pkg *p;
static File *f, *g;
static uint8_t out[SIZE + 8];
static u32 got, bytes;
static int yields;
static void (*on_yield)(void);

void Scheduler_YieldOrDelay(u32 delay)
{
    assert(delay == 1);
    yields++;
    if (on_yield)
        on_yield();
}

/* Every call on a handle another task is in. */
static void second_task(void)
{
    assert(rvx_file_read(p, f, out, 1, &bytes) == CONFLICT && !bytes);
    assert(rvx_file_write(p, f, out, 1) == CONFLICT);
    assert(rvx_file_seek(p, f, 0) == CONFLICT);
    assert(rvx_file_size(p, f, &bytes) == CONFLICT);
}

static void leave_call(void)
{
    f->busy = 0;
}

static unsigned seen;

static int each(const char *name, int folder, void *arg)
{
    assert(!strcmp(name, names[seen]) && folder == (seen == 1) && arg == &seen);
    return ++seen != 2;
}

static int all(const char *name, int folder, void *arg)
{
    (void)name, (void)folder, (void)arg;
    seen++;
    return 1;
}

int main(void)
{
    static const char strings[] = "Themes\0Fonts";
    struct rvx_manifest manifest = {.content_count = 2};
    p = calloc(1, sizeof *p + 1);
    assert(p);
    p->manifest = &manifest;
    p->strings = strings;
    strcpy(p->id, "sample");
    writes_list = "/Notes";
    for (u32 i = 0; i < SIZE; i++)
        disk[i] = (uint8_t)(i * 7);

    /* Places, and what the disk answers. */
    assert(rvx_file_open(p, "a", RV_FILE_READ, NULL) == BAD_ARGUMENT);
    assert(rvx_file_open(p, "a", RV_FILE_NONE, &f) == BAD_ARGUMENT && !f);
    assert(rvx_file_open(p, "a", 3, &f) == BAD_ARGUMENT);
    assert(rvx_file_open(p, NULL, RV_FILE_READ, &f) == BAD_ARGUMENT);
    assert(rvx_file_open(p, "content:Themes/a", RV_FILE_WRITE, &f) == RV_READ_ONLY);
    assert(rvx_file_open(p, "/a.txt", RV_FILE_WRITE, &f) == RV_READ_ONLY && !opened);
    static const struct {
        int status, result;
    } answers[] = {
        {FileStatus_NotFound, NOT_FOUND},      {(int)FileError_NotFound, NOT_FOUND},
        {FileStatus_OpenForRead, CONFLICT},    {FileStatus_OpenForWrite, CONFLICT},
        {FileStatus_NotPermitted, RV_DISK_ERROR}, {-35, RV_DISK_ERROR},
    };
    for (unsigned i = 0; i < sizeof answers / sizeof answers[0]; i++) {
        status = answers[i].status;
        f = (File *)out;
        assert(rvx_file_open(p, "a", RV_FILE_READ, &f) == answers[i].result && !f);
        assert(rvx_file_delete(p, "a") == answers[i].result);
    }
    status = 0;
    assert(!p->files && !p->live);

    /* A write creates the folders above the file. The root has none. */
    size = 0;
    assert(rvx_file_open(p, "presets/a.bin", RV_FILE_WRITE, &f) == OK);
    assert(!strcmp(folder_seen, "/Reprise/Data/Extensions/sample/presets"));
    assert(!strcmp(path_seen, "/Reprise/Data/Extensions/sample/presets/a.bin"));
    assert(rvx_file_write(p, f, "abcdef", 6) == OK && f->pos == 6);
    assert(rvx_file_size(p, f, &bytes) == OK && bytes == 6);
    assert(rvx_file_seek(p, f, 7) == BAD_ARGUMENT && f->pos == 6);
    assert(rvx_file_seek(p, f, 2) == OK);
    assert(rvx_file_read(p, f, out, 2, &got) == OK && got == 2 && out[0] == 'c');
    assert(rvx_file_read(p, f, out, 9, &got) == OK && got == 2 && out[0] == 'e');
    assert(rvx_file_read(p, f, out, 9, &got) == OK && !got);
    assert(rvx_file_write(p, f, NULL, 1) == BAD_ARGUMENT);
    short_write = 1;
    assert(rvx_file_write(p, f, "abcd", 4) == RV_DISK_ERROR && f->pos == 8);
    short_write = 0;
    status = FileStatus_VolumeUnavailable;
    assert(rvx_file_read(p, f, out, 1, &got) == RV_DISK_ERROR);
    assert(rvx_file_write(p, f, "a", 1) == RV_DISK_ERROR);
    assert(rvx_file_seek(p, f, 0) == RV_DISK_ERROR);
    assert(rvx_file_size(p, f, &bytes) == RV_DISK_ERROR);
    status = 0;
    rvx_file_close(p, f);
    assert(opened == 1 && closed == 1 && !p->live);
    assert(rvx_file_read(p, f, out, 1, &got) == BAD_ARGUMENT);
    rvx_file_close(p, NULL);
    folder_seen[0] = 0;
    writes_list = "/Notes.txt";
    assert(rvx_file_open(p, "/Notes.txt", RV_FILE_WRITE, &f) == OK && !folder_seen[0]);
    rvx_file_close(p, f);

    /* A handle for reading refuses a write. A long read goes in chunks. */
    size = SIZE;
    for (u32 i = 0; i < SIZE; i++)
        disk[i] = (uint8_t)(i * 7);
    assert(rvx_file_open(p, "/iPod_Control/a", RV_FILE_READ, &f) == OK);
    assert(rvx_file_write(p, f, "a", 1) == RV_READ_ONLY);
    largest = 0;
    assert(rvx_file_read(p, f, out, SIZE + 8, &got) == OK && got == SIZE);
    assert(largest == READ_CHUNK && !memcmp(out, disk, SIZE) && f->pos == SIZE);

    /* Another task on the handle, and a close that waits for it. */
    assert(rvx_file_seek(p, f, 0) == OK);
    during = second_task;
    assert(rvx_file_read(p, f, out, 4, &got) == OK && got == 4 && !during);
    f->busy = 1;
    on_yield = leave_call;
    rvx_file_close(p, f);
    assert(yields == 1 && opened == closed && !p->files);

    /* Disk mode closes the handles on the disk, after the calls on them. */
    assert(rvx_file_open(p, "a", RV_FILE_READ, &g) == OK);
    assert(rvx_file_open(p, "b", RV_FILE_WRITE, &f) == OK);
    File held = {.memory = disk, .size = 9, .bounded = 1, .next = p->files, .busy = 1};
    p->files = &held;
    f->busy = 1;
    rvx_files_detach(p);
    held.busy = 0;
    assert(yields == 2 && opened == closed && !f->handle && !g->handle);
    assert(rvx_file_read(p, g, out, 1, &got) == RV_DISK_ERROR && !got);
    assert(rvx_file_write(p, f, "a", 1) == RV_DISK_ERROR);
    assert(rvx_file_seek(p, f, 0) == RV_DISK_ERROR);
    assert(rvx_file_size(p, g, &bytes) == RV_DISK_ERROR);
    assert(rvx_file_read(p, &held, out, 20, &got) == OK && got == 9);
    p->files = held.next;
    rvx_file_close(p, f);
    rvx_file_close(p, g);
    assert(opened == closed && !p->files && !p->live);

    /* A list ends when `each` returns 0. */
    assert(rvx_file_list(p, "", each, &seen) == OK && seen == 2);
    assert(!strcmp(path_seen, "/Reprise/Data/Extensions/sample"));
    seen = 0;
    assert(rvx_file_list(p, "content:Themes", all, NULL) == OK && seen == 3);
    assert(!strcmp(path_seen, "/Reprise/Themes"));
    assert(rvx_file_list(p, "/", all, NULL) == OK && !strcmp(path_seen, "/"));
    assert(rvx_file_list(p, "content:Logs", all, NULL) == BAD_ARGUMENT);
    assert(rvx_file_list(p, "asset:a", all, NULL) == BAD_ARGUMENT);
    assert(rvx_file_list(p, "", NULL, NULL) == BAD_ARGUMENT);

    /* A delete needs the right to write. */
    deleted = 0;
    assert(rvx_file_delete(p, "a") == OK && deleted == 1);
    assert(rvx_file_delete(p, "/Notes.txt") == OK && deleted == 2);
    assert(rvx_file_delete(p, "/other") == RV_READ_ONLY);
    assert(rvx_file_delete(p, "firmware:") == RV_READ_ONLY);
    assert(rvx_file_delete(p, "asset:a") == BAD_ARGUMENT && deleted == 2);

    /* The start of an extension makes its content folders. */
    folder_seen[0] = 0;
    rvx_content_create(p);
    assert(!strcmp(folder_seen, "/Reprise/Fonts"));
    assert(!p->live);
    free(p);
    return 0;
}
