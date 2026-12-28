/* SPDX-License-Identifier: GPL-3.0-only */

/* From extensions/battery-percentage/percent.c, by lgreitis and
 * 5pz2sbz8zy-crypto. */

#include "estimate.h"

enum {
    WINDOW = 30, /* readings the average spans, 2 s apart */
    WINDOW_MINUTE = 5,
    WINDOW_MINUTE_CHARGING = 2,
    SETTLE_SAMPLES = 30,
    TRUST_SAMPLES = 5, /* from then on a percentage outlives a change of the charger */
    STEP_SAMPLES = 7,  /* between two steps of 1 % */
    CHARGING_MAX = 990,
    /* Tenths of a percent the level must be off before the display moves. */
    SETTLE_BAND = 12,
    BAND = 15,
    RECOVERY_BAND = 120, /* up, on battery */
    FAST_BAND = 100,     /* so far off, STEP_SAMPLES does not hold it */
};

/* Millivolts at 0 to 100 % in steps of 10 %, from Rockbox's
 * firmware/target/arm/s5l8702/ipod6g/powermgmt-6g.c. */
static const uint16_t curves[2][11] = {
    [ESTIMATE_DISCHARGING] = {3500, 3670, 3720, 3750, 3770, 3800, 3860, 3920, 3980,
                              4070, 4170},
    [ESTIMATE_CHARGING] = {3700, 3820, 3900, 3950, 3990, 4030, 4070, 4120, 4170, 4190,
                           4200},
};

void estimate_init(struct estimate *e)
{
    *e = (struct estimate){.percent = -1, .settling = 1};
}

void estimate_distrust(struct estimate *e)
{
    e->settling = 1;
    e->samples = 0;
}

int32_t estimate_voltage(uint32_t raw)
{
    if (raw > ESTIMATE_ADC_MAX)
        return -1;
    return (int32_t)((raw * (2000u * 256u) + 511u) / ESTIMATE_ADC_MAX + (2250u << 8));
}

int estimate_level(int32_t mv_q8, uint8_t mode)
{
    if (mode == ESTIMATE_FULL)
        return 1000;
    const uint16_t *curve = curves[mode];
    int max = mode == ESTIMATE_CHARGING ? CHARGING_MAX : 1000;
    if (mv_q8 <= curve[0] << 8)
        return 0;
    if (mv_q8 >= curve[10] << 8)
        return max;
    int i = 0;
    while (curve[i + 1] << 8 <= mv_q8)
        i++;
    int32_t low = curve[i] << 8, span = (curve[i + 1] << 8) - low;
    int level = i * 100 + (int)(((mv_q8 - low) * 100 + span / 2) / span);
    return level < max ? level : max;
}

static void average(struct estimate *e, int32_t mv_q8, int minute)
{
    if (!e->started || !e->samples) {
        e->mv_q8 = mv_q8;
        e->samples = 1;
        e->started = 1;
        return;
    }
    uint32_t window = !minute                        ? WINDOW
                      : e->mode == ESTIMATE_CHARGING ? WINDOW_MINUTE_CHARGING
                                                     : WINDOW_MINUTE;
    int32_t n = (int32_t)(e->samples < window ? e->samples + 1 : window);
    int32_t off = mv_q8 - e->mv_q8;
    e->mv_q8 += (off >= 0 ? off + n / 2 : off - n / 2) / n;
    if (e->samples < UINT32_MAX)
        e->samples++;
}

/* One step of `percent` toward `level`, after a pause unless `level` is far off. A minute
 * reading brings it to within a point. */
static void step(struct estimate *e, int level, int minute)
{
    int target = (level + 5) / 10, off = level - e->percent * 10;
    if (e->since_step < STEP_SAMPLES && (off < 0 ? -off : off) < FAST_BAND)
        return;
    if (off < 0)
        e->percent =
            (int8_t)(minute && target + 1 < e->percent ? target + 1 : e->percent - 1);
    else
        e->percent =
            (int8_t)(minute && target - 1 > e->percent ? target - 1 : e->percent + 1);
    e->since_step = 0;
}

int estimate_step(struct estimate *e, uint32_t raw, int valid, uint8_t mode, int minute)
{
    if (mode != e->mode) {
        /* The voltage jumps with the charger. The percentage goes on from where it is. One
         * from the first few readings starts again on the new curve. */
        if (e->samples >= TRUST_SAMPLES)
            e->settling = 0;
        e->mode = mode;
        e->samples = e->since_step = 0;
        e->full = 0;
    }
    int32_t mv_q8 = valid ? estimate_voltage(raw) : -1;
    if (mv_q8 >= 0)
        average(e, mv_q8, minute);
    if (mode == ESTIMATE_FULL) {
        /* The first reading may catch the charger's pins as they change. */
        if (e->full)
            e->settling = 0;
        if (e->full || e->percent < 0)
            e->percent = 100;
        e->full = 1;
        return e->percent;
    }
    if (mv_q8 < 0)
        return e->percent;

    int level = estimate_level(e->mv_q8, mode), at = e->percent * 10;
    if (e->percent < 0) {
        e->percent = (int8_t)((level + 5) / 10);
        return e->percent;
    }
    if (minute)
        e->since_step = STEP_SAMPLES;
    else if (e->since_step < UINT32_MAX)
        e->since_step++;

    if (e->settling && e->samples <= SETTLE_SAMPLES) {
        if (e->samples == 1 || level <= at - SETTLE_BAND || level >= at + SETTLE_BAND ||
            level == 0 || level == 1000)
            e->percent = (int8_t)((level + 5) / 10);
        return e->percent;
    }
    e->settling = 0;

    if (mode == ESTIMATE_CHARGING) {
        /* The charger lifts the voltage, by less than between the two curves at first. The
         * level lies between what they say. */
        int most = estimate_level(e->mv_q8, ESTIMATE_DISCHARGING);
        if (e->percent > CHARGING_MAX / 10)
            e->percent = CHARGING_MAX / 10;
        else if (at < CHARGING_MAX && (level >= at + BAND || level == CHARGING_MAX))
            step(e, level, minute);
        else if (at > 0 && most <= at - BAND)
            step(e, most, minute);
    } else if (at > 0 && (level <= at - BAND || level == 0)) {
        step(e, level, minute);
    } else if (at < 1000 && level >= at + RECOVERY_BAND) {
        step(e, e->percent * 10 + 10, 0);
    }
    return e->percent;
}
