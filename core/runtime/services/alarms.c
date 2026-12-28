/* SPDX-License-Identifier: GPL-3.0-only */

/* The saving of Apple's alarms, and Sleep Timer for extensions
 * (rv_sleep_timer_*). Apple writes the alarms file only from System_SaveAll
 * and only once an alarm was added or removed. The core marks the alarms
 * changed after an edit on Apple's alarm screen, and writes the file before
 * sleep (cfw_rvx_flush). The alarms for extensions are the core library
 * alarms (libraries/alarms). */

#include "runtime/ui/screen.h"
#include "resident/patch.h"
#include "osos-2.0.5.h"
#include "rv_api.h"
#include "rv_sites.h"

/* The alarm code is ARM; calls from here need no interworking care. */
#pragma GCC target("arm")
#pragma GCC optimize("no-optimize-sibling-calls")

static void *service(void)
{
    return rvx_ready() ? NATIVE_CALL(AlarmsService_Get)() : NULL;
}

static void mark_changed(void *s)
{
    RV_FIELD(s, AlarmsService_dirty, uint8_t) = 1;
}

/* The alarm Apple's edit screen holds and its record when the screen opened. */
static const void *held;
static uint8_t snapshot[Alarm_bytes];

static void take_snapshot(const void *alarm)
{
    held = alarm;
    for (unsigned i = 0; alarm && i < Alarm_bytes; i++)
        snapshot[i] = ((const uint8_t *)alarm)[i];
}

static int edited(const void *alarm)
{
    if (!alarm || alarm != held)
        return 0;
    for (unsigned i = 0; i < Alarm_bytes; i++)
        if (snapshot[i] != ((const uint8_t *)alarm)[i])
            return 1;
    return 0;
}

/* AlarmsService_HoldSelectedAlarm_slot: (service, hold). Apple's alarm screen
 * holds the alarm while it is open; an alarm that differs when it lets go was
 * edited. */
static u32 hold_selected(void *s, int hold, const void *next)
{
    void *alarm = NATIVE_CALL(AlarmsService_GetSelectedAlarm)(s);
    if (hold)
        take_snapshot(alarm);
    u32 result = rvx_next(next, (u32)s, (u32)hold, 0, 0, 0, 0);
    if (!hold) {
        if (edited(alarm))
            mark_changed(s);
        held = NULL;
    }
    return result;
}

static const struct rvx_hook hold_hook = {RV_SITE_AlarmsService_HoldSelectedAlarm_slot,
                                          (u32)hold_selected, 0, RV_HOOK_MODE_FILTER,
                                          0};

void rvx_alarms_bind(void)
{
    rvx_bind_core(&hold_hook);
}

/* Before sleep and on rv_setting_flush: an open alarm screen counts its edits
 * so far, then the file is written when the alarms changed. */
void rvx_alarms_flush(void)
{
    void *s = service();
    if (!s)
        return;
    if (held && edited(NATIVE_CALL(AlarmsService_GetSelectedAlarm)(s))) {
        mark_changed(s);
        take_snapshot(held);
    }
    if (RV_FIELD(s, AlarmsService_dirty, uint8_t))
        NATIVE_CALL(AlarmsService_SyncFile)(s, 1);
}

/* Sleep Timer: Apple's choices, the one set and the minutes left. */
int rvx_sleep_timer_count(void)
{
    void *s = service();
    return s ? (int)RV_FIELD(s, AlarmsService_sleep_timer_choice_count, u32) : 0;
}

int rvx_sleep_timer_minutes(int choice)
{
    void *s = service();
    if (!s || choice < 0 || choice >= rvx_sleep_timer_count())
        return -1;
    const uint8_t *choices = RV_FIELD(s, AlarmsService_sleep_timer_choices, const uint8_t *);
    return (int)RV_FIELD(choices + (u32)choice * SleepTimerChoice_bytes, SleepTimerChoice_minutes,
                         u32);
}

int rvx_sleep_timer_get(int *choice, u32 *minutes_left)
{
    if (!rvx_ready())
        return CONFLICT;
    void *s = service();
    void *app = *(void **)ADDR_App;
    if (!s || !app)
        return BAD_ARGUMENT;
    u32 c = RV_FIELD(s, AlarmsService_sleep_timer_choice, u32);
    if (choice)
        *choice = (int)c;
    if (minutes_left)
        *minutes_left = c ? RV_FIELD(app, App_sleep_timer_remaining, u32) : 0;
    return OK;
}

int rvx_sleep_timer_set(int choice)
{
    if (!rvx_ready())
        return CONFLICT;
    void *s = service();
    if (!s || choice < 0 || choice >= rvx_sleep_timer_count())
        return BAD_ARGUMENT;
    NATIVE_CALL(AlarmsService_SelectSleepTimer)(s, (u32)choice);
    return OK;
}
