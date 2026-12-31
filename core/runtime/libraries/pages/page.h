/* SPDX-License-Identifier: GPL-3.0-only */

/* What the two files of the pages library share. */

#pragma once
#include "runtime/ui/menus.h"
#include "runtime/ui/pages.h"
#include "runtime/ui/screens.h"
#include "rv_interface.h"

enum { MENU_ROWS = 16 };

struct page_row {
    const struct installed *guest; /* NULL for a declared row or a choice */
    u32 index;
};

struct rvx_page {
    struct rv_page page; /* first: the interface holds this address */
    struct frame *frame;
    const struct screen *skin;
    struct screen canvas;
    uint8_t dead;   /* the interface gave the pages up: waits to close */
    uint8_t center; /* the page saw the press of Select */
    uint8_t begun;  /* the interface got `opened`, before any other of its events */
    uint8_t hidden; /* it got `covered` */
    uint8_t menu[MENU_ROWS]; /* the rows of the long-press menu */
    uint16_t menu_count;     /* of it, or of the links of a note */
    u32 menu_selected, rows;
    uint8_t taken;   /* the buttons whose press Apple's controller takes, a bit each */
    u32 covered_row; /* of an Apple list, whose rows can change while it is covered */
    struct page_texts *texts; /* of an Apple page of text (text.c) */
    struct page_note *note;   /* of one of Apple's notes (notes.c) */
    uint8_t note_open;
    struct page_row entries[];
};

static inline int choices(const struct screen *d)
{
    return d->kind == RV_SCREEN_KIND_CHOICE || d->kind == RV_SCREEN_KIND_MULTI_CHOICE;
}

static inline int message(const struct screen *d)
{
    return d->kind == RV_SCREEN_KIND_DIALOG || d->kind == RV_SCREEN_KIND_PROGRESS ||
           d->kind == RV_SCREEN_KIND_STATUS;
}

/* The entry under the highlight of a list or choice page, NULL for none. */
static inline const struct page_row *highlighted(const struct frame *f)
{
    return f->selected < f->drawn->rows ? f->drawn->entries + f->selected : NULL;
}

/* replace.c */
/* The screens `p` draws are Apple's again. 0 when it drew none. */
int page_replace_forget(const Pkg *p);
void page_stand_in_closed(const struct frame *f);
int page_replace_idle(void);
/* The place canvas `f` stands for (enum rv_place), RV_PLACE_NONE for none. */
u32 page_place_of(const struct frame *f);
/* Puts the canvases of `p` in their places (RV_BINDINGS). */
void page_bind_places(Pkg *p);
void page_home_pass(void);
/* What `p` is by the Main menu it replaces (enum rvx_interface_role). */
int page_main_role(const Pkg *p);

/* `p` becomes the interface: RV_OK when a boot after a fault will ask. */
static inline int page_take_interface(const Pkg *p)
{
    const struct rvx_trial_calls *trial = rvx_trial_library(1);
    return trial ? trial->take(p) : RV_NO_MEMORY;
}

/* stock.c */
int page_choose_stock(u32 item);
/* RV_OK when a screen of Apple's can open above the one on top. `page_opening` is set
 * while one does: `covered` runs inside the push. */
int page_may_open(void);
extern uint8_t page_opening;
/* The canvas that opened Apple's slideshow, when a pop asks for its album list. */
struct frame *page_slideshow_below(u32 screen);
void page_slideshow_ended(struct frame *f, int leaves);
/* `controller` is about to open. Apple's album list opens a session of its own. */
void page_slideshow_makes_way(void *controller);
/* Whether page_choose_stock opens this row of Music, Extras, Videos or Photos. */
int page_opens_row(u32 item);
/* The text of Apple's Settings row `item` that goes to `destination`
 * (SourceDestination_), NULL for none. */
const char *page_stock_text(u32 item, u32 destination);
/* The same of any row of an ITEM table. */
const char *page_row_text(const uint8_t *row, u32 destination);
/* The controller of Apple's Main menu, below every screen. NULL for none. */
void *page_main_menu(void);

