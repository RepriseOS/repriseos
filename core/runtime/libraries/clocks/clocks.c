/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's world clocks and stopwatch for extensions (rv_clock_*, rv_stopwatch_*). */

#include "osos-2.0.5.h"
#include "runtime/internal.h"
#include "runtime/ui/screen.h"
#include "rv_clocks.h"

/* Every change tests this first. */
static int can_change(void)
{
    return rvx_drawing ? RV_BAD_CONTEXT : rvx_ready() ? RV_OK : RV_NOT_READY;
}

/* The city list. Apple keeps it while its Time Zone screen is open. */

static int zones_open(void)
{
    uint8_t **records = (uint8_t **)ADDR_TimeZone_sorted_records;
    if (*records)
        return 0;
    NATIVE_CALL(TimeZone_BuildSortedList)();
    return *records != NULL;
}

static void zones_close(int built)
{
    if (built)
        NATIVE_CALL(TimeZone_FreeSortedList)();
}

static int32_t zone_at(int32_t row)
{
    const uint8_t *record = NATIVE_CALL(TimeZone_GetSortedRecord)((u32)row);
    return record ? RV_FIELD(record, TimeZone_zone_id, uint16_t) : -1;
}

static int zone_id(int32_t row, u32 *id)
{
    if (row < 0 || row >= TimeZone_Count)
        return RV_BAD_ARGUMENT;
    int built = zones_open();
    int32_t zone = zone_at(row);
    zones_close(built);
    *id = (u32)zone;
    return zone < 0 ? RV_NO_MEMORY : RV_OK;
}

/* World clocks. */

static u32 clocks(const void *service)
{
    return RV_FIELD(service, WorldClockService_clock_count, u32);
}

int rv_clock_count(uint32_t *count)
{
    if (!count)
        return RV_BAD_ARGUMENT;
    if (!rvx_ready())
        return RV_NOT_READY;
    *count = clocks(NATIVE_CALL(WorldClockService_Get)());
    return RV_OK;
}

int rv_clock_get(uint32_t index, int32_t *zone)
{
    if (!zone)
        return RV_BAD_ARGUMENT;
    if (!rvx_ready())
        return RV_NOT_READY;
    uint8_t *service = NATIVE_CALL(WorldClockService_Get)();
    if (index >= clocks(service))
        return RV_NOT_FOUND;
    const void *clock = NATIVE_CALL(WorldClockArray_Get)(
        service + WorldClockService_clocks, (int)index);
    int32_t id = (int32_t)RV_FIELD(clock, WorldClock_zone_id, u32);
    int built = zones_open();
    int result = zone_at(0) < 0 ? RV_NO_MEMORY : RV_OK;
    int32_t row = 0;
    while (row < TimeZone_Count && zone_at(row) != id)
        row++;
    zones_close(built);
    if (result == RV_OK)
        *zone = row < TimeZone_Count ? row : -1;
    return result;
}

int rv_clock_add(rv_extension_handle self, int32_t zone)
{
    (void)self;
    u32 id;
    int result = can_change();
    if (result == RV_OK)
        result = zone_id(zone, &id);
    if (result == RV_OK)
        NATIVE_CALL(WorldClockService_Add)(NATIVE_CALL(WorldClockService_Get)(), id);
    return result;
}

int rv_clock_set(rv_extension_handle self, uint32_t index, int32_t zone)
{
    (void)self;
    u32 id;
    int result = can_change();
    if (result == RV_OK)
        result = zone_id(zone, &id);
    if (result != RV_OK)
        return result;
    void *service = NATIVE_CALL(WorldClockService_Get)();
    if (index >= clocks(service))
        return RV_NOT_FOUND;
    int before = NATIVE_CALL(WorldClockService_GetSelectedIndex)(service);
    NATIVE_CALL(WorldClockService_Select)(service, (int)index);
    NATIVE_CALL(WorldClockService_SetSelectedZone)(service, id);
    NATIVE_CALL(WorldClockService_Select)(service, before);
    return RV_OK;
}

