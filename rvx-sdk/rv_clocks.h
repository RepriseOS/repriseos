/* SPDX-License-Identifier: GPL-3.0-only */

/* The clocks and the stopwatch of Extras: the library `clocks` (API 3.0).
 *
 * The calls run on the UI task. Those that only read run in a draw callback too. The others
 * return RV_BAD_CONTEXT there. Every call returns RV_NOT_READY before the extension's
 * `ready`. They need the capability `clocks`. */

#ifndef RV_CLOCKS_H
#define RV_CLOCKS_H
#include "rv_api.h"
#include <stdint.h>

/* Extras > Clocks. `zone` is a row of rv_stock_time_zone, which gives the city and its
 * time. -1 for a city that list lacks. */
int (rv_clock_count)(uint32_t *count);
int (rv_clock_get)(uint32_t index, int32_t *zone);
/* Adds a clock at the end, changes the city of one or removes one. The iPod writes its file
 * before the call returns. RV_CONFLICT for removing the only clock. */
int (rv_clock_add)(rv_extension_handle self, int32_t zone);
int (rv_clock_set)(rv_extension_handle self, uint32_t index, int32_t zone);
int (rv_clock_remove)(rv_extension_handle self, uint32_t index);

enum rv_stopwatch_state {
    RV_STOPWATCH_STATE_NONE, /* no session to go on with */
    RV_STOPWATCH_STATE_RUNNING,
    RV_STOPWATCH_STATE_PAUSED,
};

/* A session. The times are in milliseconds. Set `size` before the call. */
struct rv_stopwatch_session {
    uint32_t size;
    uint32_t start;     /* local wall-clock seconds since 1970 */
    uint32_t total;     /* up to 24 hours */
    uint32_t lap;       /* the lap that runs, 0 in a session that ended */
    uint32_t lap_count; /* the laps that ended. The iPod keeps the last 199 */
    uint32_t shortest, longest, average; /* of them, 0 without one */
    uint8_t state;      /* rv_stopwatch_state, NONE for a session that ended */
};

/* What the stopwatch does. */
int (rv_stopwatch_state)(enum rv_stopwatch_state *state);
/* Goes on with a paused session, or starts a new one. */
int (rv_stopwatch_start)(rv_extension_handle self);
int (rv_stopwatch_pause)(rv_extension_handle self);
/* Ends the lap and starts the next one. RV_CONFLICT unless the stopwatch runs. */
int (rv_stopwatch_lap)(rv_extension_handle self);
/* Ends the session with its last lap. It stays in the log. */
int (rv_stopwatch_end)(rv_extension_handle self);

/* The log. A session that has not ended is the one at index 0. */
int (rv_stopwatch_session_count)(uint32_t *count);
int (rv_stopwatch_session_get)(uint32_t index, struct rv_stopwatch_session *session);
/* The session chosen in Apple's list, for a canvas in place of
 * RV_STOCK_SCREEN_STOPWATCH_SESSION. RV_NOT_FOUND without one. */
int (rv_stopwatch_chosen)(uint32_t *index);
/* The length of a lap that ended, the first one at 0. */
int (rv_stopwatch_lap_get)(uint32_t index, uint32_t lap, uint32_t *milliseconds);
int (rv_stopwatch_session_remove)(rv_extension_handle self, uint32_t index);
int (rv_stopwatch_clear)(rv_extension_handle self);

#endif
