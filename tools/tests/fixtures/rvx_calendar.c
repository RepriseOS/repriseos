/* SPDX-License-Identifier: GPL-3.0-only */
/* Apple's calendars for extensions: which occurrences a range holds and in what order, the
 * To Do's, the texts, and what the calls answer around a load. The repeats run against a
 * model of Apple's functions, with its answers for a deleted first date and for the days
 * inside a long first occurrence. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
/* The firmware's addresses fit 32 bits, the host's do not. */
#pragma GCC diagnostic ignored "-Waddress-of-packed-member"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wunknown-pragmas"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#include "../../../core/runtime/internal.h"
#include "rv_calendar.h"
#undef _Static_assert
#undef NATIVE_CALL
#define NATIVE_CALL(name) fake_##name
#define FAKE(type, name, ...) static type fake_##name(__VA_ARGS__)

/* A record of the host has room for its pointers: every field lies at twice its offset. */
#undef RV_FIELD
#define RV_FIELD(base, offset, type)                                                   \
    (((struct __attribute__((packed)) { __typeof__(type) at; } *)((uint8_t *)(base) +  \
                                                                  2 * (offset)))       \
         ->at)
#undef CalendarEvent_bytes
#define CalendarEvent_bytes 0xf0
#undef RV_METHOD
#define RV_METHOD(object, offset, type) ((type)attendee_at)
#define osos_import_alloc host_alloc
#define osos_import_free host_free

enum {
    MIDNIGHT = 86400,
    HOUR = 3600,
    MONDAY = 740202, /* a day number, 7 divides those of the Sundays */
};

_Static_assert(MONDAY % 7 == 1, "Monday");

struct rule {
    u32 every, until; /* days between two dates, the last day or 0 */
};

struct dates_list {
    u32 days[4];
};

struct host_event {
    _Alignas(8) uint8_t bytes[CalendarEvent_bytes];
};

struct host_calendar {
    _Alignas(8) uint8_t bytes[2 * Calendar_bytes];
    struct host_event *events[80], *todos[8];
};

struct host_store {
    struct host_calendar *calendars[3];
    int count;
};

static _Alignas(8) uint8_t service[2 * (CalendarService_loaded_count + 4)];
static uint8_t service_before[sizeof service];
static struct host_store first_store, second_store;
static struct host_calendar work, home, other;
static int started = 1, exists = 1, alloc_fails, allocations;
static int32_t local_offset; /* 0 until CalendarZone_RefreshLocalOffset runs */
static u32 days_built, tests;
static uint8_t *guests[4];

int rvx_ready(void)
{
    return started;
}

static void *host_alloc(u32 bytes)
{
    if (alloc_fails)
        return NULL;
    allocations++;
    return calloc(1, bytes);
}

static void host_free(void *memory)
{
    allocations--;
    free(memory);
}

FAKE(void *, CalendarService_Get, void)
{
    return exists ? service : NULL;
}

FAKE(int, CalendarStore_GetCount, void *store)
{
    return ((struct host_store *)store)->count;
}

FAKE(void *, CalendarStore_GetCalendar, void *store, int index)
{
    struct host_store *s = store;
    assert(index >= 0 && index < s->count);
    return s->calendars[index];
}

FAKE(void *, CalendarEventArray_Get, void *array, int index)
{
    struct host_calendar *c = (void *)((uint8_t *)array - Calendar_events);
    assert((u32)index < RV_FIELD(c, Calendar_event_count, u32));
    return c->events[index];
}

FAKE(void *, CalendarToDoArray_Get, void *array, int index)
{
    struct host_calendar *c = (void *)((uint8_t *)array - Calendar_todos);
    assert((u32)index < RV_FIELD(c, Calendar_todo_count, u32));
    return c->todos[index];
}

FAKE(void, CalendarZone_RefreshLocalOffset, void)
{
    local_offset = 2 * HOUR;
}

