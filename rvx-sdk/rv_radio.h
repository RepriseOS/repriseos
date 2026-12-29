/* SPDX-License-Identifier: GPL-3.0-only */

/* The FM radio of Apple's Radio Remote: the library `radio` (API 3.0).
 *
 * Every call runs on the UI task and returns at once. The radio answers later, and
 * RV_EVENT_RADIO tells of it. A call returns RV_NOT_READY before the extension's `ready`
 * and RV_NOT_FOUND while no radio is connected. rv_radio_get and rv_radio_preset_get
 * work in a draw callback. The other calls return RV_BAD_CONTEXT there.
 *
 * rv_player_volume_set sets the volume, RV_STOCK_SETTING_RADIO_REGION the region. An
 * interface puts its own screen in place of Apple's with RV_STOCK_SCREEN_RADIO. */

#ifndef RV_RADIO_H
#define RV_RADIO_H
#include "rv_api.h"
#include <stdint.h>

enum rv_radio_state {
    RV_RADIO_STATE_PLAYING,
    RV_RADIO_STATE_PAUSED,
    RV_RADIO_STATE_STOPPED, /* also after music or a recording started */
};

/* Set `size` before the call. */
struct rv_radio {
    uint32_t size;
    uint8_t state;    /* rv_radio_state */
    uint8_t preset;   /* 1 for a preset. */
    int8_t seeking;   /* 1 up, -1 down, 0 for none. */
    int8_t scanning;  /* the same, from rv_radio_scan until it stops. */
    uint32_t khz;     /* 98500 for 98.5 MHz. */
    uint32_t minimum, maximum, step; /* of the region, in kHz. */
    /* The texts stay valid until the callback returns or another call changes the radio. */
    const char *name; /* of the preset, as the station sent it. "" for none. */
    const char *text; /* the radio text, up to 64 characters. "" for none. */
};

/* What the radio does. The first call outside of a draw starts RV_EVENT_RADIO. */
int (rv_radio_get)(struct rv_radio *out);

/* Plays the radio on its frequency, also after a pause. Music stops. RV_CONFLICT during a
 * Voice Memos recording. */
int (rv_radio_play)(rv_extension_handle self);
/* Turns the radio off until rv_radio_play. What the station sends meanwhile is lost. */
int (rv_radio_pause)(rv_extension_handle self);
/* The same, and the Play button of Apple's screens starts music again. */
int (rv_radio_stop)(rv_extension_handle self);

/* Sets the frequency, rounded to the nearest step of the region. RV_BAD_ARGUMENT outside
 * of the region. A radio that is off keeps it for rv_radio_play. */
int (rv_radio_tune)(rv_extension_handle self, uint32_t khz);

/* Looks for the next station, up for a `direction` above 0 and down below 0. The
 * frequency stays when there is none, and `seeking` ends after 15 seconds. RV_CONFLICT
 * while the radio is off, RV_BAD_ARGUMENT for 0. */
int (rv_radio_seek)(rv_extension_handle self, int direction);
/* Seeks again and again, with about 3 seconds on each station. 0 stops. Every
 * other call that changes the radio stops it too. */
int (rv_radio_scan)(rv_extension_handle self, int direction);

struct rv_radio_preset {
    uint32_t size; /* sizeof(struct rv_radio_preset), set it before the call. */
    uint32_t khz;
    const char *name; /* what the station sent, "" for none. Valid as in
                       * struct rv_radio. */
};

/* The preset `index` of the region, sorted by frequency. Read from 0 up to RV_NOT_FOUND.
 * Works without a radio. RV_BAD_ARGUMENT when `preset` is NULL or its `size` is wrong. */
int (rv_radio_preset_get)(uint32_t index, struct rv_radio_preset *preset);
/* Adds the frequency to the presets of the region, rounded as in rv_radio_tune, or removes
 * it for 0 in `on`. RV_OK also when nothing changes. RV_BAD_ARGUMENT outside of the region.
 * Apple saves the presets before a sleep and a restart. */
int (rv_radio_preset_set)(rv_extension_handle self, uint32_t khz, int on);
/* Goes to the next preset above for a `direction` above 0 and below for one below 0. It
 * goes around at the end. RV_NOT_FOUND also without presets. */
int (rv_radio_preset_step)(rv_extension_handle self, int direction);

#endif
