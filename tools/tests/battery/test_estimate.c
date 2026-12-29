/* SPDX-License-Identifier: GPL-3.0-only */

/* From extensions/battery-percentage/tests/contracts.c, by lgreitis. */

#include "estimate.h"
#include <assert.h>

static uint32_t mv_to_raw(int mv)
{
    if (mv <= 2250)
        return 0;
    uint32_t raw = (uint32_t)(((mv - 2250) * 1023 + 1000) / 2000);
    return raw > ESTIMATE_ADC_MAX ? ESTIMATE_ADC_MAX : raw;
}

static void test_adc_and_curves(void)
{
    assert(estimate_voltage(0) == (2250 << 8));
    assert(estimate_voltage(1023) == (4250 << 8));
    assert(estimate_voltage(1024) == -1);
    /* Emulator default raw 844 -> ~3900 mV. */
    int32_t q8_844 = estimate_voltage(844);
    assert(q8_844 >= (3899 << 8) && q8_844 <= (3901 << 8));

    /* Discharge curve knots and interpolation. */
    assert(estimate_level(3400 << 8, ESTIMATE_DISCHARGING) == 0);
    assert(estimate_level(3500 << 8, ESTIMATE_DISCHARGING) == 0);
    assert(estimate_level(3670 << 8, ESTIMATE_DISCHARGING) == 100);
    assert(estimate_level(3760 << 8, ESTIMATE_DISCHARGING) == 350);
    assert(estimate_level(3900 << 8, ESTIMATE_DISCHARGING) == 667);
    assert(estimate_level(4170 << 8, ESTIMATE_DISCHARGING) == 1000);
    assert(estimate_level(4250 << 8, ESTIMATE_DISCHARGING) == 1000);

    /* Charge curve knots and 99% clamp while actively charging. */
    assert(estimate_level(3700 << 8, ESTIMATE_CHARGING) == 0);
    assert(estimate_level(3900 << 8, ESTIMATE_CHARGING) == 200);
    assert(estimate_level(4095 << 8, ESTIMATE_CHARGING) == 650);
    assert(estimate_level(4190 << 8, ESTIMATE_CHARGING) == 900);
    assert(estimate_level(4200 << 8, ESTIMATE_CHARGING) == 990);
    assert(estimate_level(4250 << 8, ESTIMATE_CHARGING) == 990);

    /* Full mode always reports 100.0%. */
    assert(estimate_level(3900 << 8, ESTIMATE_FULL) == 1000);
}

static void test_boot_and_settling(void)
{
    struct estimate est;
    estimate_init(&est);

    /* Failed ADC before init yields -1. */
    assert(estimate_step(&est, 0, 0, ESTIMATE_DISCHARGING, 0) == -1);
    assert(estimate_step(&est, 2000, 1, ESTIMATE_DISCHARGING, 0) == -1);

    /* Saggy first boot read (~3850 mV -> 58%) recovers smoothly to ~67% (3900 mV)
     * during the cold-boot settling window. */
    int p0 = estimate_step(&est, mv_to_raw(3850), 1, ESTIMATE_DISCHARGING, 0);
    assert(p0 >= 57 && p0 <= 59);
    int p = p0;
    for (int i = 0; i < 20; i++)
        p = estimate_step(&est, mv_to_raw(3900), 1, ESTIMATE_DISCHARGING, 0);
    assert(p >= 65 && p <= 67);
}

static void test_steady_monotonic_and_hysteresis(void)
{
    struct estimate est;
    estimate_init(&est);

    /* Settle at 3760 mV (35%, flattest region of the Li-ion curve). */
    int p = -1;
    for (int i = 0; i < 30 + 5; i++)
        p = estimate_step(&est, mv_to_raw(3760), 1, ESTIMATE_DISCHARGING, 0);
    assert(p == 35);

    /* Brief 10 s backlight sag (-12 mV -> 5 ticks) is absorbed by EMA + hysteresis. */
    for (int i = 0; i < 5; i++)
        p = estimate_step(&est, mv_to_raw(3748), 1, ESTIMATE_DISCHARGING, 0);
    assert(p == 35);

    /* Moderate upward voltage bounce (+10 mV -> ~40%) must NOT tick up while discharging. */
    for (int i = 0; i < 40; i++)
        p = estimate_step(&est, mv_to_raw(3770), 1, ESTIMATE_DISCHARGING, 0);
    assert(p == 35);

    /* Re-settle at 3760 mV, then sustain a real slow discharge to 3740 mV (~27%). */
    for (int i = 0; i < 60; i++)
        p = estimate_step(&est, mv_to_raw(3760), 1, ESTIMATE_DISCHARGING, 0);
    int prev = p;
    for (int i = 0; i < 120; i++) {
        p = estimate_step(&est, mv_to_raw(3740), 1, ESTIMATE_DISCHARGING, 0);
        assert(p <= prev);
        assert(prev - p <= 1);
        prev = p;
    }
    assert(p >= 26 && p <= 28);

    /* Extreme sustained rebound after heavy load (>= 12% above displayed) recovers slowly. */
    for (int i = 0; i < 120; i++)
        p = estimate_step(&est, mv_to_raw(3900), 1, ESTIMATE_DISCHARGING, 0);
    assert(p > 35);
}