FAKE(int, String_CompareUtf8IgnoreCase, const char *left, const char *right)
{
    return strcasecmp(left ? left : "", right ? right : "");
}

FAKE(int, CalendarEvent_Repeats, const void *event)
{
    return RV_FIELD(event, CalendarEvent_repeat_rule, void *) ||
           RV_FIELD(event, CalendarEvent_exception_rule, void *) ||
           RV_FIELD(event, CalendarEvent_extra_dates, void *) ||
           RV_FIELD(event, CalendarEvent_excluded_dates, void *);
}

static void move(u32 *point, int32_t seconds)
{
    int64_t all = (int64_t)point[0] * MIDNIGHT + point[1] + seconds;
    point[0] = (u32)(all / MIDNIGHT);
    point[1] = (u32)(all % MIDNIGHT);
}

/* The time zone of a host event points at its seconds from UTC. */
FAKE(void, CalendarEvent_ToEventZone, void *event, const u32 range[4], u32 out[4])
{
    const int32_t *zone = RV_FIELD(event, CalendarEvent_time_zone, int32_t *);
    memmove(out, range, 16);
    if (!zone)
        return;
    move(out, *zone - local_offset);
    move(out + 2, *zone - local_offset);
}

FAKE(void, CalendarEvent_ToLocal, void *event, u32 range[4])
{
    const int32_t *zone = RV_FIELD(event, CalendarEvent_time_zone, int32_t *);
    if (!zone)
        return;
    move(range, local_offset - *zone);
    move(range + 2, local_offset - *zone);
}

static uint64_t point(const u32 *p)
{
    return (uint64_t)p[0] * MIDNIGHT + p[1];
}

FAKE(int, CalendarRange_Overlaps, const u32 a[4], const u32 b[4])
{
    return point(a) < point(b) ? point(a + 2) > point(b) : point(a) < point(b + 2);
}

FAKE(void *, CalendarDay_Construct, void *memory, const u32 *day, u32 week_start)
{
    assert(week_start == 1);
    days_built++;
    memset(memory, 0, CalendarDay_bytes);
    memcpy(memory, day, 4);
    return memory;
}

static int listed(const struct dates_list *list, u32 day)
{
    for (int i = 0; list && i < 4; i++)
        if (list->days[i] == day)
            return 1;
    return 0;
}

static int matches(const struct rule *r, u32 first, u32 day)
{
    return r && (day - first) % r->every == 0 && (!r->until || day <= r->until);
}

FAKE(int, CalendarEvent_OccursOn, void *event, const void *first_day,
     const void *day_object, u32 out[4])
{
    u32 first, day, start = RV_FIELD(event, CalendarEvent_start_day, u32);
    memcpy(&first, first_day, 4);
    memcpy(&day, day_object, 4);
    tests++;
    assert(first == start);
    out[0] = out[1] = out[2] = out[3] = 0;
    if (day < start)
        return 0;
    int in = day < RV_FIELD(event, CalendarEvent_end_day, u32) ||
             matches(RV_FIELD(event, CalendarEvent_repeat_rule, void *), first, day) ||
             listed(RV_FIELD(event, CalendarEvent_extra_dates, void *), day);
    return in &&
           !matches(RV_FIELD(event, CalendarEvent_exception_rule, void *), first,
                    day) &&
           !listed(RV_FIELD(event, CalendarEvent_excluded_dates, void *), day);
}

static void **attendee_at(void *array, int index)
{
    static void *element;
    (void)array;
    assert(index < 4);
    element = guests[index];
    return &element;
}

const struct rvx_library_export rvx_library_exports[] = {{0, NULL}};
#define section(...)
#include "../../../core/runtime/libraries/calendar/calendar.c"
#undef section

static struct host_event pool[120];
static u32 pooled;

