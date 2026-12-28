/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include <stdint.h>

struct canvas_clock {
    uint32_t last_us, sleeps;
    uint8_t paused;
};

/* A sleep may span multiple wraps of the microsecond clock. Start a fresh
 * period on the first timer event with the LCD back on. */
static inline int canvas_elapsed(struct canvas_clock *clock, uint32_t now,
                                 uint32_t sleeps, int lcd_off, uint32_t *elapsed)
{
    if (lcd_off) {
        clock->paused = 1;
        return 0;
    }
    int resume = clock->paused || clock->sleeps != sleeps;
    *elapsed = (now - clock->last_us) / 1000;
    *clock = (struct canvas_clock){now, sleeps, 0};
    return !resume;
}
