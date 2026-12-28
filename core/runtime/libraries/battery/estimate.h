/* SPDX-License-Identifier: GPL-3.0-only */

/* The battery level in steps of 1 %, from the voltage. Without the firmware. */
#pragma once
#include <stdint.h>

enum { ESTIMATE_ADC_MAX = 1023 };

enum estimate_mode {
    ESTIMATE_DISCHARGING,
    ESTIMATE_CHARGING,
    ESTIMATE_FULL,
};

struct estimate {
    int32_t mv_q8;       /* the averaged voltage in 1/256 mV */
    uint32_t samples;    /* since the start or the last change of `mode` */
    uint32_t since_step; /* samples since `percent` last moved */
    uint8_t mode;        /* enum estimate_mode */
    uint8_t started;     /* has a reading */
    uint8_t settling;    /* follows the first readings both ways */
    uint8_t full;        /* the last reading was ESTIMATE_FULL too */
    int8_t percent;      /* -1 before the first reading */
};

void estimate_init(struct estimate *);
/* The next readings settle again, as after estimate_init. */
void estimate_distrust(struct estimate *);
/* The voltage of a Battery_ReadAdc value in 1/256 mV; -1 above ESTIMATE_ADC_MAX. */
int32_t estimate_voltage(uint32_t raw);
/* Tenths of a percent for a voltage on the curve of `mode`. */
int estimate_level(int32_t mv_q8, uint8_t mode);
/* Takes one reading and returns the percentage, -1 before the first good one. `valid` is
 * 0 for a failed read. `minute` is 1 for a reading a minute after the last one: it
 * counts for more than one of a series 2 s apart. */
int estimate_step(struct estimate *, uint32_t raw, int valid, uint8_t mode, int minute);