static struct host_event *event_in(struct host_calendar *c, const char *title, u32 day,
                                   u32 second, u32 end_day, u32 end_second)
{
    struct host_event *e = &pool[pooled++];
    assert(pooled <= sizeof pool / sizeof *pool);
    memset(e, 0, sizeof *e);
    RV_FIELD(e, CalendarEvent_summary, const char *) = title;
    RV_FIELD(e, CalendarEvent_start_day, u32) = day;
    RV_FIELD(e, CalendarEvent_start_second, u32) = second;
    RV_FIELD(e, CalendarEvent_end_day, u32) = end_day;
    RV_FIELD(e, CalendarEvent_end_second, u32) = end_second;
    c->events[RV_FIELD(c, Calendar_event_count, u32)++] = e;
    return e;
}

static struct host_event *todo_in(struct host_calendar *c, const char *title,
                                  u32 due_day, u32 due_second)
{
    struct host_event *e = &pool[pooled++];
    memset(e, 0, sizeof *e);
    RV_FIELD(e, CalendarEvent_summary, const char *) = title;
    RV_FIELD(e, CalendarEvent_end_day, u32) = due_day;
    RV_FIELD(e, CalendarEvent_end_second, u32) = due_second;
    c->todos[RV_FIELD(c, Calendar_todo_count, u32)++] = e;
    return e;
}

static void reset(void)
{
    memset(&work, 0, sizeof work);
    memset(&home, 0, sizeof home);
    memset(&other, 0, sizeof other);
    pooled = 0;
    first_store = (struct host_store){{&work, &home, &other}, 3};
    second_store = (struct host_store){{&home, &work}, 2};
    RV_FIELD(service, CalendarService_store, void *) = &first_store;
    RV_FIELD(service, CalendarService_loading, uint8_t) = 0;
    local_offset = 0;
    days_built = tests = 0;
}

static u32 at(u32 day, u32 second)
{
    return (day - 719163) * MIDNIGHT + second;
}

static struct rv_calendar_event got[64];
static u32 found;

static void ask(u32 from, u32 to, u32 capacity)
{
    memset(got, 0xee, sizeof got);
    memcpy(service_before, service, sizeof service);
    assert(rv_calendar_events(from, to, capacity ? got : NULL, capacity, &found) ==
           RV_OK);
    assert(!memcmp(service_before, service, sizeof service));
    assert(!allocations);
    for (u32 i = found < capacity ? found : capacity; i < 64; i++)
        assert(got[i].start == 0xeeeeeeee);
}

static void titled(u32 i, const char *expected)
{
    char text[32];
    assert(rv_calendar_text(got[i].id, RV_CALENDAR_TEXT_TITLE, text, sizeof text) ==
           strlen(expected));
    if (strcmp(text, expected))
        printf("event %u: %s, not %s\n", i, text, expected);
    assert(!strcmp(text, expected));
}

