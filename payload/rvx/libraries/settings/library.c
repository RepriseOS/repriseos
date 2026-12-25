/* SPDX-License-Identifier: GPL-3.0-only */

/* The descriptor of the core library settings (settings.c). The host test
 * of patching/tests includes settings.c, so the descriptor has its own file. */

#include "../../internal.h"

const struct rvx_library rvx_library __attribute__((used, section(".rvx.overlay"))) = {
    RVX_LIBRARY_MAGIC, rvx_library_exports, NULL, NULL, NULL};
