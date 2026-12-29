/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's alarms for extensions (rv_alarm_*). An edit marks the alarms
 * changed, and the core writes the file before sleep (services/alarms.c). */

#include "runtime/ui/screens.h"
#include "resident/patch.h"
#include "osos-2.0.5.h"
#include "rv_api.h"

/* The alarm code is ARM; calls from here need no interworking care. */
#ifdef __arm__ /* the host tests build it too */
#pragma GCC target("arm")
#pragma GCC optimize("no-optimize-sibling-calls")
#endif

static void *service(void)
{
    return rvx_ready() ? NATIVE_CALL(AlarmsService_Get)() : NULL;
}

static void mark_changed(void *s)
{
    RV_FIELD(s, AlarmsService_dirty, uint8_t) = 1;
}

static void *tones(void *s)
{
    return RV_FIELD(s, AlarmsService_tones, void *);
}

static int rvx_alarm_tone_count(void)
{
    void *s = service();
    void *t = s ? tones(s) : NULL;
    return t ? (int)RV_FIELD(t, AlarmTones_count, u32) : 0;
}

/* The tone's name into a NativeString the caller destroys; AlarmTones_GetName
 * initialises it. */
static void tone_name(void *s, int index, struct NativeString *out)
{
    NATIVE_CALL(AlarmTones_GetName)(out, tones(s), index);
}

static u32 rvx_alarm_tone_name(int index, char *out, u32 capacity)
{
    void *s = service();
    if (!s || index < 0 || index >= rvx_alarm_tone_count())
        return rvx_copy_text(out, capacity, "");
    uint32_t name[NativeString_bytes / 4];
    tone_name(s, index, (struct NativeString *)name);
    u32 n = rvx_copy_text(
        out, capacity, NATIVE_CALL(NativeString_GetUtf8)((struct NativeString *)name));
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

static int rvx_alarm_count(void)
{
    void *s = service();
    return s ? (int)RV_FIELD(s, AlarmsService_alarm_count, u32) : 0;
}

static int rvx_alarm_get(int index, struct rv_alarm *out)
{
    if (!rvx_ready())
        return RV_NOT_READY;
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
static void *held(void *s)
{
    return RV_FIELD(s, AlarmsService_held_alarm, void *);
}

/* Whether a canvas of `self` stands in for the date or time picker Apple's alarm screen
 * opened. It can set the time as it closes or from a question above it. */
static int picks(const void *self)
{
    struct frame *const lists[] = {rvx_top, rvx_closing};
    for (unsigned i = 0; i < 2; i++)
        for (const struct frame *f = lists[i]; f; f = f->parent)
            if (f->ctx.self == self && f->stock_controller &&
                (f->stock_screen == RES_Alarms_Set_Alarm_Date_Screen ||
                 f->stock_screen == RES_Alarms_Set_Alarm_Time_Screen))
                return 1;
    return 0;
}

/* Apple's own path: select the alarm, hold it as the edit screen does, set
 * each field, let go, then put the selection back. An alarm Apple's screen holds is
 * selected already, and that screen lets go of it. */
static int apply(void *s, int index, const struct rv_alarm *in)
{
    void *current = NATIVE_CALL(AlarmsService_GetAlarmAt)(s, (u32)index);
    int keep_tone = current && tone_of(s, current) == in->tone;
    int before = NATIVE_CALL(AlarmsService_GetSelectedIndex)(s);
    if (!NATIVE_CALL(AlarmsService_SelectAlarm)(s, index)) {
        NATIVE_CALL(AlarmsService_SelectAlarm)(s, before);
        return RV_READ_ONLY; /* a calendar alarm */
    }
    int edited = held(s) != NULL;
    if (!edited)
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
    if (!edited) {
        NATIVE_CALL(AlarmsService_HoldSelectedAlarm)(s, 0);
        NATIVE_CALL(AlarmsService_ReleaseHeldAlarm)(s);
    }
    /* The playlist setter neither saves nor reschedules. */
    mark_changed(s);
    NATIVE_CALL(AlarmsService_ScheduleNextAlarm)(s);
    NATIVE_CALL(AlarmsService_SelectAlarm)(s, before);
    return OK;
}

static int rvx_alarm_set(const void *self, int index, const struct rv_alarm *in)
{
    if (!rvx_ready())
        return RV_NOT_READY;
    void *s = service();
    if (!s || index < 0 || index >= rvx_alarm_count() || !valid(s, in))
        return BAD_ARGUMENT;
    void *alarm = NATIVE_CALL(AlarmsService_GetAlarmAt)(s, (u32)index);
    if (alarm && !RV_FIELD(alarm, Alarm_user, uint8_t))
        return RV_READ_ONLY;
    if (held(s) && !(held(s) == alarm && picks(self)))
        return CONFLICT;
    return apply(s, index, in);
}

static int rvx_alarm_add(const struct rv_alarm *in, int *out)
{
    if (!rvx_ready())
        return RV_NOT_READY;
    void *s = service();
    if (!s || !valid(s, in))
        return BAD_ARGUMENT;
    if (held(s))
        return CONFLICT;
    int before = NATIVE_CALL(AlarmsService_GetSelectedIndex)(s);
    int index = NATIVE_CALL(AlarmsService_CreateAlarm)(s);
    if (index < 0) {
        NATIVE_CALL(AlarmsService_SelectAlarm)(s, before);
        return NO_MEMORY;
    }
    int result = apply(s, index, in);
    if (result == OK && out)
        *out = index;
    return result;
}

static int rvx_alarm_remove(int index)
{
    if (!rvx_ready())
        return RV_NOT_READY;
    void *s = service();
    void *alarm = s && index >= 0 ? NATIVE_CALL(AlarmsService_GetAlarmAt)(s, (u32)index) : NULL;
    if (!alarm)
        return BAD_ARGUMENT;
    if (!RV_FIELD(alarm, Alarm_user, uint8_t))
        return RV_READ_ONLY;
    if (held(s))
        return CONFLICT;
    NATIVE_CALL(AlarmsService_DeleteAlarmAt)(s, index);
    return OK;
}

/* The core's exports (rvx-sdk/core.toml). */

int rv_alarm_chosen(int *index)
{
    if (!index)
        return RV_BAD_ARGUMENT;
    if (!rvx_ready())
        return RV_NOT_READY;
    void *s = service();
    int chosen = s ? NATIVE_CALL(AlarmsService_GetSelectedIndex)(s) : -1;
    if (chosen < 0 || chosen >= rvx_alarm_count())
        return RV_NOT_FOUND;
    *index = chosen;
    return RV_OK;
}

int rv_alarm_count(void)
{
    return rvx_alarm_count();
}

int rv_alarm_get(int index, struct rv_alarm *alarm)
{
    return rvx_alarm_get(index, alarm);
}

int rv_alarm_set(rv_extension_handle self, int index, const struct rv_alarm *alarm)
{
    return rvx_alarm_set(self, index, alarm);
}

int rv_alarm_add(rv_extension_handle self, const struct rv_alarm *alarm, int *index)
{
    (void)self;
    return rvx_alarm_add(alarm, index);
}

int rv_alarm_remove(rv_extension_handle self, int index)
{
    (void)self;
    return rvx_alarm_remove(index);
}

int rv_alarm_tone_count(void)
{
    return rvx_alarm_tone_count();
}

uint32_t rv_alarm_tone_name(int index, char *out, uint32_t capacity)
{
    return rvx_alarm_tone_name(index, out, capacity);
}
