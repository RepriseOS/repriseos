/* SPDX-License-Identifier: GPL-3.0-only */

/* What the files for Apple's screens share (apple.c, lists.c, questions.c, text.c,
 * notes.c, alarm.c). */

#pragma once
#include "page.h"

struct source {
    u32 service, property;
};

const void *apple_resource(u32 type, u32 id);
int apple_is_status_bar(u32 template);
/* Calls `use` with each instance of `layout` and its views, NULL for none, until it
 * answers. */
u32 apple_in_layout(u32 layout,
                    u32 (*use)(const void *views, const uint8_t *instance,
                               void *argument),
                    void *argument);
/* The ScreenDefinition of a controller, NULL for none. */
uint8_t *apple_definition(void *controller);
u32 apple_layout(void *controller);
/* Loads the events of `layout`, which Apple does as the layout shows. */
void apple_load_layout(void *controller, u32 layout);

/* The source a view's block names, 0 for none. */
u32 apple_source_of(const struct core_block *view);
/* Whether `view` of an instance's template is a text that shows, and its source. */
int apple_view_text(const uint8_t *instance, const struct core_block *view,
                    u32 *source);
void *apple_service(u32 id, u32 interface);
int apple_first_source(u32 sorc, struct source *out);
/* The text of `sorc` for a destination (SourceDestination_), of row `inner` when the
 * service counts the rows, -1 for a plain one. */
const char *apple_text(u32 sorc, u32 destination, int32_t inner);

struct frame *apple_frame(const struct context *ctx);
const char *apple_title(const struct context *ctx);
/* The title of the screen of `controller`, NULL for none. */
const char *apple_title_of(void *controller);
/* `opened` of both pages: opens the controller and highlights the row or button it
 * marks. */
void apple_opened(const struct context *ctx);
void apple_closed(const struct context *ctx);
/* Runs `events` of the controller, which finds the highlighted row chosen. 1 when they
 * did anything or the page is gone. */
int apple_answer(struct frame *f, int (*events)(struct frame *f, void *argument),
                 void *argument);

/* lists.c */
int page_list_fits(void *controller);
/* The shown row `index` in the ITEM table of Apple's list, NULL past the last one. */
const uint8_t *page_list_item(void *controller, u32 index);
u32 page_list_initial(const struct context *ctx);
/* The highlighted row from the first one its service counts, as Apple's list tells it:
 * negative above, -1 without any. 0 for a question. */
int32_t page_list_inner(struct frame *f);
/* Whether Play acts on the highlighted row. Does it for `now`. */
int page_list_plays(struct frame *f, int now);
/* questions.c */
int page_question_fits(void *controller);
/* The number of buttons in `sorc`, and the source of button `index` for `out`. */
u32 apple_buttons(u32 sorc, u32 index, struct source *out);
/* alarm.c */
/* Whether the interface may draw the ringing alarm of `controller`. */
int page_alarm_opens(void *controller);
u32 page_alarm_buttons(const struct frame *f);
/* The text of a button was read. */
void page_alarm_read(const struct frame *f, u32 index);
/* The page is in front: its texts can be new, and it has to be drawn. */
void page_alarm_shows(void);
/* Before an answer: 1 when other alarms ring than the page shows. It shows the newest
 * then, or closes without one. */
int page_alarm_changed(struct frame *f);
/* text.c */
int page_text_fits(void *controller);
/* Whether the controller becomes active behind the page. */
int page_text_runs(void *controller);
/* The place of the contact this screen shows, NONE for another screen. Next stays on the
 * last one. */
u32 page_text_contact(void *controller);

/* notes.c */
/* Whether a page can show what this screen of text shows, which only a note can fail. The
 * page that opens next takes the copy of the note. */
int page_note_ready(void *controller);
/* Reads the current note. 0 for a screen of any other text. */
int page_note_read(struct frame *f);
void page_note_free(struct frame *f);
/* The page has a note. */
u32 page_note_count(const struct frame *f);
void page_note_row(const struct frame *f, u32 index, struct rv_page_row *out);
/* NULL for a page without a note. */
const char *page_note_title(const struct frame *f);
