/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's calendars and To Do's, for an agenda, a week or a month grid: the library
 * `calendar` (API 3.0).
 *
 * Every time is in local wall-clock seconds since 1970, as in struct rv_alarm. The calls
 * run on the UI task and read no disk. All but rv_calendar_day_open run in a draw callback
 * too and change nothing.
 *
 * RV_NOT_READY while the iPod reads the calendars: after the start, and again after a
 * computer used the disk. Try again in a tick. */

#ifndef RV_CALENDAR_H
#define RV_CALENDAR_H
#include "rv_api.h"

/* How many calendars the iPod has. */
int (rv_calendar_count)(uint32_t *count);
/* The name of a calendar into `out`, cut at a character boundary and NUL-terminated within
 * `capacity`. Returns the bytes before the NUL. "" for a calendar without a name, for one
 * out of range and while the iPod reads the calendars. */
uint32_t (rv_calendar_name)(uint32_t calendar, char *out, uint32_t capacity);

/* All calendars together. */
#define RV_CALENDAR_ALL UINT32_MAX
/* The calendar chosen last in Extras > Calendars, for a screen in place of Apple's month
 * (RV_STOCK_SCREEN_CALENDAR). RV_CALENDAR_ALL for All and before a choice. */
int (rv_calendar_chosen)(uint32_t *calendar);

/* Opens Apple's list of the events of a day over the screen on top. `day` is any time of
 * it. The list shows the events of the chosen calendar, and an interface draws it as a page
 * (RV_PAGES_STOCK). The errors of rv_stock_screen_open (rv_interface.h) but RV_NOT_FOUND.
 * RV_NO_MEMORY when it cannot open. */
int (rv_calendar_day_open)(rv_extension_handle self, uint32_t day);

/* The longest range of rv_calendar_events, in seconds. */
#define RV_CALENDAR_RANGE_MAX (366 * 86400u)

/* One occurrence of an event. A repeating event gives one for each time it takes place. */
struct rv_calendar_event {
    uint32_t start;
    uint32_t end;     /* `start` for none. For an all-day event the midnight after it */
    uint32_t id;      /* for rv_calendar_text, the same for each time it takes place */
    uint8_t calendar; /* below rv_calendar_count */
    uint8_t all_day;
    uint8_t repeats;
    uint8_t alarm;    /* 1 when it has an alarm */
};

/* The events that take place from `from` up to `to`, by start, all-day ones first, then by
 * title. Capital and small Western letters count as the same. An event that began
 * earlier and lasts into the range is one of them. One that began earlier and ends at
 * `from` is not. A deleted date of a repeating event is left out, the first one too.
 * Writes the first `capacity` and the number of all to `count`. NULL and 0 only count.
 *
 * Ask for all days on screen in one call and keep the result: a repeating event costs
 * time for every day of the range. RV_BAD_ARGUMENT for a range above
 * RV_CALENDAR_RANGE_MAX or one that ends before it starts, RV_NO_MEMORY without up to
 * 4 KB for the call. */
int (rv_calendar_events)(uint32_t from, uint32_t to, struct rv_calendar_event *events,
                         uint32_t capacity, uint32_t *count);

enum rv_todo_status {
    RV_TODO_OPEN,
    RV_TODO_DONE,
    RV_TODO_IN_PROCESS,
    RV_TODO_CANCELLED,
};

struct rv_calendar_todo {
    uint32_t due;     /* 0 for none */
    uint32_t id;      /* for rv_calendar_text */
    uint8_t calendar; /* below rv_calendar_count */
    uint8_t priority; /* 1 the highest to 9, 0 for none */
    uint8_t status;   /* rv_todo_status */
    uint8_t reserved;
};

/* To Do `index` of all calendars, in the order of the calendars, done ones included. Read
 * from 0 up to RV_NOT_FOUND. */
int (rv_calendar_todo)(uint32_t index, struct rv_calendar_todo *todo);

enum rv_calendar_text {
    RV_CALENDAR_TEXT_TITLE,
    RV_CALENDAR_TEXT_PLACE,
    RV_CALENDAR_TEXT_NOTES,     /* can have several lines */
    RV_CALENDAR_TEXT_ATTENDEES, /* one to a line */
};

/* A text of an event or a To Do into `out`, as rv_calendar_name gives one. "" for none and
 * for an id from before the iPod read the calendars again. */
uint32_t (rv_calendar_text)(uint32_t id, enum rv_calendar_text which, char *out,
                            uint32_t capacity);

#endif
