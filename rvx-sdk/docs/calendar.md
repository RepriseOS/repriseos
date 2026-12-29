# Calendars

`rv_calendar.h` reads the calendars and To Do's of Extras > Calendars. It is the core library `calendar`: import a call and the core loads the library with your extension. The calls run on the UI task and read no disk. All but `rv_calendar_day_open` run in a draw callback too. Those change nothing, and Apple's calendar screens keep the day and the event they show.

Every time is in local wall-clock seconds since 1 January 1970, as in [`struct rv_alarm`](alarms.md).

| Call | |
|---|---|
| `rv_calendar_count(&count)` | how many calendars the iPod has |
| `rv_calendar_name(calendar, out, capacity)` | the name of one, "" for a calendar without a name |
| `rv_calendar_events(from, to, events, capacity, &count)` | the events between two times |
| `rv_calendar_todo(index, &todo)` | one To Do |
| `rv_calendar_text(id, which, out, capacity)` | a text of an event or a To Do |
| `rv_calendar_chosen(&calendar)` | the calendar the user chose last |
| `rv_calendar_day_open(self, day)` | opens Apple's list of the events of a day |

A text is cut at a character boundary to fit `capacity` with its NUL. The call returns the bytes written before the NUL.

## While the iPod reads the calendars

The iPod reads the calendars after the start, and again after a computer used the disk. That runs beside the screen and goes on after your [`ready`](modules.md#the-start). Until it ends:

- `rv_calendar_count`, `rv_calendar_events` and `rv_calendar_todo` return `RV_NOT_READY`. Try again in a tick.
- `rv_calendar_name` and `rv_calendar_text` give "".

Every read gives new ids. `rv_calendar_text` gives "" for an id from before. After a computer was connected the old calendars answer until the new read starts. Ask for the events again when your screen opens and at the event [`minute`](events.md).

## Events

`rv_calendar_events` writes one `struct rv_calendar_event` for each time an event takes place:

| Field | |
|---|---|
| `start` | the start |
| `end` | the end; `start` for an event without one. For an all-day event the midnight after its last day |
| `id` | for `rv_calendar_text`; the same for each time a repeating event takes place |
| `calendar` | the calendar, for `rv_calendar_name` |
| `all_day` | 1 for an event that starts and ends at midnight |
| `repeats` | 1 for a repeating event |
| `alarm` | 1 for an event with an alarm |

- The events come by start, then the all-day ones first, then by title. Capital and small Western letters count as the same, as in Apple's list.
- An event that began before `from` and lasts longer is one of them. One that ends at `from` is not. An event that starts at `to` is not. An event without an end that starts at `from` is.
- The array gets the first `capacity` events. `count` gets the number of all. With NULL and 0 the call only counts.
- A repeating event comes once for each time it takes place. A deleted date is left out, the first one too.
- Apple's day list can show a repeating event on more days. It shows a deleted first date. It also shows an event of several days on days after its first time.
- An event of another time zone comes in the iPod's time. The iPod converts it with the difference of the two zones today.
- A range above `RV_CALENDAR_RANGE_MAX`, 366 days, returns `RV_BAD_ARGUMENT`.
- The call needs up to 4 KB while it runs. It returns `RV_NO_MEMORY` without them.

A repeating event costs time for each day of the range. Ask for all days on screen in one call and keep the result. Read the texts of the rows on screen in the draw callback.

An event that ends after a number of times costs more in the first call after a read. The iPod then counts its dates once.

```c
#include "rv_calendar.h"

static struct rv_calendar_event events[64];
static uint32_t shown;

/* `first` is the midnight a month grid of six weeks starts with. */
static int read_month(uint32_t first)
{
    uint32_t count;
    int result = rv_calendar_events(first, first + 42 * 86400, events, 64, &count);
    if (result == RV_OK)
        shown = count < 64 ? count : 64;
    return result;
}

static void draw_event(const struct rv_calendar_event *event, int y, rv_color color)
{
    char title[64];
    rv_calendar_text(event->id, RV_CALENDAR_TEXT_TITLE, title, sizeof title);
    rv_gfx_text(8, y, RV_FONT_TEXT, color, title);
}
```

## A month screen

`RV_STOCK_SCREEN_CALENDAR` puts your canvas in place of Apple's month. See [Replacing Apple's screens](interface.md#replacing-apples-screens).

```c
rv_stock_screen_replace(self, RV_STOCK_SCREEN_CALENDAR, "month");
```

- `rv_calendar_chosen` tells which calendar to show. It gives `RV_CALENDAR_ALL` for All. Leave out the events of the others.
- `rv_calendar_day_open` opens the day the user selects. `day` is any time of that day. Menu returns to your month.
- An interface with `RV_PAGES_STOCK` draws the list of the day and the event as pages.

## To Do's

Call `rv_calendar_todo` from index 0 up to `RV_NOT_FOUND`. The To Do's come in the order of the calendars, done ones included.

| Field | |
|---|---|
| `due` | when it is due, 0 for none |
| `id` | for `rv_calendar_text` |
| `calendar` | the calendar |
| `priority` | 1 the highest to 9, 0 for none |
| `status` | `RV_TODO_OPEN`, `RV_TODO_DONE`, `RV_TODO_IN_PROCESS` or `RV_TODO_CANCELLED` |

## Texts

| `which` | |
|---|---|
| `RV_CALENDAR_TEXT_TITLE` | the title |
| `RV_CALENDAR_TEXT_PLACE` | the place |
| `RV_CALENDAR_TEXT_NOTES` | the notes, which can have several lines |
| `RV_CALENDAR_TEXT_ATTENDEES` | the attendees, one to a line |

A text the event does not have is "".
