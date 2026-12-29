/* SPDX-License-Identifier: GPL-3.0-only */
/* The alarm a canvas in place of Apple's date or time picker changes: which one it is, and
 * that Apple's screen keeps its hold on it. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
/* The firmware's addresses fit 32 bits, the host's do not. */
#pragma GCC diagnostic ignored "-Wpragmas"
#pragma GCC diagnostic ignored "-Wunknown-warning-option"
#pragma GCC diagnostic ignored "-Wunknown-pragmas"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#pragma GCC diagnostic ignored "-Wint-to-void-pointer-cast"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wvoid-pointer-to-int-cast"
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/resident/patch.h"
#undef PATCH_ARM
#define PATCH_ARM
#include "../../../core/runtime/internal.h"
#include "../../../core/runtime/ui/screens.h"
#undef _Static_assert
#undef NATIVE_CALL
#define NATIVE_CALL(name) host_##name
#define FAKE(type, name, ...) static type host_##name(__VA_ARGS__)
/* The host aligns its pointers. */
#undef AlarmsService_tones
#define AlarmsService_tones 0x100
#undef AlarmsService_held_alarm
#define AlarmsService_held_alarm 0x108

static _Alignas(8) uint8_t bytes[0x200], alarm[3][0x80];
static int selected, holds, releases, scheduled, ready = 1;
static u32 set_time;
struct frame *rvx_top, *rvx_closing;

struct frame *rvx_drawing;

int rvx_ready(void)
{
    return ready;
}

FAKE(void *, AlarmsService_Get, void)
{
    return bytes;
}

FAKE(void *, AlarmsService_GetAlarmAt, void *s, u32 i)
{
    return i < 3 ? alarm[i] : NULL;
}

FAKE(int, AlarmsService_GetSelectedIndex, void *s)
{
    return selected;
}

FAKE(int, AlarmsService_SelectAlarm, void *s, int i)
{
    selected = i;
    return 1;
}

FAKE(void *, AlarmsService_GetSelectedAlarm, void *s)
{
    return alarm[selected];
}

FAKE(int, AlarmsService_HoldSelectedAlarm, void *s, int hold)
{
    holds += hold;
    RV_FIELD(s, AlarmsService_held_alarm, void *) = hold ? alarm[selected] : NULL;
    return 0;
}

FAKE(int, AlarmsService_ReleaseHeldAlarm, void *s)
{
    releases++;
    return 0;
}

FAKE(int, AlarmsService_SetSelectedTime, void *s, const struct DateTime *t)
{
    RV_FIELD(alarm[selected], Alarm_fire_time, u32) = set_time;
    return 0;
}

FAKE(int, AlarmsService_SetSelectedRepeat, void *s, u32 v)
{
    return 0;
}

FAKE(int, AlarmsService_SetSelectedLabel, void *s, u32 v)
{
    return 0;
}

FAKE(int, AlarmsService_SetSelectedTone, void *s, int v)
{
    return 0;
}

FAKE(int, AlarmsService_SetSelectedPlaylist, void *s, int v)
{
    return 0;
}

FAKE(int, AlarmsService_ToggleSelectedAlarm, void *s)
{
    return 0;
}

FAKE(int, AlarmsService_ScheduleNextAlarm, void *s)
{
    scheduled++;
    return 0;
}

FAKE(int, AlarmsService_CreateAlarm, void *s)
{
    return -1;
}

FAKE(void, AlarmsService_DeleteAlarmAt, void *s, int i)
{
}

FAKE(void, DateTime_FromUnixSeconds, u32 seconds, struct DateTime *t)
{
    set_time = seconds;
}

FAKE(void, AlarmTones_GetName, struct NativeString *out, void *t, int i)
{
}

FAKE(const char *, NativeString_GetUtf8, struct NativeString *s)
{
    return "";
}

FAKE(void, NativeString_Destroy, struct NativeString *s)
{
}

FAKE(int, NativeString_Equals, const struct NativeString *a, struct NativeString *b)
{
    return 0;
}

FAKE(int, NativeString_CompareUtf8, const struct NativeString *a, const char *b)
{
    return 1;
}

#include "../../../core/runtime/libraries/alarms/alarms.c"

int main(void)
{
    static int package, controller;
    const rv_extension_handle me = (rv_extension_handle)&package;
    struct frame picker = {.stock_controller = &controller,
                           .stock_screen = RES_Alarms_Set_Alarm_Time_Screen};
    struct frame above = {.parent = &picker};
    struct rv_alarm a;
    int index = 9;
    picker.ctx.self = (void *)&package;
    RV_FIELD(bytes, AlarmsService_alarm_count, u32) = 3;
    RV_FIELD(bytes, AlarmsService_frequency_count, u32) = 7;
    RV_FIELD(bytes, AlarmsService_label_count, u32) = 23;
    for (int i = 0; i < 3; i++)
        RV_FIELD(alarm[i], Alarm_user, uint8_t) = 1;

    selected = -1;
    assert(rv_alarm_chosen(NULL) == RV_BAD_ARGUMENT);
    assert(rv_alarm_chosen(&index) == RV_NOT_FOUND && index == 9);
    selected = 3; /* gone */
    assert(rv_alarm_chosen(&index) == RV_NOT_FOUND);
    selected = 1;
    ready = 0;
    assert(rv_alarm_chosen(&index) == RV_NOT_READY);
    ready = 1;
    assert(rv_alarm_chosen(&index) == RV_OK && index == 1);

    /* No screen edits: held for the change, the selection stays. */
    assert(rv_alarm_get(2, &a) == RV_OK);
    a.time = 100;
    assert(rv_alarm_set(me, 2, &a) == RV_OK && selected == 1);
    assert(holds == 1 && releases == 1 &&
           RV_FIELD(alarm[2], Alarm_fire_time, u32) == 100);

    /* Apple's screen holds alarm 1. */
    host_AlarmsService_HoldSelectedAlarm(bytes, 1);
    holds = releases = scheduled = 0;
    a.time = 200;
    assert(rv_alarm_set(me, 1, &a) == RV_CONFLICT);
    rvx_top = &above; /* a question over the canvas */
    assert(rv_alarm_set(me, 2, &a) == RV_CONFLICT); /* another one */
    assert(rv_alarm_add(me, &a, NULL) == RV_CONFLICT);
    assert(rv_alarm_remove(me, 1) == RV_CONFLICT);
    assert(rv_alarm_set(me, 1, &a) == RV_OK);
    assert(RV_FIELD(alarm[1], Alarm_fire_time, u32) == 200 && scheduled &&
           selected == 1);
    assert(!holds && !releases && held(bytes) == alarm[1]);
    int stranger;
    assert(rv_alarm_set((rv_extension_handle)&stranger, 1, &a) == RV_CONFLICT);
    rvx_top = NULL;
    assert(rv_alarm_set(me, 1, &a) == RV_CONFLICT);
    rvx_closing = &picker;
    assert(rv_alarm_set(me, 1, &a) == RV_OK);
    picker.stock_screen = RES_Clock_Screen;
    assert(rv_alarm_set(me, 1, &a) == RV_CONFLICT);
    puts("alarms ok");
    return 0;
}
