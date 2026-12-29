/* SPDX-License-Identifier: GPL-3.0-only */
/* Drawn moves from one canvas to another, for `.draw` of an rv_move:
 *
 *     .transition = RV_TRANSITION_DRAWN,
 *     .move = RV_MOVE(.draw = rv_move_flip, .from = RV_EDGE_LEFT, .ms = 400),
 *
 * They are the core library `transitions`. A `draw` of your own can call one of them and
 * paint over `frame->out`. */
#ifndef RV_TRANSITIONS_H
#define RV_TRANSITIONS_H
#include "rv_api.h"

/* These come from the edge `.from`. */

/* The canvas below steps back and dims, the one above slides over it with a shadow. */
void (rv_move_card)(const struct rv_move_frame *frame);
/* Two sides of one card that turns around its middle. */
void (rv_move_flip)(const struct rv_move_frame *frame);
/* Two sides of a cube that turns. */
void (rv_move_cube)(const struct rv_move_frame *frame);
/* The canvas below is a page that turns over. */
void (rv_move_page_turn)(const struct rv_move_frame *frame);
/* A soft edge runs across. */
void (rv_move_wipe)(const struct rv_move_frame *frame);
/* Slats of 40 pixels open. */
void (rv_move_blinds)(const struct rv_move_frame *frame);

/* These have no direction. */

/* One turns into the other. */
void (rv_move_cross_fade)(const struct rv_move_frame *frame);
/* The canvas below fades to RV_COLOR_ROLE_BACKGROUND, and the one above comes from it. */
void (rv_move_fade_through)(const struct rv_move_frame *frame);
/* The canvas above grows from half its size and fades in. With a `.rect` it grows from
 * there, such as the cover of the row the user chose. */
void (rv_move_zoom)(const struct rv_move_frame *frame);
/* Both grow. The one below fades away in front. */
void (rv_move_zoom_through)(const struct rv_move_frame *frame);
/* A circle opens from the middle. */
void (rv_move_iris)(const struct rv_move_frame *frame);
/* Squares of 4 pixels change one after another. */
void (rv_move_dissolve)(const struct rv_move_frame *frame);
#endif
