/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "runtime/ui/screen.h"
#include "runtime/services/files.h"

/* RVX format 1 and RVMF version 5. */
struct rvx_header {
    uint32_t magic, format, sdk_api, firmware, manifest_bytes, entries, hash;
};

struct module_header {
    u32 text, data, bss, relocs, entry, imports, exports;
};

struct symbol_import {
    u32 offset, library, symbol;
};

enum { MAX_MANIFEST = 1024, MAX_IMAGE = 2 * 1024 * 1024 };

/* The packages of `folder` join `list` in the order of their file names. */
void rvx_scan(Pkg **list, const char *folder);
/* RVX_RUNNING for a package the runtime can start, else why it cannot. */
int rvx_inspect(Pkg *p, void *f);
struct rvx_lists;
/* Decodes the manifest's lists: enum rvx_lists_result. RVX_LISTS_OK for a package
 * rvx_inspect accepted. */
int rvx_package_lists(const Pkg *p, struct rvx_lists *out);
/* Whether a manifest describes a library, as any SDK packs one. */
int rvx_is_library(const struct rvx_manifest *m);
/* The installed library whose id has the hash, NULL for none. */
Pkg *rvx_library(u32 hash);
/* Whether the runtime answers the library itself, as it does reprise. */
int rvx_is_runtime_library(u32 hash);
/* Whether the manifest's library at `index` is optional: its imports stay 0
 * when it is missing, not running or lacks the function. */
int rvx_optional(const Pkg *p, unsigned index);

/* What `loading` holds while a module loads, before and after its first call. */
enum { RVX_READING = 1, RVX_RUNNING_CODE };

/* Reads module `index` from *source, links it and calls its entry. 0 when it
 * cannot run; the caller releases what it left. Closes *source once all is read,
 * before the module's first call. */
int rvx_link_module(Pkg *p, u32 index, const struct module_header *h, File **source);
