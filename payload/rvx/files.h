/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "internal.h"

struct rvx_file {
    File *next;
    void *handle;
    u32 base, size, pos;
    int writable, bounded;
    int busy; /* a read of rvx_file_read_async is queued or running */
};

static inline File **rvx_find_file(Pkg *p, File *f)
{
    File **it = &p->files;
    while (*it && *it != f)
        it = &(*it)->next;
    return it;
}
