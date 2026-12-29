/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "screen.h"

/* Opens `f` with `open` once its screen's `prepare` agrees. After RV_OK from
 * `prepare` the screen gets its `released` also when `open` fails; `*released` is
 * then 1. */
static inline int open_prepared(struct frame *f, void *parent,
                                int (*open)(struct frame *, void *), uint8_t *released)
{
    /* A page of an interface takes the frame's `screen` over. */
    const struct screen *s = f->screen;
    if (s->prepare) {
        void *controller = f->ctx.controller;
        f->ctx.controller = NULL;
        int refused = s->prepare(&f->ctx);
        f->ctx.controller = controller;
        if (refused)
            return refused;
    }
    int result = open(f, parent);
    if (result && s->prepare) {
        *released = 1;
        f->ctx.controller = NULL;
        f->ctx.leaving = 1;
        if (s->released)
            s->released(&f->ctx);
    }
    return result;
}
