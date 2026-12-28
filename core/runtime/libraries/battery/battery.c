/* SPDX-License-Identifier: GPL-3.0-only */

/* The battery (rv_battery_get) and its event.
 *
 * estimate.c works out the percentage from the voltage. After the first call, a change of
 * the charger and a sleep the library reads the voltage every 2 s for a minute, then once
 * a minute, also in the dark. */

#include "estimate.h"
#include "runtime/internal.h"
#include "runtime/hooks/core_sites.h"
#include "runtime/services/ui_timer.h"
#include "osos.h"
#include "osos-2.0.5.h"
#include "rv_api.h"
#include "rv_events.h"

enum {
    CHARGE_CHARGING = 1, /* Power_GetChargeState */
    CHARGE_FULL = 3,
    SETTLE_MS = 2000,
    SETTLE_SAMPLES = 30,
    MINUTE_MS = 60000,
    SLEPT_SECONDS = 150, /* so long since the last reading, the iPod slept */
    SLEPT_LONG_SECONDS = 12 * 60 * 60, /* and the percentage may be far off */
};

static struct estimate estimate;
static uint8_t started, settle_left;
static volatile uint8_t moved;
static uint32_t last_read; /* seconds, from the RTC */

static struct {
    int8_t percent;
    uint8_t mode, plugged_in;
} told;

static uint32_t clock(void)
{
    uint8_t date[DateTime_bytes] __attribute__((aligned(4))) = {0};
    NATIVE_CALL(RTC_ReadDateTime)((struct DateTime *)date);
    return (uint32_t)NATIVE_CALL(DateTime_ToUnixSeconds)(date, 0);
}

static uint8_t charger(void)
{
    uint32_t state = NATIVE_CALL(Power_GetChargeState)();
    return state == CHARGE_FULL       ? ESTIMATE_FULL
           : state == CHARGE_CHARGING ? ESTIMATE_CHARGING
                                      : ESTIMATE_DISCHARGING;
}

static int plugged_in(void)
{
    return NATIVE_CALL(Power_IsExternalPowerConnected)() != 0;
}

/* Apple's level stands in until the voltage could be read. */
static int8_t percent(void)
{
    if (estimate.percent >= 0)
        return estimate.percent;
    uint32_t level =
        *(const volatile uint32_t *)(ADDR_BatteryGauge_State + BatteryGauge_level);
    return level > PowerStatusChild_LevelMax
               ? -1
               : (int8_t)(level * 100 / PowerStatusChild_LevelMax);
}

static void read_voltage(uint8_t mode, int minute)
{
    uint32_t raw = 0;
    int valid = NATIVE_CALL(Battery_ReadAdc)(&raw) == 0;
    uint32_t now = clock();
    /* A clock set back is no sleep. */
    if (now > last_read && now - last_read > SLEPT_LONG_SECONDS)
        estimate_distrust(&estimate);
    estimate_step(&estimate, raw, valid, mode, minute);
    last_read = now;
}

static void tell(void)
{
    int8_t now = percent();
    uint8_t external = (uint8_t)plugged_in();
    if (now == told.percent && estimate.mode == told.mode &&
        external == told.plugged_in)
        return;
    told.percent = now;
    told.mode = estimate.mode;
    told.plugged_in = external;
    rvx_event_feed(RV_EVENT_BATTERY, 0);
}

static void sample(struct rvx_ui_timer *timer);
static struct rvx_ui_timer timer = {.fired = sample};

static void settle(void)
{
    settle_left = SETTLE_SAMPLES;
    rvx_ui_timer_start(&timer, SETTLE_MS);
}

static void sample(struct rvx_ui_timer *self)
{
    uint8_t mode = charger();
    if (mode != estimate.mode || clock() - last_read > SLEPT_SECONDS)
        settle_left = SETTLE_SAMPLES;
    read_voltage(mode, !settle_left);
    if (settle_left)
        settle_left--;
    rvx_ui_timer_start(self, settle_left ? SETTLE_MS : MINUTE_MS);
    tell();
}

/* The charger may have changed: the voltage is read again only then. */
static void check(void)
{
    moved = 0;
    uint8_t mode = charger();
    if (mode != estimate.mode) {
        read_voltage(mode, 0);
        settle();
    }
    tell();
}

/* Apple sends it for the charger and with each reading of its own, on any task. */
static u32 on_notify(void *model, u32 type, u32 property, const void *next)
{
    u32 result = rvx_next(next, (u32)model, type, property, 0, 0, 0);
    if (property == AppProperty_PowerStatus && !moved) {
        moved = 1;
        rvx_post_core(RVX_CORE_POST_BATTERY, check);
    }
    return result;
}

static const struct rvx_hook notify = {RV_CORE_SITE_Model_Notify_entry, (u32)on_notify,
                                       0, RV_HOOK_MODE_FILTER, 0};

int rv_battery_get(struct rv_battery *out)
{
    if (!out || out->size < sizeof *out)
        return RV_BAD_ARGUMENT;
    if (!started) {
        started = 1;
        estimate_init(&estimate);
        read_voltage(charger(), 0);
        told.percent = percent();
        told.mode = estimate.mode;
        told.plugged_in = (uint8_t)plugged_in();
        rvx_ui_timer_init(&timer);
        settle();
        /* Without the hook the timer finds a change of the charger. */
        (void)!rvx_bind_core(&notify);
    } else if (charger() != estimate.mode) {
        check();
    }
    out->percent = percent();
    out->plugged_in = (uint8_t)plugged_in();
    out->charging = estimate.mode == ESTIMATE_CHARGING;
    out->reserved = 0;
    return RV_OK;
}

static int idle(void)
{
    return !started;
}

const struct rvx_library rvx_library __attribute__((used, section(".rvx.overlay"))) = {
    RVX_LIBRARY_MAGIC, rvx_library_exports, NULL, idle, NULL};
