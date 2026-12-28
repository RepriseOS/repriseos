/* SPDX-License-Identifier: GPL-3.0-only */
/* What osos_file_open_status makes of the handle Apple's open leaves behind. */
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#define _Static_assert(...)
#include "../../../rvx-sdk/osos-2.0.5.h"
#undef ADDR_Runtime_OperatorNew
#undef ADDR_FileHandle_Open
#undef ADDR_FileHandle_IsOpen
#undef ADDR_File_CloseLegacyHandle
#define ADDR_Runtime_OperatorNew ((uintptr_t)native_new)
#define ADDR_FileHandle_Open ((uintptr_t)native_open)
#define ADDR_FileHandle_IsOpen ((uintptr_t)native_is_open)
#define ADDR_File_CloseLegacyHandle ((uintptr_t)native_close)
static void *native_new(uint32_t bytes);
static void *native_open(void *h, const char *name, int read, int volume, uint32_t bytes,
                         int buffers, int create);
static int native_is_open(void *h);
static int native_close(void *h);
#include "../../../core/apple/osos.h"
#undef _Static_assert

static int live, no_memory, leaves_status, status, descriptor;

static void *native_new(uint32_t bytes)
{
    if (no_memory)
        return NULL;
    void *h = malloc(bytes);
    assert(h);
    live++;
    return memset(h, 0xa5, bytes); /* what the heap held before */
}

static void *native_open(void *h, const char *name, int read, int volume, uint32_t bytes,
                         int buffers, int create)
{
    assert(!strcmp(name, "/a") && !volume && !create && read <= 1);
    assert(bytes == FileHandle_DefaultBufferBytes && buffers == FileHandle_DefaultBufferCount);
    if (!leaves_status)
        *(int *)(void *)((uint8_t *)h + FileHandle_status) = status;
    *(int *)(void *)((uint8_t *)h + FileHandle_descriptor) = descriptor;
    return h;
}

static int native_is_open(void *h)
{
    return *(int *)(void *)((uint8_t *)h + FileHandle_descriptor) != -1;
}

static int native_close(void *h)
{
    live--;
    free(h);
    return 0;
}

static int opened(int write, int answer, int fd)
{
    static const struct osos_path path = {.text = "/a"};
    void *handle = NULL;
    status = answer;
    descriptor = fd;
    int result = osos_file_open_status(&path, write, &handle);
    assert(!result == (handle != NULL) && live == !result);
    if (handle)
        native_close(handle);
    return result;
}

int main(void)
{
    assert(!opened(0, FileStatus_Ok, 3) && !opened(1, FileStatus_Ok, 3));
    assert(opened(0, FileStatus_NotFound, -1) == FileStatus_NotFound);
    /* A new file, and a file in a folder that is missing. */
    assert(!opened(1, FileStatus_NotFound, 3));
    assert(opened(1, FileStatus_NotFound, -1) == FileStatus_NotFound);
    assert(opened(1, FileStatus_VolumeUnavailable, -1) == FileStatus_VolumeUnavailable);
    /* Another handle excludes this one: Apple stores no status. */
    leaves_status = 1;
    assert(opened(1, 0, -1) == FileStatus_OpenForWrite);
    no_memory = 1;
    assert(opened(0, 0, -1) == FileStatus_NoSlot);
    return 0;
}
