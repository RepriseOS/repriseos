/* SPDX-License-Identifier: GPL-3.0-only */
/* The clocks and the stopwatch for extensions: rows of cities, the only clock, the times of
 * a session that runs, and what each state allows. */
#include <assert.h>
#include <string.h>
#pragma GCC diagnostic ignored "-Wpragmas"
#pragma GCC diagnostic ignored "-Wunknown-warning-option"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#pragma GCC diagnostic ignored "-Wint-to-void-pointer-cast"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wvoid-pointer-to-int-cast"
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/runtime/internal.h"
#include "../../../core/runtime/ui/screen.h"
#undef _Static_assert
#undef NATIVE_CALL
#define NATIVE_CALL(name) fake_##name
#define FAKE(type, name, ...) static type fake_##name(__VA_ARGS__)

static int ready = 1;
struct frame *rvx_drawing;
#define rvx_ready() ready

/* The city list: row r has the zone id 1000 + r. */
static uint8_t *city_list;
static uint8_t record[TimeZone_bytes];
static int no_list, built;
#undef ADDR_TimeZone_sorted_records
#define ADDR_TimeZone_sorted_records (&city_list)
FAKE(void, TimeZone_BuildSortedList, void)
{
    if (!no_list)
        city_list = record, built++;
}
FAKE(void, TimeZone_FreeSortedList, void) { city_list = NULL, built--; }
FAKE(const void *, TimeZone_GetSortedRecord, u32 row)
{
    if (!city_list || row >= TimeZone_Count)
        return NULL;
    RV_FIELD(record, TimeZone_zone_id, uint16_t) = (uint16_t)(1000 + row);
    return record;
}

static _Alignas(8) uint8_t world[WorldClockService_editing + 4];
static _Alignas(8) uint8_t zones[8][WorldClock_bytes];
#define COUNT RV_FIELD(world, WorldClockService_clock_count, u32)
#define ZONE(i) RV_FIELD(zones[i], WorldClock_zone_id, u32)
static int selected = -1;
FAKE(void *, WorldClockService_Get, void) { return world; }
FAKE(void *, WorldClockArray_Get, void *list, int i)
{
    assert(list == world + WorldClockService_clocks && i >= 0 && (u32)i < COUNT);
    return zones[i];
}
FAKE(void, WorldClockService_Add, void *s, u32 id) { (void)s; ZONE(COUNT) = id; COUNT++; }
FAKE(int, WorldClockService_GetSelectedIndex, const void *s) { (void)s; return selected; }
FAKE(void, WorldClockService_Select, void *s, int i) { (void)s; selected = i; }
FAKE(void, WorldClockService_SetSelectedZone, void *s, u32 id)
{
    (void)s;
    assert(selected >= 0);
    ZONE(selected) = id;
}
FAKE(void, WorldClockService_Remove, void *s, int i)
{
    (void)s;
    memmove(zones[i], zones[i + 1], (COUNT - (u32)i - 1) * sizeof zones[0]);
    COUNT--;
}

/* The stopwatch, with sessions of the host behind its list. */
struct session {
    _Alignas(8) uint8_t bytes[StopwatchSession_bytes];
    u32 laps[4];
};
/* A pointer of the host covers the field behind it. */
#undef StopwatchService_current_session
#define StopwatchService_current_session (StopwatchService_dirty + 8)
static _Alignas(8) uint8_t watch[StopwatchService_dirty + 16];
static struct session log_[3];
static u32 microseconds;
static int updates, stops, starts, resumes, laps, ends, removed = -1, clears;
#define SESSIONS RV_FIELD(watch, StopwatchService_session_count, u32)
#define RUNNING RV_FIELD(watch, StopwatchService_running, uint8_t)
#define SESSION(i, field) RV_FIELD(log_[i].bytes, StopwatchSession_##field, u32)
FAKE(void *, StopwatchService_Get, void) { return watch; }
FAKE(void *, StopwatchSessions_Get, void *list, int i)
{
    assert(list == watch + StopwatchService_sessions && (u32)i < SESSIONS);
    return log_ + i;
}
FAKE(u32, StopwatchSession_GetLap, void *s, int i) { return ((struct session *)s)->laps[i]; }
FAKE(void, StopwatchSession_Update, void *s)
{
    assert(s == log_ && RUNNING);
    updates++;
}
FAKE(void, StopwatchService_Stop, void *s) { (void)s; assert(updates > stops); stops++, RUNNING = 0; }
FAKE(void, StopwatchService_StartNew, void *s) { (void)s; starts++; }
FAKE(void, StopwatchService_Resume, void *s) { (void)s; resumes++, RUNNING = resumes < 2; }
FAKE(void, StopwatchService_Lap, void *s) { (void)s; laps++; }
FAKE(int, StopwatchService_EndCurrent, void *s, int keep) { (void)s; ends++; return keep; }
FAKE(void, StopwatchService_SelectSession, void *s, int i)
{
    removed = -2 - i;
    RV_FIELD(s, StopwatchService_selected_index, int32_t) = i;
}
FAKE(void, StopwatchService_DeleteSelected, void *s) { (void)s; removed = -2 - removed; }
FAKE(void, StopwatchService_ClearAll, void *s) { (void)s; clears++; }
FAKE(u32, Clock_GetMicroseconds, void) { return microseconds; }
FAKE(int, DateTime_ToUnixSeconds, const void *date, int unused)
{
    (void)unused;
    return *(const uint8_t *)date;
}