int rv_clock_remove(rv_extension_handle self, uint32_t index)
{
    (void)self;
    int result = can_change();
    if (result != RV_OK)
        return result;
    void *service = NATIVE_CALL(WorldClockService_Get)();
    if (index >= clocks(service))
        return RV_NOT_FOUND;
    if (clocks(service) < 2)
        return RV_CONFLICT;
    NATIVE_CALL(WorldClockService_Remove)(service, (int)index);
    return RV_OK;
}

/* The stopwatch. */

enum { DAY_MS = 24 * 60 * 60 * 1000 };

static void *stopwatch(void)
{
    return NATIVE_CALL(StopwatchService_Get)();
}

static void *current(const void *service)
{
    return RV_FIELD(service, StopwatchService_current_session, void *);
}

static int running(const void *service)
{
    return current(service) && RV_FIELD(service, StopwatchService_running, uint8_t);
}

static uint8_t state_of(const void *service)
{
    return !current(service)  ? RV_STOPWATCH_STATE_NONE
           : running(service) ? RV_STOPWATCH_STATE_RUNNING
                              : RV_STOPWATCH_STATE_PAUSED;
}

static u32 sessions(const void *service)
{
    return RV_FIELD(service, StopwatchService_session_count, u32);
}

static void *session_at(void *service, u32 index)
{
    return index < sessions(service)
               ? NATIVE_CALL(StopwatchSessions_Get)(
                     (uint8_t *)service + StopwatchService_sessions, (int)index)
               : NULL;
}

static u32 day_at_most(u32 milliseconds)
{
    return milliseconds < DAY_MS ? milliseconds : DAY_MS;
}

int rv_stopwatch_state(enum rv_stopwatch_state *state)
{
    if (!state)
        return RV_BAD_ARGUMENT;
    if (!rvx_ready())
        return RV_NOT_READY;
    *state = state_of(stopwatch());
    return RV_OK;
}

/* Apple's index of the session on show counts from the newest one. */
static int32_t *chosen_index(void *service)
{
    return &RV_FIELD(service, StopwatchService_selected_index, int32_t);
}

int rv_stopwatch_start(rv_extension_handle self)
{
    (void)self;
    int result = can_change();
    if (result != RV_OK)
        return result;
    void *service = stopwatch();
    if (!current(service)) {
        NATIVE_CALL(StopwatchService_StartNew)(service);
        if (*chosen_index(service) >= 0)
            ++*chosen_index(service);
    } else if (!running(service)) {
        NATIVE_CALL(StopwatchService_Resume)(service);
        if (!running(service))
            return RV_CONFLICT; /* it is at 24 hours */
    }
    return RV_OK;
}

int rv_stopwatch_pause(rv_extension_handle self)
{
    (void)self;
    int result = can_change();
    if (result != RV_OK)
        return result;
    void *service = stopwatch();
    if (running(service)) {
        /* Stop leaves out the time since the last tick. */
        NATIVE_CALL(StopwatchSession_Update)(current(service));
        NATIVE_CALL(StopwatchService_Stop)(service);
    }
    return RV_OK;
}

int rv_stopwatch_lap(rv_extension_handle self)
{
    (void)self;
    int result = can_change();
    if (result != RV_OK)
        return result;
    void *service = stopwatch();
    if (!running(service))
        return RV_CONFLICT;
    NATIVE_CALL(StopwatchService_Lap)(service);
    return RV_OK;
}

int rv_stopwatch_end(rv_extension_handle self)
{
    (void)self;
    int result = can_change();
    if (result == RV_OK && current(stopwatch()))
        NATIVE_CALL(StopwatchService_EndCurrent)(stopwatch(), 1);
    return result;
}

