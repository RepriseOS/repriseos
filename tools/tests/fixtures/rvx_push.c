/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include "../../../core/runtime/ui/canvas_clock.h"
#include "../../../core/runtime/ui/push.h"

int main(void)
{
    uint8_t early = PUSH_OPENED | PUSH_LAYOUT_CHANGED;
    uint8_t late = PUSH_OPENED | PUSH_LAYOUT_CHANGED;

    assert(!push_ready(&early, PUSH_LAYOUT_CHANGED, 0));
    assert(!push_ready(&early, PUSH_LAYOUT_CHANGED, 0));
    assert(!push_ready(&late, PUSH_OPENED, 0));
    assert(push_ready(&early, PUSH_OPENED, 0));
    assert(!push_ready(&early, PUSH_LAYOUT_CHANGED, 0));
    assert(push_ready(&late, PUSH_LAYOUT_CHANGED, 0));
    assert(!push_ready(&late, PUSH_OPENED, 0));

    uint8_t closed = 0;
    assert(!push_ready(&closed, PUSH_LAYOUT_CHANGED, 0));
    assert(!push_ready(&closed, PUSH_OPENED, 0));
    uint8_t covered = PUSH_OPENED | PUSH_LAYOUT_CHANGED;
    assert(!push_ready(&covered, PUSH_LAYOUT_CHANGED, 0));
    assert(!push_ready(&covered, PUSH_OPENED, 1));
    assert(covered == PUSH_RESUME);
    assert(!push_ready(&covered, PUSH_RESUME, 1));
    assert(push_ready(&covered, PUSH_RESUME, 0));
    assert(!push_ready(&covered, PUSH_RESUME, 0));
    assert(!push_ready(&closed, PUSH_RESUME, 0));

    struct canvas_clock clock = {UINT32_MAX - 999, 0, 0};
    uint32_t ms;
    assert(canvas_elapsed(&clock, 32000, 0, 0, &ms) && ms == 33);
    assert(!canvas_elapsed(&clock, 65000, 0, 1, &ms));
    assert(!canvas_elapsed(&clock, 315000, 0, 1, &ms));
    assert(!canvas_elapsed(&clock, 565000, 0, 0, &ms));
    assert(canvas_elapsed(&clock, 598000, 0, 0, &ms) && ms == 33);
    /* Standby suspended the timer before it could observe the LCD off. */
    assert(!canvas_elapsed(&clock, 100, 1, 0, &ms));
    assert(canvas_elapsed(&clock, 33100, 1, 0, &ms) && ms == 33);
    return 0;
}