static void test_minute_samples(void)
{
    struct estimate est;
    estimate_init(&est);
    int p = -1;
    for (int i = 0; i < 30; i++)
        p = estimate_step(&est, mv_to_raw(3800), 1, ESTIMATE_DISCHARGING, 0);
    assert(p == 50);

    /* One minute with a dip of 20 mV, as while the disk runs. */
    p = estimate_step(&est, mv_to_raw(3780), 1, ESTIMATE_DISCHARGING, 1);
    assert(p == 50);

    /* An hour from 3800 to 3770 mV (40%): the display falls with it. */
    for (int i = 0; i < 60; i++) {
        int next =
            estimate_step(&est, mv_to_raw(3800 - i / 2), 1, ESTIMATE_DISCHARGING, 1);
        assert(next <= p && next >= p - 2);
        assert(next <= 50 - i / 6 + 4);
        p = next;
    }
    assert(p >= 40 && p <= 42);

    /* The 2 s samples after a wake continue the average: a dip of 20 s moves it by 2. */
    int before = p;
    for (int i = 0; i < 10; i++)
        p = estimate_step(&est, mv_to_raw(3750), 1, ESTIMATE_DISCHARGING, 0);
    assert(p <= before && p >= before - 2);

    /* A sleep took the battery to 3720 mV (20%): the display is there in 10 minutes. */
    for (int i = 0; i < 30; i++)
        p = estimate_step(&est, mv_to_raw(3720), 1, ESTIMATE_DISCHARGING, 0);
    for (int i = 0; i < 10; i++)
        p = estimate_step(&est, mv_to_raw(3720), 1, ESTIMATE_DISCHARGING, 1);
    assert(p >= 20 && p <= 23);

    /* Charging from 40% to 90% in an hour: the display keeps up. */
    p = estimate_step(&est, mv_to_raw(4000), 1, ESTIMATE_CHARGING, 0);
    for (int i = 0; i < 30; i++)
        p = estimate_step(&est, mv_to_raw(4000), 1, ESTIMATE_CHARGING, 0);
    for (int i = 0; i < 60; i++) {
        int mv = 3990 + i * 200 / 60;
        int next = estimate_step(&est, mv_to_raw(mv), 1, ESTIMATE_CHARGING, 1);
        assert(next >= p);
        p = next;
        int real = estimate_level((int32_t)mv << 8, ESTIMATE_CHARGING) / 10;
        assert(p <= real + 3 && p >= real - 6);
    }
    assert(p >= 80);
}

static int run(struct estimate *est, int mv, uint8_t mode, int minute, int count)
{
    int p = -1;
    while (count--)
        p = estimate_step(est, mv_to_raw(mv), 1, mode, minute);
    return p;
}

/* At 50% the charger lifts 3800 mV by 50 to 200 mV. Neither that nor pulling it out again
 * after a minute moves the display by more than two points. */
static void test_plugging_in_and_out(void)
{
    for (int rise = 50; rise <= 200; rise += 50) {
        struct estimate est;
        estimate_init(&est);
        assert(run(&est, 3800, ESTIMATE_DISCHARGING, 0, 40) == 50);
        for (int i = 0; i < 30; i++) {
            int p = run(&est, 3800 + rise, ESTIMATE_CHARGING, 0, 1);
            assert(p == 50);
        }
        for (int i = 0; i < 30; i++) {
            int p = run(&est, 3830 - i, ESTIMATE_DISCHARGING, 0, 1);
            assert(p >= 48 && p <= 50);
        }
        assert(run(&est, 3800, ESTIMATE_DISCHARGING, 1, 20) >= 48);
    }
}