/* Runs the event `name`, or the release of Select for NULL, of Apple's controller,
 * whose pushes come from the top screen for `stand_in`. */
int page_run_event(void *controller, const char *name, int stand_in);
/* Runs `job`, which answers whether it did anything, with the controller's methods set
 * for a controller that is on no screen. */
int page_run_as(void *controller, int stand_in, int (*job)(void *, const void *),
                const void *argument);
/* Whether Apple's controller itself does something on the event `name`. */
int page_event_bound(void *controller, const char *name);

/* Apple's lists, questions, sliders and pages of text (apple.c, lists.c, questions.c,
 * slider.c, text.c, notes.c, alarm.c) */
extern const struct screen page_apple_list, page_apple_question, page_apple_text,
    page_apple_alarm, page_apple_brightness, page_apple_limit;
/* The page that shows Apple's `controller`, NULL for none. */
const struct screen *page_apple_screen(void *controller);

/* With buttons of Apple's. */
static inline int page_is_question(const struct screen *s)
{
    return s == &page_apple_question || s == &page_apple_alarm;
}

static inline int page_is_slider(const struct screen *s)
{
    return s == &page_apple_brightness || s == &page_apple_limit;
}

static inline int page_is_apple(const struct screen *s)
{
    return s == &page_apple_list || s == &page_apple_text || page_is_slider(s) ||
           page_is_question(s);
}

/* The buttons that answer an alarm do not reach the interface, which could keep them. */
static inline int page_keeps_button(const struct frame *f, const struct input *in)
{
    return f->page == &page_apple_alarm && in->kind != RV_INPUT_KIND_WHEEL &&
           in->kind != RV_INPUT_KIND_HOLD_SWITCH &&
           (in->button == RV_BUTTON_CENTER || in->button == RV_BUTTON_MENU);
}

void page_list_row(struct frame *f, u32 index, struct rv_page_row *out);
u32 page_question_count(const struct frame *f);
const char *page_question_button(const struct frame *f, u32 index);

/* What Apple's controller asked its page for in page_run_as. */
extern struct page_wishes {
    u32 layout;    /* to show this one, 0 for none */
    uint8_t close; /* to close */
} page_asked;

/* While another screen opens the selection model answers for that one again. What this
 * returns goes to page_stand_in_back. */
void *page_stand_in_aside(void);
void page_stand_in_back(void *kept);
/* A button on the page of an Apple screen. 1 when Apple's controller takes it. */
int page_apple_button(struct frame *f, const struct input *in);
/* A screen opens above the page, and the page shows again. */
void page_apple_covered(struct frame *f);
void page_apple_uncovered(struct frame *f);
/* Text `index` of a list without rows, NULL for none. */
const char *page_apple_empty(struct frame *f, u32 index);
/* Select on a page without a row to choose, which goes back from some of them. */
void page_apple_select(struct frame *f);
/* Whether Apple's controller runs for a page now. */
int page_apple_runs(void);

/* search.c */
void page_search_closed(const struct frame *f);
/* Apple's search for the canvas in its place that shows. The iPod searches beside the
 * screen, and the canvas redraws as results come. RV_CONFLICT while another screen covers
 * it. */
struct search_row {
    const char *title, *subtitle; /* until the next search_row */
    uint8_t song;                 /* else an artist or an album */
};
int search_set(const char *text);
/* `searching` until all are found and in their order. */
int search_get(u32 *count, int *searching);
int search_row(u32 index, struct search_row *out);
/* Opens the list of the artist or the album, or plays the song. */
int search_select(u32 index);
/* What a held Select does on the row in Apple's Search. */
int search_hold(u32 index);

/* view.c */
/* What the canvas `f` in place of a screen left of its input. 1 when it did something. */
int page_view_input(struct frame *f, const struct input *in);
/* Frees the rows kept for canvases that are gone. */
void page_view_idle(void);

