/* SPDX-License-Identifier: GPL-3.0-only */

/* The package files while the boot reads them. Each file is read once, from its
 * start in large requests, to check its hash. Its first KEPT bytes stay in one
 * heap block until the extensions run and the menu icons are cached: a hard
 * disk seeks for every file opened again. The modules, texts and icons lie at
 * the start of a package, a large package's other data behind them. */

#include "runtime/internal.h"
#include "runtime/runtime.h"
#include "osos.h"
#include "rv_debug.h"

enum { KEPT = 160 << 10, CHUNK = 64 << 10, FILES = 64, ROOM = 2048 << 10 };

/* Heap that stays free beside the block for the extensions that start. */
enum { RESERVE = 4096 << 10 };

static struct boot_files {
    u32 count, used;

    struct {
        const Pkg *pkg;
        u32 at, bytes;
    } files[FILES];

    uint8_t data[] __attribute__((aligned(32)));
} *held;

#define BLOCK (sizeof *held + ROOM + CHUNK + 31)

static void *block; /* the heap block it lies in */
/* The boot and the open files that read from the block. */
static u32 readers;

RVX_BOOT void rvx_boot_files_begin(void)
{
    if (rv_heap_free_bytes() < BLOCK + RESERVE)
        return;
    block = NATIVE_CALL(Heap_Allocate)(BLOCK);
    if (!block)
        return;
    held = (struct boot_files *)(((uintptr_t)block + 31) & ~31u);
    held->count = held->used = 0;
    readers = 1;
}

/* Another task may still read a package: the last reader frees the block. */
void rvx_boot_release(void)
{
    u32 irq = cfw_rvx_lock();
    int last = !--readers;
    if (last)
        held = NULL;
    cfw_rvx_unlock(irq);
    if (last)
        osos_import_free(block);
}

RVX_BOOT void rvx_boot_files_end(void)
{
    if (!held)
        return;
    held->count = 0;
    rvx_boot_release();
}

RVX_BOOT void rvx_boot_moved(const Pkg *from, const Pkg *to)
{
    for (u32 i = 0; held && i < held->count; i++)
        if (held->files[i].pkg == from)
            held->files[i].pkg = to;
}

/* The start of the file in memory when that has `e`. */
static const uint8_t *find(const Pkg *p, const struct entry *e)
{
    for (u32 i = 0; held && i < held->count; i++)
        if (held->files[i].pkg == p)
            return e->offset + e->stored <= held->files[i].bytes
                       ? held->data + held->files[i].at
                       : NULL;
    return NULL;
}

u32 rvx_boot_files_bytes(void)
{
    return held ? BLOCK : 0;
}

const uint8_t *rvx_boot_take(const Pkg *p, const struct entry *e)
{
    u32 irq = cfw_rvx_lock();
    const uint8_t *file = find(p, e);
    if (file)
        readers++;
    cfw_rvx_unlock(irq);
    return file;
}

RVX_BOOT int rvx_boot_read(Pkg *p, void *file, u32 bytes, u32 header, u32 expected)
{
    u32 sector[128], hash = 2166136261u, got;
    if (osos_file_seek(file, 0, 0))
        return 0;
    for (u32 done = 0; done < bytes; done += got) {
        /* Requests that are a multiple of a sector, from one on. */
        uint8_t *to = (uint8_t *)sector;
        u32 n = sizeof sector, skip = done ? 0 : header, keep = 0;
        if (held) {
            to = held->data + held->used;
            n = (ROOM + CHUNK - held->used) & ~(CHUNK - 1u);
            u32 kept = bytes < KEPT ? bytes : KEPT;
            keep = !done && held->count < FILES && kept <= ROOM - held->used;
            if (keep)
                n = kept;
        }
        if (n > bytes - done)
            n = bytes - done;
        if (osos_file_read(file, to, n, &got) || got != n)
            return 0;
        hash = cfw_hash(hash, to + skip, n - skip);
        if (keep) {
            held->files[held->count].pkg = p;
            held->files[held->count].at = held->used;
            held->files[held->count++].bytes = n;
            held->used += (n + 31) & ~31u;
        }
    }
    return hash == expected;
}
