/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include <stdint.h>

enum push_milestone { PUSH_OPENED = 1, PUSH_LAYOUT_CHANGED = 2, PUSH_RESUME = 4 };

static inline int push_ready(uint8_t *pending, enum push_milestone milestone,
                             int covered)
{
    if (!(*pending & milestone))
        return 0;
    *pending &= ~milestone;
    if (!*pending && covered)
        *pending = PUSH_RESUME;
    return *pending == 0;
}
