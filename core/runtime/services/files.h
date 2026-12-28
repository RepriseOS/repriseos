/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "runtime/internal.h"

struct osos_path;

struct rvx_file {
    File *next;
    void *handle; /* NULL for one in memory, which `memory` starts, or unopened */
    const uint8_t *memory;
    struct bitmap_cache *cache; /* the cache `memory` lies in, NULL for the boot's */
    u32 base, size, pos;
    int writable, bounded;
    /* The package's file, which the first read opens. Its path. */
    const char *unopened;
    volatile int busy; /* a call of a task or rvx_files_detach is on it */
};

/* What a name is for (names.c). */
enum { RVX_FILE_READ, RVX_FILE_WRITE, RVX_FILE_LIST };

/* The path on the disk of an extension's name for a file. BAD_ARGUMENT for a
 * name that is not valid, RV_READ_ONLY for a write where it cannot write. */
int rvx_file_resolve(Pkg *, const char *name, int use, struct osos_path *);
/* The length of `head` when `text` starts with it, in either case, else 0. */
u32 rvx_name_starts(const char *text, const char *head);

/* Closes the package's handles on the disk. Their owners still close the files. */
void rvx_files_detach(Pkg *);
