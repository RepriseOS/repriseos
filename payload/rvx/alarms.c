/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's alarms and Sleep Timer for extensions (rv_alarm_*, rv_sleep_timer_*),
 * and their saving. Apple writes the alarms file only from System_SaveAll
 * and only once an alarm was added or removed. The core marks the alarms
 * changed after an edit on Apple's alarm screen or through the SDK, and writes
 * the file before sleep (cfw_rvx_flush). */

#include "screen.h"
#include "patch.h"
#include "../../rvx-sdk/osos-2.0.5.h"
#include "../../rvx-sdk/rv_api.h"
#include "../../rvx-sdk/rv_sites.h"

/* The alarm code is ARM; calls from here need no interworking care. */
#pragma GCC target("arm")
#pragma GCC optimize("no-optimize-sibling-calls")

enum { TONES_COUNT = 0x1c };

static void *service(void)
{
    return NATIVE_CALL(AlarmsService_Get)();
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
                                          (u32)hold_selected, 0, 0, 0};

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

static void *tones(void *s)
{
    return RV_FIELD(s, AlarmsService_tones, void *);
}

int rvx_alarm_tone_count(void)
{
    void *s = service();
    void *t = s ? tones(s) : NULL;
    return t ? (int)RV_FIELD(t, TONES_COUNT, u32) : 0;
}

/* The tone's name into a NativeString the caller destroys; AlarmTones_GetName
 * initialises it. */
static void tone_name(void *s, int index, struct NativeString *out)
{
    NATIVE_CALL(AlarmTones_GetName)(out, tones(s), index);
}

static u32 copy_text(const char *text, char *out, u32 capacity)
{
    u32 n = 0;
    while (text && text[n]) {
        if (n + 1 < capacity)
            out[n] = text[n];
        n++;
    }
    if (capacity)
        out[n + 1 < capacity ? n : capacity - 1] = 0;
    return n;
}

u32 rvx_alarm_tone_name(int index, char *out, u32 capacity)
{
    void *s = service();
    if (!s || index < 0 || index >= rvx_alarm_tone_count())
        return copy_text("", out, capacity);
    uint32_t name[NativeString_bytes / 4];
    tone_name(s, index, (struct NativeString *)name);
    u32 n = copy_text(NATIVE_CALL(NativeString_GetUtf8)((struct NativeString *)name), out,
                      capacity);
    NATIVE_CALL(NativeString_Destroy)((struct NativeString *)name);
    return n;
}

/* The index of the alarm's tone in Apple's list, -1 for none. The list gives
 * Beep, its first tone, in the iPod's language; a new alarm holds the raw
 * "Beep". */
static int tone_of(void *s, void *alarm)
{
    const struct NativeString *have =
        (const struct NativeString *)((const uint8_t *)alarm + Alarm_tone);
    const char *text = NATIVE_CALL(NativeString_GetUtf8)((struct NativeString *)have);
    if (!text || !*text)
        return -1;
    int count = rvx_alarm_tone_count();
    for (int i = 0; i < count; i++) {
        uint32_t name[NativeString_bytes / 4];
        tone_name(s, i, (struct NativeString *)name);
        int same = NATIVE_CALL(NativeString_Equals)(have, (struct NativeString *)name);
        NATIVE_CALL(NativeString_Destroy)((struct NativeString *)name);
        if (same)
            return i;
    }
    return count && !NATIVE_CALL(NativeString_CompareUtf8)(have, "Beep") ? 0 : -1;
}

int rvx_alarm_count(void)
{
    void *s = service();
    return s ? (int)RV_FIELD(s, AlarmsService_alarm_count, u32) : 0;
}

int rvx_alarm_get(int index, struct rv_alarm *out)
{
    void *s = service();
    void *alarm = s && index >= 0 ? NATIVE_CALL(AlarmsService_GetAlarmAt)(s, (u32)index) : NULL;
    if (!alarm || !out)
        return BAD_ARGUMENT;
    out->time = RV_FIELD(alarm, Alarm_fire_time, u32);
    out->on = RV_FIELD(alarm, Alarm_state, u32) != 0;
    out->repeat = (uint8_t)RV_FIELD(alarm, Alarm_repeat, u32);
    out->label = (uint8_t)RV_FIELD(alarm, Alarm_label, u32);
    out->calendar = !RV_FIELD(alarm, Alarm_user, uint8_t);
    out->tone = (int16_t)tone_of(s, alarm);
    out->playlist = (int16_t)RV_FIELD(alarm, Alarm_playlist, int32_t);
    return OK;
}

