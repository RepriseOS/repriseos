/* SPDX-License-Identifier: GPL-3.0-only */
/* What screens.c, canvas.c and screen_input.c share. */
#pragma once
#include "runtime/ui/native/native_ui.h"
#include "push.h"
#include "resident/patch.h"


/* screens.c */
/* The open screen of `controller`, NULL for one of Apple's. */
struct frame *rvx_frame_of(void *controller);
/* Whether no screen may open now, because the iPod is locked or a lock screen is on top. */
int rvx_locked(void);
/* Whether the iPod waits for its combination, also while no lock screen is on top. */
int rvx_combination_needed(void);

/* Whether the power controller opens Apple's `screen` and closes it again. */
static inline int rvx_power_screen(u32 screen)
{
    return screen == RES_ChargingMode_Screen || screen == RES_NowPlaying_Idle_Screen;
}
int rvx_leave_game(void);
/* Records a push milestone of `f`. The last one runs `settled`. */
void rvx_advance_push(struct frame *f, void *controller, enum push_milestone milestone);
/* Methods of the screens' controller classes. */
PATCH_ARM int rvx_screen_event(void *controller, void *e);
PATCH_ARM u32 rvx_screen_destroy(void *controller, u32 mode);
PATCH_ARM u32 rvx_screen_deactivate(void *controller, u32 leaving);

/* A frame for a screen of `p`, which the caller sets, and its push over
 * `parent`, the top controller for NULL. A failed push frees the frame. */
struct frame *rvx_new_frame(Pkg *p, void *arg);
int rvx_present(struct frame *f, void *parent);

/* How the next screen moves, for one push or pop. */
static inline uint16_t *rvx_saved_transition(void)
{
    return &RV_FIELD(NATIVE_CALL(UI_GetLayoutManager)(), LayoutManager_saved_transition,
                     uint16_t);
}

/* The events of `layout`, for a controller that never shows: they otherwise load as
 * its screen opens. `definition` is the offset of its screen definition. */
static inline void rvx_load_events(void *controller, u32 definition, u32 layout)
{
    void *prepared = NATIVE_CALL(ScreenDefinition_GetOrInsertLayout)(
        (uint8_t *)controller + definition, layout);
    if (!prepared)
        return;
    void *events = ((void *(*)(void *))ADDR_UI_GetLayoutEventTable)(prepared);
    NATIVE_CALL(Controller_AssignEventMap)(controller, events);
    NATIVE_CALL(UI_ClearLayoutEventTables)(prepared);
}

/* moves.c */
/* The canvas each of the two templates shows, and the template on screen. Two
 * canvases never share one while both are on screen. The third template draws the
 * rows at the top and the bottom: they stay still while the two move. The rows are 0
 * except from a move between two canvases until the canvas gives way to another
 * screen. */
extern struct canvases {
    struct frame *in[2];
    uint8_t shown, fixed_top, fixed_bottom;
} rvx_canvases;
/* The canvas slides under or over another screen than a canvas next: the rows
 * that stay still are its own again. */
void rvx_canvas_leaves(void);
void rvx_moves_bind(void);
/* `f` is freed. */
void rvx_canvas_forget(const struct frame *f);
/* Whether layout `layout` shows canvas `f`. */
int rvx_canvas_shows(const struct frame *f, u32 layout);
/* The canvas controllers' method that shows a layout. */
PATCH_ARM void rvx_canvas_show_layout(void *controller, u32 layout, int entering,
                                      int pushes, u32 reason);

/* canvas.c */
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
/* A screen came over canvas `f`: notes in the package that a button did it. */
void rvx_input_covered(const struct frame *f);
