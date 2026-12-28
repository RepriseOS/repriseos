/* SPDX-License-Identifier: GPL-3.0-only */
/* What screens.c, canvas.c and screen_input.c share. */
#pragma once
#include "runtime/ui/native/native_ui.h"
#include "push.h"
#include "resident/patch.h"

typedef void (*TimerOp)(void *);

/* screens.c */
/* The open screen of `controller`, NULL for one of Apple's. */
struct frame *rvx_frame_of(void *controller);
/* The controller on top of the navigation stack. */
void *rvx_top_controller(void);
/* Runs the screen's `closed`. */
void rvx_screen_closed(struct frame *f);
/* Records a push milestone of `f`. The last one runs `settled`. */
void rvx_advance_push(struct frame *f, void *controller, enum push_milestone milestone);
/* Methods of the screens' controller classes. */
PATCH_ARM int rvx_screen_event(void *controller, void *e);
PATCH_ARM u32 rvx_screen_destroy(void *controller, u32 mode);
PATCH_ARM u32 rvx_screen_deactivate(void *controller, u32 leaving);

/* canvas.c */
/* Runs the popped canvas's `closed` if it is due and forgets it. */
void rvx_canvas_drop(void);
/* Canvas `f` popped: keeps it for its last draw. Runs a due `closed` of the
 * canvas popped before it. */
void rvx_canvas_popped(struct frame *f);
/* Each grace tick, before frames are freed: drops the popped canvas when this
 * tick frees it. */
void rvx_canvas_retiring(void);
/* Ticks canvas `f`, when it has a tick, counting from this moment. */
void rvx_canvas_start_tick(struct frame *f);
/* Stops the ticks of `f`. */
void rvx_canvas_stop_tick(const struct frame *f);
/* Around a push from a canvas, `leaving` 1, or a return to one from Now Playing
 * or a full-width list: the whole screen slides, unless something chose a
 * transition. The end takes what the begin returned. */
u32 rvx_slide_begin(int leaving);
void rvx_slide_end(u32 slides);

/* screen_input.c */
/* A screen opens: the wheel starts without motion. */
void rvx_input_reset(void);
/* 1 when the screen consumed the event `e` of `kind`. */
int rvx_screen_input(struct frame *f, u32 kind, void *e);
/* Drops the pressed buttons of `f`, which closes. */
void rvx_input_forget(const struct frame *f);