/* slider.c */
u32 page_slider_count(const struct frame *f);
u32 page_slider_position(const struct frame *f);
/* Moves the value. 0 when it stays. */
int page_slider_move(const struct frame *f, int steps);
const char *page_slider_label(const struct frame *f, u32 position);
void page_slider_select(struct frame *f);
/* Menu and Play of Volume Limit. 1 when the page takes the button. */
int page_slider_button(struct frame *f, const struct input *in);

/* text.c */
/* The page's id of an Apple screen of text. */
const char *page_text_id(void *controller);
/* Whether the page has all layouts of the screen. The buttons that turn them then do
 * nothing. */
int page_text_joined(void *controller);
/* The picture that belongs to the text, NULL for none. */
const void *page_text_picture(const struct frame *f);
u32 page_text_count(const struct frame *f);
void page_text_row(struct frame *f, u32 index, struct rv_page_row *out);
/* Reads the paragraphs of the layout its controller is on. */
void page_text_read(struct frame *f);
void page_text_free(struct frame *f);

/* notes.c */
/* Opens the menu with the links of the note. */
void page_note_menu(struct frame *f);
const char *page_note_link(const struct frame *f, u32 index);
void page_note_follow(struct frame *f, u32 chosen);
/* Frees the copy no page took. */
void page_note_drop(void);
/* Whether the notes service has its own methods and no copy waits for a page. */
int page_notes_idle(void);

/* pages.c */
/* The first draw has the characters of this text in the two fonts of rows. */
void page_want(const char *text);
void page_redraw(struct frame *f);
/* Draws the characters of a line that changes while the page is open. */
void page_build_glyphs(struct frame *f);
/* The extension that draws the pages, NULL for none. */
const Pkg *page_interface(void);
/* The canvas `id` of the package's main module, NULL without one that draws. */
const struct screen *page_canvas_of(const Pkg *p, const char *id);
/* The open page `f` shows `s` from now on. */
void page_turn_into(struct frame *f, const struct screen *s);
/* Whether the interface draws Apple's lists and questions, its pages of text and its
 * sliders. */
int page_draws_lists(void);
int page_draws_text(void);
int page_draws_sliders(void);
int page_bind_hooks(void);

/* rows.c */
/* A row of a menu or an indicator changed: the canvas that shows them redraws. */
void rows_changed(void);
int rows_idle(void);
/* The rows of `menu` that show now. `index` gets the place of row `item`, 0 for none. The
 * canvases of `p` redraw from then on when a row comes, goes or shows another value. */
u32 rows_count(const Pkg *p, enum rv_menu menu, u32 item, u32 *index);
int rows_read(const Pkg *p, enum rv_menu menu, u32 index, struct rv_menu_row *out);
/* What Select does on the row. */
int rows_select(u32 item);
/* The title of the menu, NULL for none. */
const char *rows_title(enum rv_menu menu);

/* drawn.c */
struct frame *page_drawn_frame(void);
void page_drawn_pass(void);
/* lists.c: the page of one of Apple's lists redraws when rows came or went. */
void page_list_pass(void);
/* replace.c: a screen in place of the radio's closes without a radio. */
void page_radio_pass(void);
/* Whether a pop to Apple's `screen` ends at it or at the page in its place. */
int page_on_stack(u32 screen);
int page_radio_connected(void); /* stock.c */
/* Whether there is a microphone or a voice memo. */
int page_memos_available(void);
const Pkg *page_drawn_drawer(void);
void page_drawn_forget_bitmaps(void);
/* All these screens are Apple's again. */
void page_drawn_give_up(void);
/* `controller` is about to open: a screen the interface draws comes without a slide. */
void page_drawn_opens(void *controller);
/* recording.c: `controller` just opened. */
void page_recording_opened(void *controller);

/* content.c */
void page_read_rows(struct frame *f);
u32 page_count(struct frame *f);
/* Brings the struct the interface reads up to date. */
void page_sync(struct frame *f);
/* 1 when the bar moved. */
int page_read_bar(struct frame *f);