int rv_stopwatch_session_count(uint32_t *count)
{
    if (!count)
        return RV_BAD_ARGUMENT;
    if (!rvx_ready())
        return RV_NOT_READY;
    *count = sessions(stopwatch());
    return RV_OK;
}

int rv_stopwatch_session_get(uint32_t index, struct rv_stopwatch_session *out)
{
    if (!out || out->size != sizeof *out)
        return RV_BAD_ARGUMENT;
    if (!rvx_ready())
        return RV_NOT_READY;
    void *service = stopwatch(), *session = session_at(service, index);
    if (!session)
        return RV_NOT_FOUND;
    int open = session == current(service);
    /* StopwatchSession_Update drops the part of a millisecond at each call. */
    u32 since = open && running(service)
                    ? (NATIVE_CALL(Clock_GetMicroseconds)() -
                       RV_FIELD(session, StopwatchSession_last_us, u32)) /
                          1000
                    : 0;
    u32 laps = RV_FIELD(session, StopwatchSession_lap_count, u32);
    u32 shortest = laps ? DAY_MS : 0, longest = 0;
    uint64_t sum = 0;
    for (u32 i = 0; i < laps; i++) {
        u32 lap = NATIVE_CALL(StopwatchSession_GetLap)(session, (int)i);
        shortest = lap < shortest ? lap : shortest;
        longest = lap > longest ? lap : longest;
        sum += lap;
    }
    *out = (struct rv_stopwatch_session){
        .size = sizeof *out,
        .start = (u32)NATIVE_CALL(DateTime_ToUnixSeconds)(
            (const uint8_t *)session + StopwatchSession_start_time, 0),
        .total = day_at_most(RV_FIELD(session, StopwatchSession_total, u32) + since),
        .lap = open ? day_at_most(RV_FIELD(session, StopwatchSession_lap, u32) + since)
                    : 0,
        .lap_count = laps,
        .shortest = shortest,
        .longest = longest,
        .average = laps ? (u32)(sum / laps) : 0,
        .state = open ? state_of(service) : RV_STOPWATCH_STATE_NONE,
    };
    return RV_OK;
}

int rv_stopwatch_chosen(uint32_t *index)
{
    if (!index)
        return RV_BAD_ARGUMENT;
    if (!rvx_ready())
        return RV_NOT_READY;
    void *service = stopwatch();
    int32_t chosen = *chosen_index(service);
    if (chosen < 0 || (u32)chosen >= sessions(service))
        return RV_NOT_FOUND;
    *index = (u32)chosen;
    return RV_OK;
}

int rv_stopwatch_lap_get(uint32_t index, uint32_t lap, uint32_t *milliseconds)
{
    if (!milliseconds)
        return RV_BAD_ARGUMENT;
    if (!rvx_ready())
        return RV_NOT_READY;
    void *session = session_at(stopwatch(), index);
    if (!session || lap >= RV_FIELD(session, StopwatchSession_lap_count, u32))
        return RV_NOT_FOUND;
    *milliseconds = NATIVE_CALL(StopwatchSession_GetLap)(session, (int)lap);
    return RV_OK;
}

int rv_stopwatch_session_remove(rv_extension_handle self, uint32_t index)
{
    (void)self;
    int result = can_change();
    if (result != RV_OK)
        return result;
    void *service = stopwatch();
    if (index >= sessions(service))
        return RV_NOT_FOUND;
    int32_t before = *chosen_index(service);
    NATIVE_CALL(StopwatchService_SelectSession)(service, (int)index);
    NATIVE_CALL(StopwatchService_DeleteSelected)(service);
    if (before != (int32_t)index)
        *chosen_index(service) = before - (before > (int32_t)index);
    return RV_OK;
}

int rv_stopwatch_clear(rv_extension_handle self)
{
    (void)self;
    int result = can_change();
    if (result != RV_OK)
        return result;
    void *service = stopwatch();
    NATIVE_CALL(StopwatchService_ClearAll)(service);
    *chosen_index(service) = -1;
    return RV_OK;
}