#include "../../../core/runtime/libraries/clocks/clocks.c"

static void test_clocks(void)
{
    uint32_t count;
    int32_t zone;
    COUNT = 1, ZONE(0) = 1007;
    assert(rv_clock_count(&count) == RV_OK && count == 1);
    assert(rv_clock_get(0, &zone) == RV_OK && zone == 7 && !built);
    assert(rv_clock_get(1, &zone) == RV_NOT_FOUND);
    assert(rv_clock_remove(NULL, 0) == RV_CONFLICT && COUNT == 1);
    assert(rv_clock_add(NULL, TimeZone_Count - 1) == RV_OK && COUNT == 2 && !built);
    assert(rv_clock_get(1, &zone) == RV_OK && zone == TimeZone_Count - 1);
    assert(rv_clock_add(NULL, TimeZone_Count) == RV_BAD_ARGUMENT);
    assert(rv_clock_add(NULL, -1) == RV_BAD_ARGUMENT && COUNT == 2);
    assert(rv_clock_set(NULL, 1, 3) == RV_OK && ZONE(1) == 1003 && selected == -1);
    assert(rv_clock_set(NULL, 2, 3) == RV_NOT_FOUND);
    assert(rv_clock_remove(NULL, 2) == RV_NOT_FOUND);
    assert(rv_clock_remove(NULL, 0) == RV_OK && COUNT == 1 && ZONE(0) == 1003);
    ZONE(0) = 5; /* a city the list lacks */
    assert(rv_clock_get(0, &zone) == RV_OK && zone == -1);
    /* Apple's Time Zone screen keeps its list. */
    city_list = record;
    assert(rv_clock_get(0, &zone) == RV_OK && city_list == record && !built);
    city_list = NULL;
    no_list = 1;
    assert(rv_clock_get(0, &zone) == RV_NO_MEMORY);
    assert(rv_clock_add(NULL, 1) == RV_NO_MEMORY && COUNT == 1);
    no_list = 0;
}