static void test_order(void)
{
    reset();
    event_in(&work, "Lunch", MONDAY, 12 * HOUR, MONDAY, 13 * HOUR);
    event_in(&work, "Early", MONDAY, 0, MONDAY, HOUR);
    event_in(&home, "Birthday", MONDAY, 0, MONDAY + 1, 0);
    event_in(&home, "coffee", MONDAY, 12 * HOUR, MONDAY, 12 * HOUR);
    event_in(&other, "Trip", MONDAY - 3, 20 * HOUR, MONDAY, 10 * HOUR);
    event_in(&other, "Yesterday", MONDAY - 1, 0, MONDAY, 0);
    event_in(&other, "Tomorrow", MONDAY + 1, 0, MONDAY + 1, HOUR);
    RV_FIELD(home.events[0], CalendarEvent_alarm, void *) = &home;
    ask(at(MONDAY, 0), at(MONDAY + 1, 0), 64);
    assert(found == 5);
    titled(0, "Trip"); /* it began earlier */
    assert(got[0].start == at(MONDAY - 3, 20 * HOUR) &&
           got[0].end == at(MONDAY, 10 * HOUR));
    assert(got[0].calendar == 2 && !got[0].all_day && !got[0].alarm && !got[0].repeats);
    titled(1, "Birthday");
    assert(got[1].all_day && got[1].alarm && got[1].calendar == 1);
    assert(got[1].end == at(MONDAY + 1, 0));
    titled(2, "Early");
    titled(3, "coffee");
    assert(got[3].start == got[3].end);
    titled(4, "Lunch");

    /* A small array holds the first ones, whatever order the records have. */
    ask(at(MONDAY, 0), at(MONDAY + 1, 0), 2);
    assert(found == 5);
    titled(0, "Trip");
    titled(1, "Birthday");
    ask(at(MONDAY, 0), at(MONDAY + 1, 0), 0);
    assert(found == 5);

    /* An event without a length belongs to the range that starts with it. */
    ask(at(MONDAY, 12 * HOUR), at(MONDAY, 12 * HOUR + 1), 64);
    assert(found == 3);
    titled(1, "coffee");
    ask(at(MONDAY, 13 * HOUR), at(MONDAY, 14 * HOUR), 64);
    assert(found == 1); /* the birthday */
    ask(at(MONDAY, 12 * HOUR), at(MONDAY, 12 * HOUR), 64);
    assert(found == 0);
}

static void test_repeats(void)
{
    static struct rule weekly = {7, 0}, daily = {1, MONDAY + 4}, never = {1000, 0};
    static struct dates_list first = {{MONDAY}}, third = {{MONDAY + 14}},
                             extra = {{MONDAY + 3}};
    /* Monday to Wednesday, every week. Apple also finds it on the days after. */
    reset();
    struct host_event *e =
        event_in(&work, "Course", MONDAY, 9 * HOUR, MONDAY + 2, 17 * HOUR);
    RV_FIELD(e, CalendarEvent_repeat_rule, void *) = &weekly;
    ask(at(MONDAY - 7, 0), at(MONDAY + 28, 0), 64);
    assert(found == 4);
    for (u32 i = 0; i < 4; i++) {
        assert(got[i].start == at(MONDAY + 7 * i, 9 * HOUR));
        assert(got[i].end == at(MONDAY + 7 * i + 2, 17 * HOUR));
        assert(got[i].repeats && got[i].id == got[0].id);
    }
    /* The range begins inside an occurrence, the first and a later one. */
    ask(at(MONDAY + 1, 0), at(MONDAY + 2, 0), 64);
    assert(found == 1 && got[0].start == at(MONDAY, 9 * HOUR));
    ask(at(MONDAY + 9, 12 * HOUR), at(MONDAY + 9, 13 * HOUR), 64);
    assert(found == 1 && got[0].start == at(MONDAY + 7, 9 * HOUR));
    ask(at(MONDAY + 9, 17 * HOUR), at(MONDAY + 14, 9 * HOUR), 64);
    assert(found == 0);
    ask(at(MONDAY + 3, 0), at(MONDAY + 5, 0), 64);
    assert(found == 0);

    /* Longer than two time zones differ, and the range begins on its last day. */
    RV_FIELD(e, CalendarEvent_end_day, u32) = MONDAY + 5;
    ask(at(MONDAY + 33, 0), at(MONDAY + 33, HOUR), 64);
    assert(found == 1 && got[0].start == at(MONDAY + 28, 9 * HOUR));
    RV_FIELD(e, CalendarEvent_end_day, u32) = MONDAY + 2;

    /* Deleted dates: the first, then a later one too. */
    RV_FIELD(e, CalendarEvent_excluded_dates, void *) = &first;
    ask(at(MONDAY, 0), at(MONDAY + 28, 0), 64);
    assert(found == 3 && got[0].start == at(MONDAY + 7, 9 * HOUR));
    ask(at(MONDAY + 1, 0), at(MONDAY + 2, 0), 64);
    assert(found == 0);
    RV_FIELD(e, CalendarEvent_excluded_dates, void *) = &third;
    ask(at(MONDAY, 0), at(MONDAY + 28, 0), 64);
    assert(found == 3 && got[2].start == at(MONDAY + 21, 9 * HOUR));

    /* The first date counts when the rule does not name it. An added date counts, and an
     * exception rule takes the first one away. */
    reset();
    e = event_in(&work, "Dentist", MONDAY, 9 * HOUR, MONDAY, 10 * HOUR);
    RV_FIELD(e, CalendarEvent_extra_dates, void *) = &extra;
    ask(at(MONDAY - 1, 0), at(MONDAY + 7, 0), 64);
    assert(found == 2 && got[0].start == at(MONDAY, 9 * HOUR) &&
           got[1].start == at(MONDAY + 3, 9 * HOUR));
    RV_FIELD(e, CalendarEvent_exception_rule, void *) = &never;
    ask(at(MONDAY - 1, 0), at(MONDAY + 7, 0), 64);
    assert(found == 1 && got[0].start == at(MONDAY + 3, 9 * HOUR));

    /* Occurrences longer than their distance overlap, and each comes once. */
    reset();
    e = event_in(&work, "Shift", MONDAY, 22 * HOUR, MONDAY + 2, 6 * HOUR);
    RV_FIELD(e, CalendarEvent_repeat_rule, void *) = &daily;
    ask(at(MONDAY + 2, 0), at(MONDAY + 3, 0), 64);
    assert(found == 3);
    for (u32 i = 0; i < 3; i++)
        assert(got[i].start == at(MONDAY + i, 22 * HOUR));
    ask(at(MONDAY + 5, 0), at(MONDAY + 40, 0), 64);
    assert(found == 2 && got[1].start == at(MONDAY + 4, 22 * HOUR));
}

