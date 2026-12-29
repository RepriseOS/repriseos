/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "runtime/ui/screen.h"
#include "runtime/services/files.h"

struct symbol_import {
    u32 offset, library, symbol;
};

struct rvx_lists;
/* Decodes the manifest's lists: enum rvx_lists_result. RVX_LISTS_OK for a package
 * rvx_find_packages accepted. */
int rvx_package_lists(const Pkg *p, struct rvx_lists *out);
/* Whether a manifest describes a library, as any SDK packs one. */
int rvx_is_library(const struct rvx_manifest *m);
/* The installed library whose id has the hash, NULL for none. */
Pkg *rvx_library(u32 hash);
/* Whether the runtime answers the library itself, as it does reprise. */
int rvx_is_runtime_library(u32 hash);
/* Whether the manifest's library at `index` is optional: the package starts
 * without it. */
int rvx_optional(const Pkg *p, unsigned index);

/* What `loading` holds while a module loads, before and after its first call. */
enum { RVX_READING = 1, RVX_RUNNING_CODE };

/* Reads module `index` from *source, links it and calls its entry. 0 when it
 * cannot run; the caller releases what it left. Closes *source once all is read,
 * before the module's first call. */
int rvx_link_module(Pkg *p, u32 index, const struct module_header *h, File **source);