static int valid(void *s, const struct rv_alarm *in)
{
    return in && in->repeat < RV_FIELD(s, AlarmsService_frequency_count, u32) &&
           in->label < RV_FIELD(s, AlarmsService_label_count, u32) && in->tone >= -1 &&
           in->tone < rvx_alarm_tone_count() && in->playlist >= -1;
}

/* Apple's alarm screen holds the alarm it edits; changes wait until it closes. */
static int busy(void *s)
{
    return RV_FIELD(s, AlarmsService_held_alarm, void *) != NULL;
}

/* Apple's own path: select the alarm, hold it as the edit screen does, set
 * each field, let go, then put the selection back. */
static int apply(void *s, int index, const struct rv_alarm *in)
{
    void *current = NATIVE_CALL(AlarmsService_GetAlarmAt)(s, (u32)index);
    int keep_tone = current && tone_of(s, current) == in->tone;
    int before = NATIVE_CALL(AlarmsService_GetSelectedIndex)(s);
    if (!NATIVE_CALL(AlarmsService_SelectAlarm)(s, index)) {
        NATIVE_CALL(AlarmsService_SelectAlarm)(s, before);
        return CONFLICT; /* a calendar alarm */
    }
    NATIVE_CALL(AlarmsService_HoldSelectedAlarm)(s, 1);
    uint32_t date[(DateTime_bytes + 3) / 4] = {0};
    NATIVE_CALL(DateTime_FromUnixSeconds)(in->time, (struct DateTime *)date);
    NATIVE_CALL(AlarmsService_SetSelectedTime)(s, (const struct DateTime *)date);
    NATIVE_CALL(AlarmsService_SetSelectedRepeat)(s, in->repeat);
    NATIVE_CALL(AlarmsService_SetSelectedLabel)(s, in->label);
    /* Unchanged, the tone keeps its stored name, which may be one the list
     * gives in another language. */
    if (!keep_tone)
        NATIVE_CALL(AlarmsService_SetSelectedTone)(s, in->tone);
    NATIVE_CALL(AlarmsService_SetSelectedPlaylist)(s, in->playlist);
    void *alarm = NATIVE_CALL(AlarmsService_GetSelectedAlarm)(s);
    if (alarm && (RV_FIELD(alarm, Alarm_state, u32) != 0) != (in->on != 0))
        NATIVE_CALL(AlarmsService_ToggleSelectedAlarm)(s);
    NATIVE_CALL(AlarmsService_HoldSelectedAlarm)(s, 0);
    NATIVE_CALL(AlarmsService_ReleaseHeldAlarm)(s);
    /* The playlist setter neither saves nor reschedules. */
    mark_changed(s);
    NATIVE_CALL(AlarmsService_ScheduleNextAlarm)(s);
    NATIVE_CALL(AlarmsService_SelectAlarm)(s, before);
    return OK;
}

int rvx_alarm_set(int index, const struct rv_alarm *in)
{
    void *s = service();
    if (!s || index < 0 || index >= rvx_alarm_count() || !valid(s, in))
        return BAD_ARGUMENT;
    if (busy(s))
        return CONFLICT;
    return apply(s, index, in);
}

int rvx_alarm_add(const struct rv_alarm *in)
{
    void *s = service();
    if (!s || !valid(s, in))
        return -BAD_ARGUMENT;
    if (busy(s))
        return -CONFLICT;
    int before = NATIVE_CALL(AlarmsService_GetSelectedIndex)(s);
    int index = NATIVE_CALL(AlarmsService_CreateAlarm)(s);
    if (index < 0) {
        NATIVE_CALL(AlarmsService_SelectAlarm)(s, before);
        return -NO_MEMORY;
    }
    int result = apply(s, index, in);
    return result == OK ? index : -result;
}

int rvx_alarm_remove(int index)
{
    void *s = service();
    void *alarm = s && index >= 0 ? NATIVE_CALL(AlarmsService_GetAlarmAt)(s, (u32)index) : NULL;
    if (!alarm)
        return BAD_ARGUMENT;
    if (!RV_FIELD(alarm, Alarm_user, uint8_t) || busy(s))
        return CONFLICT;
    NATIVE_CALL(AlarmsService_DeleteAlarmAt)(s, index);
    return OK;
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
    void *s = service();
    if (!s || choice < 0 || choice >= rvx_sleep_timer_count())
        return BAD_ARGUMENT;
    NATIVE_CALL(AlarmsService_SelectSleepTimer)(s, (u32)choice);
    return OK;
}
