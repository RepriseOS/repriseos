/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's calendars and To Do's for extensions (rv_calendar_*). The iPod keeps every
 * calendar in memory. The calls read the records and write nothing in the service. The
 * day and the event that Apple's screens show stay.
 *
 * A load runs on a task of its own and frees the old records. CalendarService_loading is
 * 1 from the service's constructor until the first load ends, and again during each later
 * one. The byte is read directly: CalendarService_IsLoading also notifies the views that
 * show the progress. */

#include "runtime/internal.h"
#include "osos.h"
#include "osos-2.0.5.h"
#include "rv_calendar.h"
#include "rv_libc.h"

/* Apple's calendar code is ARM; calls from here need no interworking care. */
#ifdef __arm__
#pragma GCC target("arm")
#endif
#pragma GCC optimize("no-optimize-sibling-calls")

enum {
    DAY_SECONDS = 86400,
    UNIX_DAY = 719163,   /* January 1, 1970, counted from January 1 of year 1 */
    ZONE_DAYS = 2,       /* the most a day number changes between two time zones */
    WEEK_START = 1,      /* as in CalendarEvent_FindRepeat */
    CALENDARS_MAX = 256, /* the field `calendar` is a byte */
    /* An id: the load above LOAD_SHIFT, TODO for a To Do, the record's number. */
    TODO = 1 << 19,
    LOAD_SHIFT = 20,
    LOADS = 1 << (32 - LOAD_SHIFT),
};

/* A range as Apple stores it. A day is a DateTime_ToDayNumber number, a second counts
 * from midnight. */
enum { START_DAY, START_SECOND, END_DAY, END_SECOND, RANGE_WORDS };

/* Days for CalendarEvent_OccursOn, built when first asked for and shared by all events. A
 * month grid with its margins fits one block. */
enum { BLOCK_DAYS = 64 };

struct block {
    u32 first, count;
    uint8_t built[BLOCK_DAYS];
    uint8_t *days;
};

struct search {
    void *store;
    u32 load;
    u32 range[RANGE_WORDS]; /* in local time */
    u32 first_day;          /* that an occurrence of a repeating event can start on */
    struct rv_calendar_event *events;
    u32 capacity, written, count;
};

/* The calendars, NULL while they load and before the service exists. */
static void *store(void)
{
    void *service = rvx_ready() ? NATIVE_CALL(CalendarService_Get)() : NULL;
    if (!service || RV_FIELD(service, CalendarService_loading, uint8_t))
        return NULL;
    return RV_FIELD(service, CalendarService_store, void *);
}

static u32 calendars(void *s)
{
    int count = NATIVE_CALL(CalendarStore_GetCount)(s);
    return count < 0 ? 0 : count > CALENDARS_MAX ? CALENDARS_MAX : (u32)count;
}

static u32 record_count(void *calendar, int todo)
{
    return todo ? RV_FIELD(calendar, Calendar_todo_count, u32)
                : RV_FIELD(calendar, Calendar_event_count, u32);
}

/* Record `number` of all events or To Do's and its calendar, NULL past the last one. */
static void *record(void *s, int todo, u32 number, u32 *calendar)
{
    u32 count = calendars(s);
    for (u32 i = 0; i < count; i++) {
        uint8_t *c = NATIVE_CALL(CalendarStore_GetCalendar)(s, (int)i);
        u32 records = record_count(c, todo);
        if (number < records) {
            *calendar = i;
            return todo ? NATIVE_CALL(CalendarToDoArray_Get)(c + Calendar_todos,
                                                             (int)number)
                        : NATIVE_CALL(CalendarEventArray_Get)(c + Calendar_events,
                                                              (int)number);
        }
        number -= records;
    }
    return NULL;
}

/* A number from 1 for the load the calendars come from. A load makes the new store
 * before it frees the old one. */
static u32 load_of(void *s)
{
    static u32 seen, load;
    u32 count = calendars(s), sum = (u32)(uintptr_t)s;
    for (u32 i = 0; i < count; i++) {
        void *c = NATIVE_CALL(CalendarStore_GetCalendar)(s, (int)i);
        sum = sum * 31 + (u32)(uintptr_t)c;
        sum = sum * 31 + record_count(c, 0);
        sum = sum * 31 + record_count(c, 1);
    }
    if (!load || sum != seen) {
        seen = sum;
        load = load % (LOADS - 1) + 1;
    }
    return load;
}