static void test_session(void)
{
    struct rv_stopwatch_session s = {.size = sizeof s};
    enum rv_stopwatch_state state;
    uint32_t value;
    assert(rv_stopwatch_state(&state) == RV_OK && state == RV_STOPWATCH_STATE_NONE);
    assert(rv_stopwatch_session_get(0, &s) == RV_NOT_FOUND);
    assert(rv_stopwatch_lap(NULL) == RV_CONFLICT && !laps);
    assert(rv_stopwatch_pause(NULL) == RV_OK && !stops);
    assert(rv_stopwatch_end(NULL) == RV_OK && !ends);
    assert(rv_stopwatch_start(NULL) == RV_OK && starts == 1 && !resumes);

    /* A running session, 50.9 ms after its last tick, over the end of the counter. */
    SESSIONS = 2, RUNNING = 1;
    RV_FIELD(watch, StopwatchService_current_session, void *) = log_;
    log_[0].bytes[StopwatchSession_start_time] = 77;
    SESSION(0, last_us) = 0xfffffff0u;
    microseconds = 50900 - 16;
    SESSION(0, total) = 1000, SESSION(0, lap) = 400;
    SESSION(0, lap_count) = 3;
    memcpy(log_[0].laps, (u32[]){300, 100, 201}, 12);
    assert(rv_stopwatch_session_get(0, &s) == RV_OK);
    assert(s.start == 77 && s.total == 1050 && s.lap == 450 && s.lap_count == 3);
    assert(s.shortest == 100 && s.longest == 300 && s.average == 200);
    assert(s.state == RV_STOPWATCH_STATE_RUNNING && !updates);
    assert(SESSION(0, total) == 1000 && SESSION(0, last_us) == 0xfffffff0u);
    assert(rv_stopwatch_lap_get(0, 1, &value) == RV_OK && value == 100);
    assert(rv_stopwatch_lap_get(0, 3, &value) == RV_NOT_FOUND);
    assert(rv_stopwatch_lap_get(2, 0, &value) == RV_NOT_FOUND);
    assert(rv_stopwatch_start(NULL) == RV_OK && starts == 1 && !resumes);
    assert(rv_stopwatch_lap(NULL) == RV_OK && laps == 1);

    SESSION(0, total) = 24 * 60 * 60 * 1000;
    assert(rv_stopwatch_session_get(0, &s) == RV_OK && s.total == 24 * 60 * 60 * 1000);

    /* Paused: the time stands. */
    assert(rv_stopwatch_pause(NULL) == RV_OK && stops == 1 && updates == 1);
    SESSION(0, total) = 1050;
    assert(rv_stopwatch_session_get(0, &s) == RV_OK && s.total == 1050);
    assert(s.state == RV_STOPWATCH_STATE_PAUSED);
    assert(rv_stopwatch_lap(NULL) == RV_CONFLICT);
    assert(rv_stopwatch_start(NULL) == RV_OK && resumes == 1 && starts == 1);
    RUNNING = 0; /* it reached 24 hours */
    assert(rv_stopwatch_start(NULL) == RV_CONFLICT && resumes == 2);
    assert(rv_stopwatch_end(NULL) == RV_OK && ends == 1);

    /* One that ended, without laps. */
    SESSION(1, lap) = 9;
    assert(rv_stopwatch_session_get(1, &s) == RV_OK);
    assert(!s.lap && !s.lap_count && !s.shortest && !s.longest && !s.average);
    assert(s.state == RV_STOPWATCH_STATE_NONE);
    s.size = 0;
    assert(rv_stopwatch_session_get(1, &s) == RV_BAD_ARGUMENT);
    assert(rv_stopwatch_session_remove(NULL, 2) == RV_NOT_FOUND && removed == -1);
    assert(rv_stopwatch_session_remove(NULL, 1) == RV_OK && removed == 1);
    uint32_t chosen = 77;
    *chosen_index(watch) = -1;
    assert(rv_stopwatch_chosen(NULL) == RV_BAD_ARGUMENT);
    assert(rv_stopwatch_chosen(&chosen) == RV_NOT_FOUND && chosen == 77);
    *chosen_index(watch) =
        (int32_t)sessions(stopwatch());
    assert(rv_stopwatch_chosen(&chosen) == RV_NOT_FOUND);
    *chosen_index(watch) = 0;
    assert(rv_stopwatch_chosen(&chosen) == RV_OK && chosen == 0);
    /* It stays with its session. */
    assert(rv_stopwatch_session_remove(NULL, 1) == RV_OK && *chosen_index(watch) == 0);
    *chosen_index(watch) = 1;
    assert(rv_stopwatch_session_remove(NULL, 0) == RV_OK && *chosen_index(watch) == 0);
    RV_FIELD(watch, StopwatchService_current_session, void *) = NULL;
    assert(rv_stopwatch_start(NULL) == RV_OK && *chosen_index(watch) == 1);
    assert(rv_stopwatch_clear(NULL) == RV_OK && clears == 1);
    assert(rv_stopwatch_chosen(&chosen) == RV_NOT_FOUND);
}

int main(void)
{
    uint32_t count;
    int32_t zone;
    test_clocks();
    test_session();
    struct frame drawn = {0};
    rvx_drawing = &drawn; /* a draw only reads */
    assert(rv_clock_count(&count) == RV_OK && rv_stopwatch_session_count(&count) == RV_OK);
    assert(rv_clock_add(NULL, 1) == RV_BAD_CONTEXT);
    assert(rv_stopwatch_start(NULL) == RV_BAD_CONTEXT);
    rvx_drawing = NULL;
    ready = 0;
    assert(rv_clock_get(0, &zone) == RV_NOT_READY);
    assert(rv_stopwatch_clear(NULL) == RV_NOT_READY && clears == 1);
    return 0;
}