static void test_zones(void)
{
    static struct rule weekly = {7, 0};
    static const int32_t tokyo = 9 * HOUR, new_york = -5 * HOUR;
    /* Tuesday 1:00 in Tokyo is Monday 18:00 here. */
    reset();
    struct host_event *e =
        event_in(&work, "Call", MONDAY + 1, HOUR, MONDAY + 1, 2 * HOUR);
    RV_FIELD(e, CalendarEvent_time_zone, const void *) = &tokyo;
    ask(at(MONDAY, 0), at(MONDAY + 1, 0), 64);
    assert(found == 1 && got[0].start == at(MONDAY, 18 * HOUR));
    RV_FIELD(e, CalendarEvent_repeat_rule, void *) = &weekly;
    ask(at(MONDAY + 7, 0), at(MONDAY + 8, 0), 64);
    assert(found == 1 && got[0].start == at(MONDAY + 7, 18 * HOUR) &&
           got[0].end == at(MONDAY + 7, 19 * HOUR));
    ask(at(MONDAY + 8, 0), at(MONDAY + 9, 0), 64);
    assert(found == 0);
    /* The day in Tokyo is after the last day of the range. */
    ask(at(MONDAY + 7, 17 * HOUR), at(MONDAY + 7, 20 * HOUR), 64);
    assert(found == 1 && got[0].start == at(MONDAY + 7, 18 * HOUR));
    /* Monday 20:00 in New York is Tuesday 3:00 here. */
    reset();
    e = event_in(&work, "Show", MONDAY, 20 * HOUR, MONDAY, 21 * HOUR);
    RV_FIELD(e, CalendarEvent_time_zone, const void *) = &new_york;
    ask(at(MONDAY + 1, 0), at(MONDAY + 2, 0), 64);
    assert(found == 1 && got[0].start == at(MONDAY + 1, 3 * HOUR));
    RV_FIELD(e, CalendarEvent_repeat_rule, void *) = &weekly;
    ask(at(MONDAY + 15, 0), at(MONDAY + 16, 0), 64);
    assert(found == 1 && got[0].start == at(MONDAY + 15, 3 * HOUR));
    /* All-day events have no zone and stay on their day. */
    reset();
    e = event_in(&work, "Holiday", MONDAY, 0, MONDAY + 1, 0);
    RV_FIELD(e, CalendarEvent_repeat_rule, void *) = &weekly;
    ask(at(MONDAY + 7, 0), at(MONDAY + 8, 0), 64);
    assert(found == 1 && got[0].all_day && got[0].start == at(MONDAY + 7, 0) &&
           got[0].end == at(MONDAY + 8, 0));
    ask(at(MONDAY + 8, 0), at(MONDAY + 14, 0), 64);
    assert(found == 0);
}