/* The dates of a record. An end before the start counts as none. */
static void dates(void *event, u32 out[RANGE_WORDS])
{
    out[START_DAY] = RV_FIELD(event, CalendarEvent_start_day, u32);
    out[START_SECOND] = RV_FIELD(event, CalendarEvent_start_second, u32);
    out[END_DAY] = RV_FIELD(event, CalendarEvent_end_day, u32);
    out[END_SECOND] = RV_FIELD(event, CalendarEvent_end_second, u32);
    if (out[END_DAY] < out[START_DAY] ||
        (out[END_DAY] == out[START_DAY] && out[END_SECOND] < out[START_SECOND])) {
        out[END_DAY] = out[START_DAY];
        out[END_SECOND] = out[START_SECOND];
    }
}

static u32 unix_seconds(u32 day, u32 second)
{
    if (day < UNIX_DAY)
        return 0;
    uint64_t seconds = (uint64_t)(day - UNIX_DAY) * DAY_SECONDS + second;
    return seconds > UINT32_MAX ? UINT32_MAX : (u32)seconds;
}

static const char *title(const struct search *q, u32 id)
{
    u32 calendar;
    void *event = record(q->store, 0, id & (TODO - 1), &calendar);
    return RV_FIELD(event, CalendarEvent_summary, const char *);
}

static int before(const struct search *q, const struct rv_calendar_event *a,
                  const struct rv_calendar_event *b)
{
    if (a->start != b->start)
        return a->start < b->start;
    if (a->all_day != b->all_day)
        return a->all_day;
    int order =
        NATIVE_CALL(String_CompareUtf8IgnoreCase)(title(q, a->id), title(q, b->id));
    return order ? order < 0 : a->id < b->id;
}

/* Puts an event into the caller's array, which keeps the first ones in order. */
static void insert(struct search *q, const struct rv_calendar_event *event)
{
    q->count++;
    u32 low = 0, high = q->written;
    if (high && high == q->capacity && !before(q, event, &q->events[high - 1]))
        return;
    while (low < high) {
        u32 middle = (low + high) / 2;
        if (before(q, event, &q->events[middle]))
            high = middle;
        else
            low = middle + 1;
    }
    if (low == q->capacity)
        return;
    if (q->written < q->capacity)
        q->written++;
    for (u32 i = q->written - 1; i > low; i--)
        q->events[i] = q->events[i - 1];
    q->events[low] = *event;
}

/* Adds the occurrence at `at`, in local time. */
static void add(struct search *q, void *event, u32 calendar, u32 number, int repeats,
                const u32 at[RANGE_WORDS])
{
    struct rv_calendar_event e = {
        .start = unix_seconds(at[START_DAY], at[START_SECOND]),
        .end = unix_seconds(at[END_DAY], at[END_SECOND]),
        .id = q->load << LOAD_SHIFT | number,
        .calendar = (uint8_t)calendar,
        .all_day = !at[START_SECOND] && !at[END_SECOND] && at[END_DAY] > at[START_DAY],
        .repeats = (uint8_t)repeats,
        .alarm = RV_FIELD(event, CalendarEvent_alarm, void *) != NULL,
    };
    insert(q, &e);
}

static void add_single(struct search *q, void *event, u32 calendar, u32 number)
{
    u32 at[RANGE_WORDS];
    dates(event, at);
    if (at[START_DAY] > q->range[END_DAY] + ZONE_DAYS ||
        at[END_DAY] + ZONE_DAYS < q->range[START_DAY])
        return;
    NATIVE_CALL(CalendarEvent_ToLocal)(event, at);
    if (NATIVE_CALL(CalendarRange_Overlaps)(at, q->range))
        add(q, event, calendar, number, 0, at);
}

static const void *day_of(struct block *b, u32 day)
{
    u32 i = day - b->first;
    void *memory = b->days + i * CalendarDay_bytes;
    if (!b->built[i]) {
        NATIVE_CALL(CalendarDay_Construct)(memory, &day, WEEK_START);
        b->built[i] = 1;
    }
    return memory;
}

/* The occurrences that start on a day of the block, in the time zone of the event.
 *
 * CalendarEvent_OccursOn accepts the days from the event's first date to the day before
 * its end without the rule. It then leaves out the excluded ones. A copy of the record
 * that ends a day after its start makes that the first date alone, for an event of any
 * length. */
