/* SPDX-License-Identifier: GPL-3.0-only */

/* The descriptor of the core library trial (trial.c), apart for its host test. */

#include "runtime/internal.h"

/* The question, its timer and the saves need it until the restart. */
static int idle(void)
{
    return 0;
}

const struct rvx_library rvx_library __attribute__((used, section(".rvx.overlay"))) = {
    RVX_LIBRARY_MAGIC, rvx_library_exports, NULL, idle, &rvx_trial_calls};