static void test_long_ranges(void)
{
    static struct rule yearly = {365, 0}, weekly = {7, 0};
    reset();
    /* A start before 1970, a year of six blocks and an end that no calendar reaches. */
    struct host_event *e = event_in(&work, "Birth", 700000, 0, 700001, 0);
    RV_FIELD(e, CalendarEvent_repeat_rule, void *) = &yearly;
    e = event_in(&work, "Broken", MONDAY, HOUR, 3000000, 0);
    RV_FIELD(e, CalendarEvent_repeat_rule, void *) = &yearly;
    e = event_in(&work, "Backwards", MONDAY + 1, HOUR, MONDAY, 0);
    RV_FIELD(e, CalendarEvent_repeat_rule, void *) = &yearly;
    ask(at(MONDAY, 0), at(MONDAY + 366, 0), 64);
    u32 births = 0, backwards = 0;
    for (u32 i = 0; i < found; i++) {
        births +=
            got[i].all_day && (got[i].start / MIDNIGHT + 719163 - 700000) % 365 == 0;
        backwards += got[i].start == got[i].end;
        assert(!i || got[i - 1].start <= got[i].start);
    }
    assert(found == 4 && births == 1 && backwards == 1);
    assert(got[0].start == at(MONDAY, HOUR) && got[0].end == UINT32_MAX);

    /* A month builds each day once for all events and tests each event once for a day. */
    reset();
    for (u32 i = 0; i < 70; i++) {
        e = event_in(&work, "Repeat", MONDAY - 70 + i, HOUR, MONDAY - 70 + i, 2 * HOUR);
        RV_FIELD(e, CalendarEvent_repeat_rule, void *) = &weekly;
    }
    ask(at(MONDAY, 0), at(MONDAY + 42, 0), 0);
    assert(found == 420);
    assert(days_built == 42 + 70 && tests == 42 * 70);
}

