/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's screens the interface draws while Apple's controller stays on top (drawn.c). */

#pragma once
#include "apple.h"

struct drawn_layout {
    u32 screen, layout;
    uint8_t kind, step; /* `kind` is the bit of the screen in `kinds` */
};

struct drawn_group {
    const struct drawn_layout *layouts;
    uint8_t count;
    /* Reads what Apple's screen shows into the zeroed struct of the callback. */
    void (*read)(void *top, const struct drawn_layout *l, void *out);
    /* Adds what only a draw needs. NULL for nothing. */
    void (*complete)(void *top, void *out);
    uint8_t covered;           /* layouts with the template */
    const struct screen *skin; /* NULL: the screens are Apple's */
    u32 kinds;
};

enum { DRAWN_STATE_WORDS = 16 };

extern struct drawn_group page_lock_group, page_recording_group;

/* Answers rv_interface_lock_set and the calls like it. `all` has the bits of all kinds. */
int page_drawn_set(struct drawn_group *g, Pkg *p, const char *screen, u32 kinds,
                   u32 all);
/* Gives an event of `controller` to the `input` of the canvas that draws it. 1 when the
 * canvas took it or closed the screen. */
int page_drawn_input(struct drawn_group *g, void *controller, void *event);
/* Copies a text of Apple's, NULL for none. A cut one ends on a whole UTF-8 character. 1
 * when it is another text than before. */
int page_drawn_text(char *kept, u32 capacity, const char *now);