static void add_repeats(struct search *q, struct block *b, void *event, u32 calendar,
                        u32 number)
{
    u32 own[RANGE_WORDS], range[RANGE_WORDS], unused[RANGE_WORDS];
    u32 copy[(CalendarEvent_bytes + 3) / 4], first[(CalendarDay_bytes + 3) / 4];
    dates(event, own);
    u32 length = own[END_DAY] - own[START_DAY], day = own[START_DAY];
    if (day > q->range[END_DAY] + ZONE_DAYS || day >= b->first + b->count)
        return;
    NATIVE_CALL(CalendarEvent_ToEventZone)(event, q->range, range);
    if (range[START_DAY] > day + length)
        day = range[START_DAY] - length;
    if (day < b->first)
        day = b->first;
    int ready = 0;
    for (; day <= range[END_DAY] && day < b->first + b->count; day++) {
        u32 at[RANGE_WORDS] = {day, own[START_SECOND], day + length, own[END_SECOND]};
        if (!NATIVE_CALL(CalendarRange_Overlaps)(at, range))
            continue;
        if (!ready) {
            memcpy(copy, event, sizeof copy);
            RV_FIELD(copy, CalendarEvent_end_day, u32) = own[START_DAY] + 1;
            NATIVE_CALL(CalendarDay_Construct)(first, &own[START_DAY], WEEK_START);
            ready = 1;
        }
        if (!NATIVE_CALL(CalendarEvent_OccursOn)(copy, first, day_of(b, day), unused))
            continue;
        NATIVE_CALL(CalendarEvent_ToLocal)(event, at);
        add(q, event, calendar, number, 1, at);
    }
}

/* The first day of an occurrence that lasts into the range. */
static void find_first_day(struct search *q, void *event)
{
    u32 own[RANGE_WORDS];
    dates(event, own);
    u32 length = own[END_DAY] - own[START_DAY], day = own[START_DAY];
    if (day > q->range[END_DAY] + ZONE_DAYS)
        return;
    if (q->range[START_DAY] > day + length + ZONE_DAYS)
        day = q->range[START_DAY] - ZONE_DAYS - length;
    if (day < q->first_day)
        q->first_day = day;
}

/* Without a block it adds the events that do not repeat and finds the first day of the
 * others. With one it adds the occurrences that start in the block. */
static void walk(struct search *q, struct block *b)
{
    u32 count = calendars(q->store), number = 0;
    for (u32 i = 0; i < count; i++) {
        uint8_t *c = NATIVE_CALL(CalendarStore_GetCalendar)(q->store, (int)i);
        u32 records = record_count(c, 0);
        for (u32 n = 0; n < records; n++, number++) {
            void *event =
                NATIVE_CALL(CalendarEventArray_Get)(c + Calendar_events, (int)n);
            if (!NATIVE_CALL(CalendarEvent_Repeats)(event)) {
                if (!b)
                    add_single(q, event, i, number);
            } else if (b) {
                add_repeats(q, b, event, i, number);
            } else {
                find_first_day(q, event);
            }
        }
    }
}

static int search(struct search *q)
{
    NATIVE_CALL(CalendarZone_RefreshLocalOffset)();
    u32 end = q->range[END_DAY] + ZONE_DAYS + 1;
    q->first_day = end;
    walk(q, NULL);
    if (q->first_day == end)
        return OK;
    u32 most = end - q->first_day < BLOCK_DAYS ? end - q->first_day : BLOCK_DAYS;
    struct block b = {.days = osos_import_alloc(most * CalendarDay_bytes)};
    if (!b.days)
        return NO_MEMORY;
    for (b.first = q->first_day; b.first < end; b.first += most) {
        b.count = end - b.first < most ? end - b.first : most;
        memset(b.built, 0, sizeof b.built);
        walk(q, &b);
    }
    osos_import_free(b.days);
    return OK;
}

/* The core's exports (rvx-sdk/core.toml). */

int rv_calendar_count(uint32_t *count)
{
    if (!count)
        return BAD_ARGUMENT;
    void *s = store();
    if (!s)
        return RV_NOT_READY;
    *count = calendars(s);
    return OK;
}

uint32_t rv_calendar_name(uint32_t calendar, char *out, uint32_t capacity)
{
    void *s = store();
    const char *name = NULL;
    if (s && calendar < calendars(s))
        name = RV_FIELD(NATIVE_CALL(CalendarStore_GetCalendar)(s, (int)calendar),
                        Calendar_name, const char *);
    return rvx_copy_text(out, capacity, name);
}

int rv_calendar_events(uint32_t from, uint32_t to, struct rv_calendar_event *events,
                       uint32_t capacity, uint32_t *count)
{
    if (to < from || to - from > RV_CALENDAR_RANGE_MAX || !count ||
        (!events && capacity))
        return BAD_ARGUMENT;
    struct search q = {.store = store(), .events = events, .capacity = capacity};
    if (!q.store)
        return RV_NOT_READY;
    q.load = load_of(q.store);
    q.range[START_DAY] = from / DAY_SECONDS + UNIX_DAY;
    q.range[START_SECOND] = from % DAY_SECONDS;
    q.range[END_DAY] = to / DAY_SECONDS + UNIX_DAY;
    q.range[END_SECOND] = to % DAY_SECONDS;
    int result = from < to ? search(&q) : OK;
    if (result == OK)
        *count = q.count;
    return result;
}