static void test_todos_and_texts(void)
{
    static const int32_t tokyo = 9 * HOUR;
    static uint8_t names[3][2 * CalendarAttendee_name + sizeof(char *)];
    char text[64];
    struct rv_calendar_todo todo;
    uint32_t count;
    reset();
    RV_FIELD(&work, Calendar_name, const char *) = "Work";
    struct host_event *e = event_in(&work, "Party", MONDAY, 0, MONDAY, HOUR);
    RV_FIELD(e, CalendarEvent_location, const char *) = "Caf\xc3\xa9";
    RV_FIELD(e, CalendarEvent_notes, const char *) = "One\nTwo";
    RV_FIELD(e, CalendarEvent_attendee_count, int32_t) = 3;
    RV_FIELD(names[0], CalendarAttendee_name, const char *) = "Ada";
    RV_FIELD(names[1], CalendarAttendee_name, const char *) = NULL;
    RV_FIELD(names[2], CalendarAttendee_name, const char *) = "\xc3\x89mile";
    for (int i = 0; i < 3; i++)
        guests[i] = names[i];
    e = todo_in(&work, "Pay", MONDAY + 1, HOUR);
    RV_FIELD(e, CalendarEvent_time_zone, const void *) = &tokyo;
    RV_FIELD(e, CalendarEvent_priority, int32_t) = 1;
    e = todo_in(&other, "Read", 0, 0);
    RV_FIELD(e, CalendarEvent_time_zone, const void *) = &tokyo;
    RV_FIELD(e, CalendarEvent_priority, int32_t) = 12;
    RV_FIELD(e, CalendarEvent_status, u32) = CalendarStatus_Completed;

    assert(rv_calendar_count(&count) == RV_OK && count == 3);
    assert(rv_calendar_name(0, text, 3) == 2 && !strcmp(text, "Wo"));
    assert(rv_calendar_name(1, text, sizeof text) == 0 && !*text);
    assert(rv_calendar_name(3, text, sizeof text) == 0 && !*text);

    RV_FIELD(service, CalendarService_calendar_filter, uint32_t) = UINT32_MAX;
    assert(rv_calendar_chosen(&count) == RV_OK && count == RV_CALENDAR_ALL);
    RV_FIELD(service, CalendarService_calendar_filter, uint32_t) = 2;
    assert(rv_calendar_chosen(&count) == RV_OK && count == 2);
    RV_FIELD(service, CalendarService_calendar_filter, uint32_t) = 3;
    assert(rv_calendar_chosen(&count) == RV_OK && count == RV_CALENDAR_ALL);

    assert(rv_calendar_todo(0, &todo) == RV_OK);
    assert(todo.due == at(MONDAY, 18 * HOUR) && todo.priority == 1 && !todo.calendar &&
           todo.status == RV_TODO_OPEN);
    assert(rv_calendar_text(todo.id, RV_CALENDAR_TEXT_TITLE, text, sizeof text) == 3 &&
           !strcmp(text, "Pay"));
    assert(rv_calendar_todo(1, &todo) == RV_OK);
    assert(!todo.due && todo.priority == 9 && todo.calendar == 2 &&
           todo.status == RV_TODO_DONE);
    assert(rv_calendar_todo(2, &todo) == RV_NOT_FOUND);
    assert(rv_calendar_todo(1u << 20, &todo) == RV_NOT_FOUND);

    ask(at(MONDAY, 0), at(MONDAY + 1, 0), 64);
    u32 id = got[0].id;
    assert(rv_calendar_text(id, RV_CALENDAR_TEXT_PLACE, text, 5) ==
               3 && /* not half an é */
           !strcmp(text, "Caf"));
    assert(rv_calendar_text(id, RV_CALENDAR_TEXT_NOTES, text, sizeof text) == 7);
    assert(rv_calendar_text(id, RV_CALENDAR_TEXT_ATTENDEES, text, sizeof text) == 10 &&
           !strcmp(text, "Ada\n\xc3\x89mile"));

    static const struct {
        u32 capacity;
        const char *text;
    } cuts[] = {{1, ""},
                {3, "Ad"},
                {4, "Ada"},
                {5, "Ada"},
                {6, "Ada"},
                {7, "Ada\n\xc3\x89"},
                {8, "Ada\n\xc3\x89m"}};

    for (u32 i = 0; i < sizeof cuts / sizeof *cuts; i++) {
        memset(text, 'x', sizeof text);
        assert(rv_calendar_text(id, RV_CALENDAR_TEXT_ATTENDEES, text,
                                cuts[i].capacity) == strlen(cuts[i].text));
        assert(!strcmp(text, cuts[i].text) && text[cuts[i].capacity] == 'x');
    }
    /* No name follows one that was cut, even where a short one has room. */
    RV_FIELD(names[0], CalendarAttendee_name, const char *) = "A\xf0\x9f\x98\x80";
    RV_FIELD(names[2], CalendarAttendee_name, const char *) = "B";
    assert(rv_calendar_text(id, RV_CALENDAR_TEXT_ATTENDEES, text, 5) == 1 &&
           !strcmp(text, "A"));
    assert(rv_calendar_text(id, (enum rv_calendar_text)9, text, sizeof text) == 0);
    assert(rv_calendar_text(0, RV_CALENDAR_TEXT_TITLE, text, sizeof text) == 0);
    text[0] = 'x';
    assert(rv_calendar_text(id, RV_CALENDAR_TEXT_TITLE, text, 0) == 0 &&
           text[0] == 'x');
}