/* From 50% to full: the display rises, and only once the charge curve is past it. */
static void test_charging(void)
{
    struct estimate est;
    estimate_init(&est);
    int p = run(&est, 3800, ESTIMATE_DISCHARGING, 0, 40);
    for (int mv = 3950; mv <= 4200; mv += 2) {
        int next = run(&est, mv, ESTIMATE_CHARGING, 1, 1);
        assert(next >= p && next <= 99);
        p = next;
    }
    assert(run(&est, 4200, ESTIMATE_CHARGING, 1, 10) == 99);
    assert(run(&est, 4190, ESTIMATE_CHARGING, 0, 20) == 99);
    assert(run(&est, 4200, ESTIMATE_FULL, 0, 2) == 100);
    /* Pulled out when full: down in single steps, though the voltage falls at once. */
    for (int i = 0; i < 60; i++) {
        int next = run(&est, 4110, ESTIMATE_DISCHARGING, 0, 1);
        p = i ? p : 100;
        assert(next <= p && next >= p - 1);
        p = next;
    }
    /* A new charge of a full battery does not read 100% before it is done. */
    estimate_init(&est);
    assert(run(&est, 4200, ESTIMATE_FULL, 0, 2) == 100);
    assert(run(&est, 4190, ESTIMATE_CHARGING, 0, 1) == 99);
}

/* A charger too weak for the iPod: the voltage falls, and the display with it. */
static void test_weak_charger(void)
{
    struct estimate est;
    estimate_init(&est);
    assert(run(&est, 3800, ESTIMATE_DISCHARGING, 0, 40) == 50);
    int p = run(&est, 3700, ESTIMATE_CHARGING, 1, 30);
    assert(p >= 16 && p <= 19);
}

/* One reading of FULL as the charger is connected changes nothing. */
static void test_false_full(void)
{
    struct estimate est;
    estimate_init(&est);
    int p = run(&est, 3750, ESTIMATE_DISCHARGING, 0, 40);
    assert(p == 30);
    assert(run(&est, 3950, ESTIMATE_FULL, 0, 1) == 30);
    assert(run(&est, 3950, ESTIMATE_CHARGING, 0, 30) == 30);
    /* The same right after a start. */
    estimate_init(&est);
    assert(run(&est, 3950, ESTIMATE_FULL, 0, 1) == 100);
    assert(run(&est, 3950, ESTIMATE_CHARGING, 0, 1) == 30);
}

/* A percentage from the first readings starts again on the curve of the new state. */
static void test_unsettled(void)
{
    struct estimate est;
    estimate_init(&est);
    assert(run(&est, 3950, ESTIMATE_DISCHARGING, 0, 1) == 75);
    assert(run(&est, 3950, ESTIMATE_CHARGING, 0, 1) == 30);
    /* Ten seconds are enough to keep it. */
    estimate_init(&est);
    assert(run(&est, 3800, ESTIMATE_DISCHARGING, 0, 5) == 50);
    assert(run(&est, 3850, ESTIMATE_CHARGING, 0, 30) == 50);
    /* The same after a long sleep. A failed reading keeps the old one. */
    estimate_init(&est);
    assert(run(&est, 3950, ESTIMATE_DISCHARGING, 0, 40) == 75);
    estimate_distrust(&est);
    assert(estimate_step(&est, 0, 0, ESTIMATE_CHARGING, 0) == 75);
    assert(run(&est, 3950, ESTIMATE_CHARGING, 0, 1) == 30);
}

/* A start on the charger has only the charge curve. */
static void test_start_on_charger(void)
{
    struct estimate est;
    estimate_init(&est);
    assert(run(&est, 4095, ESTIMATE_CHARGING, 0, 1) == 65);
}

/* Failed readings leave the display alone. */
static void test_failed_reading(void)
{
    struct estimate est;
    estimate_init(&est);
    assert(run(&est, 3800, ESTIMATE_DISCHARGING, 0, 40) == 50);
    for (int i = 0; i < 100; i++)
        assert(estimate_step(&est, 0, 0, i & 1, i & 2) == 50);
}

int main(void)
{
    test_adc_and_curves();
    test_boot_and_settling();
    test_steady_monotonic_and_hysteresis();
    test_minute_samples();
    test_plugging_in_and_out();
    test_charging();
    test_weak_charger();
    test_false_full();
    test_unsettled();
    test_start_on_charger();
    test_failed_reading();
    return 0;
}
