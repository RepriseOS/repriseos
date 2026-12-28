/* SPDX-License-Identifier: GPL-3.0-only */
/* The warning about the memory limit of a manifest. */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/resident/patch.h"
#include "../../../core/runtime/internal.h"
#include "../../../rvx-sdk/rv_api.h"
#undef _Static_assert
#undef PATCH_ARM
#define PATCH_ARM
#define osos_import_alloc(bytes) calloc(1, bytes)
#define osos_import_free free
#include "../../../core/runtime/memory/heap.c"

Pkg *rvx_packages;
const struct rvx_host rvx_exports;
const uint8_t __rvx_boot_start[1];
static int locked, logging, lines;
static Pkg *logged;
static char line[128];

u32 cfw_rvx_lock(void)
{
    assert(!locked);
    return locked = 1;
}

void cfw_rvx_unlock(u32 state)
{
    assert(locked && state);
    locked = 0;
}

int rvx_trim_bitmaps(u32 bytes)
{
    (void)bytes;
    return 0;
}

void rvx_forget_colors(Pkg *p, const void *data, u32 bytes)
{
    (void)p, (void)data, (void)bytes;
}

void rvx_forget_provider(Pkg *p, const void *data, u32 bytes)
{
    (void)p, (void)data, (void)bytes;
}

void rvx_forget_reload(Pkg *p, const void *data, u32 bytes)
{
    (void)p, (void)data, (void)bytes;
}

/* As the log does, the first line takes a buffer that counts too. */
uint32_t rv_log_write(rv_extension_handle self, uint32_t level, const char *format, ...)
{
    assert(!locked && level == RV_LOG_LEVEL_WARN);
    if (!logging)
        return 0;
    logged = (Pkg *)self;
    rvx_count_alloc(logged, 4096);
    va_list arguments;
    va_start(arguments, format);
    int n = vsnprintf(line, sizeof line, format, arguments);
    va_end(arguments);
    lines++;
    return (uint32_t)n;
}

int main(void)
{
    static Pkg free_one, small = {.memory = 8192, .next = &free_one};
    rvx_packages = &small;
    logging = 1;

    /* Up to the limit, and without one: no line. */
    void *a = rvx_alloc(&small, 8192 - 8 - sizeof(struct rvx_block)),
         *b = rvx_alloc(&free_one, 100000);
    assert(small.live == 8192);
    rvx_memory_tick();
    assert(!lines);

    /* Over it while logging is off: nothing yet, and the memory is there. */
    logging = 0;
    void *c = rvx_alloc(&small, 1000);
    assert(a && b && c);
    rvx_memory_tick();
    assert(!lines && !small.memory_told);

    /* Freed again before the pass: the most it held counts. */
    logging = 1;
    void *d = rvx_alloc(&small, 1000);
    rvx_free(&small, d);
    rvx_free(&small, c);
    rvx_memory_tick();
    assert(lines == 1 && logged == &small);
    assert(!strcmp(line, "used 11 KB of memory, the manifest says 8 KB"));

    /* Once only. */
    c = rvx_alloc(&small, 100000);
    rvx_memory_tick();
    rvx_memory_tick();
    assert(lines == 1);

    rvx_free_all(&small);
    rvx_free_all(&free_one);
    assert(small.live == heap_cost(4096) && !free_one.live);
    puts("PASS: memory limit");
    return 0;
}