int rv_calendar_todo(uint32_t index, struct rv_calendar_todo *todo)
{
    if (!todo)
        return BAD_ARGUMENT;
    void *s = store();
    if (!s)
        return RV_NOT_READY;
    u32 calendar, due[RANGE_WORDS];
    void *item = index < TODO ? record(s, 1, index, &calendar) : NULL;
    if (!item)
        return NOT_FOUND;
    /* The end is the due date. dates() would move one before the start. */
    due[START_DAY] = due[END_DAY] = RV_FIELD(item, CalendarEvent_end_day, u32);
    due[START_SECOND] = due[END_SECOND] = RV_FIELD(item, CalendarEvent_end_second, u32);
    int has_due = due[END_DAY] != 0;
    if (has_due) {
        NATIVE_CALL(CalendarZone_RefreshLocalOffset)();
        NATIVE_CALL(CalendarEvent_ToLocal)(item, due);
    }
    int priority = RV_FIELD(item, CalendarEvent_priority, int32_t);
    u32 status = RV_FIELD(item, CalendarEvent_status, u32);
    *todo = (struct rv_calendar_todo){
        .due = has_due ? unix_seconds(due[END_DAY], due[END_SECOND]) : 0,
        .id = load_of(s) << LOAD_SHIFT | TODO | index,
        .calendar = (uint8_t)calendar,
        .priority = (uint8_t)(priority < 0   ? 0
                              : priority > 9 ? 9
                                             : priority),
        .status = status == CalendarStatus_Completed   ? RV_TODO_DONE
                  : status == CalendarStatus_InProcess ? RV_TODO_IN_PROCESS
                  : status == CalendarStatus_Cancelled ? RV_TODO_CANCELLED
                                                       : RV_TODO_OPEN,
    };
    return OK;
}

static u32 attendees(uint8_t *event, char *out, u32 capacity)
{
    typedef void **(*element)(void *array, int index);
    void *array = event + CalendarEvent_attendees;
    int count = RV_FIELD(event, CalendarEvent_attendee_count, int32_t);
    u32 bytes = rvx_copy_text(out, capacity, "");
    for (int i = 0; i < count; i++) {
        void *attendee = *RV_METHOD(array, Array_element_method, element)(array, i);
        const char *name = RV_FIELD(attendee, CalendarAttendee_name, const char *);
        u32 at = bytes ? bytes + 1 : 0; /* behind the line break */
        if (!name || !*name)
            continue;
        if (at >= capacity)
            break;
        u32 length = rvx_copy_text(out + at, capacity - at, name);
        if (!length)
            break;
        if (at)
            out[bytes] = '\n';
        bytes = at + length;
        if (name[length])
            break;
    }
    return bytes;
}

uint32_t rv_calendar_text(uint32_t id, enum rv_calendar_text which, char *out,
                          uint32_t capacity)
{
    void *s = store();
    u32 calendar;
    void *item = s && id >> LOAD_SHIFT == load_of(s)
                     ? record(s, (id & TODO) != 0, id & (TODO - 1), &calendar)
                     : NULL;
    const char *text = NULL;
    if (item && which == RV_CALENDAR_TEXT_TITLE)
        text = RV_FIELD(item, CalendarEvent_summary, const char *);
    else if (item && which == RV_CALENDAR_TEXT_PLACE)
        text = RV_FIELD(item, CalendarEvent_location, const char *);
    else if (item && which == RV_CALENDAR_TEXT_NOTES)
        text = RV_FIELD(item, CalendarEvent_notes, const char *);
    else if (item && which == RV_CALENDAR_TEXT_ATTENDEES)
        return attendees(item, out, capacity);
    return rvx_copy_text(out, capacity, text);
}

int rv_calendar_chosen(uint32_t *calendar)
{
    if (!calendar)
        return BAD_ARGUMENT;
    void *s = store();
    if (!s)
        return RV_NOT_READY;
    /* -1 for all. A new read can bring fewer calendars. */
    u32 chosen = RV_FIELD(NATIVE_CALL(CalendarService_Get)(),
                          CalendarService_calendar_filter, u32);
    *calendar = chosen < calendars(s) ? chosen : RV_CALENDAR_ALL;
    return OK;
}

const struct rvx_library rvx_library __attribute__((used, section(".rvx.overlay"))) = {
    RVX_LIBRARY_MAGIC, rvx_library_exports, NULL, NULL, NULL};