static void busy(u32 id)
{
    char text[8] = "x";
    uint32_t count = 7;
    struct rv_calendar_todo todo;
    struct rv_calendar_event event;
    assert(rv_calendar_count(&count) == RV_NOT_READY && count == 7);
    assert(rv_calendar_chosen(&count) == RV_NOT_READY && count == 7);
    assert(rv_calendar_events(0, 1, &event, 1, &count) == RV_NOT_READY && count == 7);
    assert(rv_calendar_todo(0, &todo) == RV_NOT_READY);
    assert(rv_calendar_name(0, text, sizeof text) == 0 && !*text);
    text[0] = 'x';
    assert(rv_calendar_text(id, RV_CALENDAR_TEXT_TITLE, text, sizeof text) == 0 &&
           !*text);
}

static void test_loads(void)
{
    char text[8];
    reset();
    RV_FIELD(&work, Calendar_name, const char *) = "Work";
    event_in(&work, "Old", MONDAY, 0, MONDAY, HOUR);
    event_in(&home, "New", MONDAY, 0, MONDAY, HOUR);
    ask(at(MONDAY, 0), at(MONDAY + 1, 0), 64);
    assert(found == 2);
    u32 id = got[0].id;
    started = 0;
    busy(id);
    started = 1;
    exists = 0;
    busy(id);
    exists = 1;
    RV_FIELD(service, CalendarService_loading, uint8_t) = 1;
    busy(id);
    RV_FIELD(service, CalendarService_loading, uint8_t) = 0;
    /* The same calendars answer again, new ones do not know the id. */
    titled(0, "New");
    RV_FIELD(service, CalendarService_store, void *) = &second_store;
    assert(rv_calendar_text(id, RV_CALENDAR_TEXT_TITLE, text, sizeof text) == 0);
    ask(at(MONDAY, 0), at(MONDAY + 1, 0), 64);
    assert(got[0].id != id);
    titled(0, "New");
}

static void test_arguments(void)
{
    static struct rule daily = {1, 0};
    uint32_t count = 7;
    struct rv_calendar_event event;
    reset();
    struct host_event *e = event_in(&work, "Daily", MONDAY, 0, MONDAY, HOUR);
    RV_FIELD(e, CalendarEvent_repeat_rule, void *) = &daily;
    assert(rv_calendar_count(NULL) == RV_BAD_ARGUMENT);
    assert(rv_calendar_chosen(NULL) == RV_BAD_ARGUMENT);
    assert(rv_calendar_todo(0, NULL) == RV_BAD_ARGUMENT);
    assert(rv_calendar_events(2, 1, &event, 1, &count) == RV_BAD_ARGUMENT);
    assert(rv_calendar_events(0, RV_CALENDAR_RANGE_MAX + 1, &event, 1, &count) ==
           RV_BAD_ARGUMENT);
    assert(rv_calendar_events(0, 1, NULL, 1, &count) == RV_BAD_ARGUMENT);
    assert(rv_calendar_events(0, 1, &event, 1, NULL) == RV_BAD_ARGUMENT);
    alloc_fails = 1;
    assert(rv_calendar_events(at(MONDAY, 0), at(MONDAY + 1, 0), &event, 1, &count) ==
           RV_NO_MEMORY);
    alloc_fails = 0;
    assert(count == 7);
    /* The ends of the clock. */
    ask(0, RV_CALENDAR_RANGE_MAX, 64);
    assert(found == 0);
    ask(UINT32_MAX - RV_CALENDAR_RANGE_MAX, UINT32_MAX, 64);
    assert(found == 366);
}

int main(void)
{
    test_order();
    test_repeats();
    test_zones();
    test_long_ranges();
    test_todos_and_texts();
    test_loads();
    test_arguments();
    return 0;
}
