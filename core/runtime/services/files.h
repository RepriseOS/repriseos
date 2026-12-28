/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "runtime/internal.h"

struct rvx_file {
    File *next;
    void *handle; /* NULL for one in memory, which `memory` starts, unopened or lost */
    const uint8_t *memory;
    struct bitmap_cache *cache; /* the cache `memory` lies in, NULL for the boot's */
    u32 base, size, pos;
    int writable, bounded;
    /* The package's file, which the first read opens. Its path. */
    const char *unopened;
    int busy; /* a read of rvx_file_read_async is queued or running */
};

/* Opens a file rvx_asset_open left unopened, on the task that reads it. */
int rvx_file_ready(File *);

/* Closes the file on the disk. The extension keeps its handle, whose calls fail. */
void rvx_file_lose(File *);

/* Whether `f` is one of the package's open files. Several tasks open and close
 * files, so the list changes and is read under cfw_rvx_lock. */
static inline int rvx_has_file(const Pkg *p, const File *f)
{
    u32 irq = cfw_rvx_lock();
    const File *it = p->files;
    while (it && it != f)
        it = it->next;
    cfw_rvx_unlock(irq);
    return it != NULL;
}
