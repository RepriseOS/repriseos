/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright 2026 the RepriseOS and RevolaOS authors.
 * Based on the UI resources by lgreitis.
 */
#pragma once
#include "native_ui.h"

/* Cloning stock layouts (native_layout.c), for the screen kinds of
 * native_clones.c. */

static inline const void *stock(uint32_t type, uint32_t id, uint32_t *bytes)
{
    return osos_resource_get(rvx_bank, type, id, bytes);
}

static inline void set(uint32_t type, uint32_t id, const void *data, uint32_t bytes)
{
    native_set(type, id, data, bytes);
}

/* The VCvs of one instance with the title view's source and the item table
 * rebound and `extra` sources applied: a block per view holding option blocks,
 * or one ViewBinding_ItemTable block naming the ITEM table. `titled` says the
 * instance's template has the title view. That view gets the title also where
 * the stock VCvs binds it to no source. `vcvs` may be NULL when the instance
 * has none. Returns the bytes written, 0 when nothing changed. */
uint32_t core_rebind_views(struct core_writer *w, const void *vcvs,
                           const struct layout_clone *c,
                           const struct view_sources *extra, int titled);
