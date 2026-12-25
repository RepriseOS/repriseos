/* SPDX-License-Identifier: GPL-3.0-only */

/* The descriptor of the core library log (log.c). The host test of
 * patching/tests includes log.c, so the descriptor has its own file. */

#include "../../internal.h"

/* The buffers of the extensions outlive a free of the image. */
static int idle(void)
{
    return 0;
}

const struct rvx_library rvx_library __attribute__((used, section(".rvx.overlay"))) = {
    RVX_LIBRARY_MAGIC, rvx_library_exports, NULL, idle, &rvx_log_calls};
