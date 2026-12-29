/* SPDX-License-Identifier: GPL-3.0-only */

/* An interface: one extension draws the screens the others declare, and those
 * of RepriseOS. It gives the core a canvas screen of its main module
 * (rv_interface_set). Each list, choice, slider, text page, dialog, progress
 * and status screen that opens from then on is a page: that canvas, drawn once
 * per open page. */

#ifndef RV_INTERFACE_H
#define RV_INTERFACE_H
#include "rv_api.h"

/* The kinds an interface draws, as bits of rv_interface_set's `kinds`. A
 * screen of any other kind opens in the stock look. */
#define RV_PAGE_BIT(screen_kind) (1u << (screen_kind))
enum {
    RV_PAGES_LISTS = 1 << RV_SCREEN_KIND_LIST | 1 << RV_SCREEN_KIND_DYNAMIC_LIST |
                     1 << RV_SCREEN_KIND_CHOICE | 1 << RV_SCREEN_KIND_MULTI_CHOICE,
    RV_PAGES_ALL = RV_PAGES_LISTS | 1 << RV_SCREEN_KIND_SLIDER | 1 << RV_SCREEN_KIND_TEXT |
                   1 << RV_SCREEN_KIND_DIALOG | 1 << RV_SCREEN_KIND_PROGRESS |
                   1 << RV_SCREEN_KIND_STATUS,
    /* Apple's lists, questions, ringing alarm, sliders and pages of text too, as pages of
     * kind RV_SCREEN_KIND_DYNAMIC_LIST, RV_SCREEN_KIND_DIALOG, RV_SCREEN_KIND_SLIDER and
     * RV_SCREEN_KIND_TEXT with the extension id "apple". Together with the first two.
     * Without one of the others its screens open in Apple's look. */
    RV_PAGES_STOCK = 1 << 30,
};

/* The largest `maximum` of a bar: `value` times a width in pixels fits an int. */
#define RV_PAGE_BAR_MAX 0x3fffff

/* A page as it is now, `ctx->arg` of the canvas's callbacks. One struct per
 * open page, valid until `released` returns. In `released` the page has no rows,
 * texts or picture any more. The core writes every field but `scroll_max` and
 * `data`. An interface can set `scroll` too. */
struct rv_page {
    const char *extension; /* the id of the extension the page belongs to, "reprise"
                              for one of RepriseOS, "apple" for one of Apple's */
    const char *screen;    /* the screen's id, NULL for one made from a setting. "list",
                              "question", "alarm", "about", "legal", "help",
                              "note", "empty", "contact", "event", "todo",
                              "brightness" or "volume-limit" for one of Apple's */
    uint16_t setting;      /* the setting's key on a choice, multi-choice or slider
                              page, else 0 */
    uint8_t kind;          /* rv_screen_kind */
    uint8_t menu;          /* 1 while the long-press menu or the links of a note are
                              open: `count`, `selected` and the rows are the menu's */
    uint32_t count;        /* rows, paragraphs, buttons or a slider's positions */
    uint32_t selected;     /* the highlighted one, or the slider's position. On a note
                              the paragraph a link led to */
    int32_t value;         /* a slider's position, or a bar's value */
    int32_t maximum;       /* the last position, or the bar's end, 0 for no bar. A bar
                              above RV_PAGE_BAR_MAX is scaled down with its value */
    int32_t scroll;        /* a text page: the pixels it is scrolled by. -1 when a link
                              of a note led to paragraph `selected`: the draw callback
                              sets the pixels that bring it to the top */
    int32_t scroll_max;    /* set by the draw callback: the end of `scroll` */
    void *data;            /* the interface's own, NULL when the page opens */
};

/* A row, paragraph, button or slider position. Set `size` before the call: the core
 * writes every other field. The texts stay valid until the
 * next rv_page_ call or until the callback returns. */
struct rv_page_row {
    uint32_t size;
    const char *label;     /* on a text page the paragraph, or the name of a value */
    const char *value;     /* "" for none. On a text page it can have several lines */
    const char *extension; /* the id of the extension the row belongs to */
    const char *id;        /* the row's id, NULL for none */
    uint8_t kind;          /* rv_row_kind on a list, else 0 */
    uint8_t opens;         /* 1 for RV_ROW_PUSH, for RV_DETAIL_BELOW_SUBMENU and for
                              one of Apple's rows without a value: the row leads to
                              another screen. 1 for a paragraph of a note with a link */
    uint8_t checked;       /* 1 for the chosen row of a choice */
    uint8_t status;        /* rv_row_status */
    uint8_t detail;        /* rv_detail: where `value` goes */
    uint8_t heading;       /* 1 for a paragraph that is a heading */
    uint8_t section;       /* 1 for a paragraph that starts a section, such as each group of
                              About. 0 for the first one of the page */
    uint8_t reserved[1];
};

enum rv_page_text {
    RV_PAGE_TEXT_TITLE,
    RV_PAGE_TEXT_CAPTION, /* what the preview pane says about the highlighted row */
    RV_PAGE_TEXT_EMPTY,   /* a list without rows */
    RV_PAGE_TEXT_MESSAGE, /* a dialog, progress or status page */
    RV_PAGE_TEXT_DETAIL,  /* of the same pages, or the second line of an empty list */
};

/* Draws the pages of `kinds` (RV_PAGE_BIT, or RV_PAGES_ALL) with the canvas
 * screen `screen` of the caller's main module. Open screens keep their look.
 * One extension at a time: RV_ALREADY_BOUND while another one draws them.
 *
 * RV_NOT_FOUND without such a canvas, RV_BAD_ARGUMENT for no or unknown kinds.
 * RV_DISK_ERROR when the core cannot save that the interface is on trial
 * (docs/interface.md, Trial start), RV_NO_MEMORY without memory for the trial.
 * Screens then keep the stock look.
 *
 * NULL for `screen` gives the pages up, from any callback: the open ones close,
 * and screens open in the stock look again. RV_CONFLICT while a dialog, a
 * progress or a status page is open, RV_NOT_FOUND when the caller draws none.
 *
 * The canvas's callbacks run with the interface's handle in ctx->self and the
 * page in ctx->arg, after the page's own. A page that closes in its own `opened`
 * brings only `released`. `input` comes first for every event but those a status
 * page takes itself. What it answers 0 to does what it does on the stock screen:
 * - the wheel moves the highlight, the slider or the text
 * - Select acts, on its release, and closes a slider
 * - a held Select opens the screen's long-press menu on the same page
 * - Select on a note opens a menu with its links on the same page
 * - Menu closes the menu or the page, and asks a progress page's `cancel`
 *
 * A screen opens in the stock look while the music library loads and without
 * memory for the page. */
int (rv_interface_set)(rv_extension_handle self, const char *screen, uint32_t kinds);

/* Row `index` of the page. RV_NOT_FOUND past the last one, RV_BAD_ARGUMENT for a
 * `size` below the struct's. */
int (rv_page_row)(const struct rv_page *page, uint32_t index, struct rv_page_row *row);
/* A text of the page, "" for none. It stays valid as a row's texts do. */
const char *(rv_page_text)(const struct rv_page *page, enum rv_page_text text);
/* The picture that belongs to the page now, for rv_gfx_bitmap: the icon of a
 * status page, the photo of a contact, or the one the preview pane shows for the
 * highlighted row. NULL for none. Valid until the callback returns: ask again in
 * every draw. */
const void *(rv_page_bitmap)(const struct rv_page *page);

/* What fills the iPod's disk, in bytes, as the bar of Settings > About shows it. */
struct rv_disk_usage {
    uint32_t size;
    uint32_t reserved;
    uint64_t total;
    uint64_t free;
    uint64_t audio;  /* songs, podcasts and audiobooks */
    uint64_t video;  /* movies, TV shows, music videos and rentals. Apple's bar shows music
                        videos as other */
    uint64_t photos; /* the pictures of Photos in the sizes the iPod shows */
    uint64_t other;
};
/* Set `size` before the call. The sizes are those of the last library load, `free` the
 * one the iPod read last. The first call after the start can read the disk: make it
 * outside a draw callback. RV_BAD_ARGUMENT for a small `size`, RV_NOT_READY before `ready`,
 * while the music library loads and in disk mode. UI task. */
int (rv_disk_usage_get)(struct rv_disk_usage *usage);

/* Does what choosing one of Apple's rows does: opens its screen over the one on
 * top, or steps the setting of a row with a value. `item` is one of the constants
 * of rv_menus.h for the Main menu, Music, Extras, Videos or Settings, or
 * RV_PHOTOS_SETTINGS. The row may be hidden there. RV_MAIN_SETTINGS opens Apple's
 * Settings and RV_MAIN_NOW_PLAYING the screen of the song that plays. Menu then
 * returns to the screen below.
 *
 * RV_NOT_FOUND for any other item, such as the number of an extension's row
 * (rv_menu_row_select opens that), for RV_MAIN_NOW_PLAYING while nothing plays, for
 * the radio while none is connected, for RV_MAIN_VOICE_MEMOS without a microphone and
 * without memos, and for Cover Flow, Artists, Albums, Songs, Genres, Composers,
 * Compilations, Audiobooks, Podcasts, Movies, TV Shows, Rentals and Music Videos
 * without such items.
 * RV_BAD_CONTEXT in a draw callback and in `covered` while another of these screens
 * opens. RV_NOT_READY while the music library loads, while the iPod is locked, over a
 * lock screen and before the first screen is open. */
int (rv_stock_screen_open)(rv_extension_handle self, uint32_t item);

/* The rows of one of Apple's menus, in the order of Apple's list: those shown now of
 * Apple, of RepriseOS and of extensions. `menu` is RV_MENU_MAIN, _MUSIC, _EXTRAS,
 * _SETTINGS, _VIDEOS or _PHOTOS. Set `size` before the call. Read from 0 up to
 * RV_NOT_FOUND. The texts stay valid until the next of these calls or until the
 * callback returns.
 *
 * All Photos and the albums of Photos are left out: RV_MAIN_PHOTOS opens that menu. A
 * row placed on a screen of another extension is a row of that screen.
 *
 * Works in a draw callback. From then on the caller's open canvases redraw when a row
 * appears, goes or shows another value. They do not for a value of Apple's rows that
 * rv_player_order_set or rv_stock_setting_set changed. RV_BAD_ARGUMENT for any other
 * menu. UI task. */
int (rv_menu_row)(rv_extension_handle self, enum rv_menu menu, uint32_t index,
                  struct rv_menu_row *row);
/* Does what Select does on a row that is shown: opens its screen over the one on top,
 * runs its action or steps its setting. `item` is that of the row (rv_menu_row), of
 * Apple or of an extension. An action gets Apple's Main menu in ctx->controller.
 *
 * RV_NOT_FOUND for a row that is not shown now: rv_stock_screen_open opens Apple's
 * hidden ones. For Apple's rows also RV_NOT_FOUND in the cases of rv_stock_screen_open.
 * RV_BAD_CONTEXT and RV_NOT_READY as there. UI task. */
int (rv_menu_row_select)(rv_extension_handle self, uint32_t item);

/* What an extension shows beside the shuffle icon of Now Playing. */
struct rv_indicator_info {
    uint32_t size;
    const char *text;      /* "" for none */
    const void *icon;      /* a coverage mask of at most 32x14 for rv_gfx_mask, NULL
                              for none and while the caller has no open canvas. Valid
                              until the callback returns */
    const char *extension; /* the id of its extension */
};
/* Indicator `index` of those shown now, in the order of Now Playing. Set `size`
 * before the call. Read from 0 up to RV_NOT_FOUND. The text stays valid as a row's
 * does. The caller's canvases redraw when an extension refreshes its indicators
 * (rv_ui_refresh). UI task. */
int (rv_indicator_get)(rv_extension_handle self, uint32_t index,
                       struct rv_indicator_info *info);

/* A control an extension adds to Now Playing (struct rv_control). */
struct rv_control_info {
    uint32_t size;
    uint32_t control; /* for rv_control_set and rv_control_open */
    const char *label;
    const char *values[3];
    uint32_t value_count;
    uint32_t value;   /* the one chosen now */
    const void *icon; /* as in rv_indicator_info */
    const char *extension;
    int page;         /* 1 for a page: no values, rv_control_open shows it */
};
/* Control `index` of those available now, in the order of Now Playing: the strips,
 * then the pages. Set `size` before the call. Read from 0 up to RV_NOT_FOUND. The texts
 * stay valid as a row's do.
 * The caller's canvases redraw when an extension refreshes its controls
 * (rv_ui_refresh). UI task. */
int (rv_control_get)(rv_extension_handle self, uint32_t index, struct rv_control_info *info);
/* Chooses `value` of a control, as the wheel does on Now Playing. `control` is that of
 * rv_control_info. RV_NOT_FOUND when it is not available now. UI task. */
int (rv_control_set)(rv_extension_handle self, uint32_t control, uint32_t value);
/* Opens a page over the caller's screen. The centre button goes on to the next page and
 * after the last back to the caller's screen, Menu goes back at once. RV_NOT_FOUND when
 * the page is not available now, else as rv_ui_push. UI task. */
int (rv_control_open)(rv_extension_handle self, uint32_t control);

/* Replaces one of Apple's screens, any of enum rv_stock_screen (rv_api.h) but
 * RV_STOCK_SCREEN_GAMES, which returns RV_BAD_ARGUMENT.
 *
 * Opens the extension's `screen` wherever Apple's would open: from a menu,
 * after a song starts and from another extension. NULL gives the screen back. The
 * screen gets no `arg`. In place of a list its ctx->selection stands for the rows, for
 * rv_media_list_get, rv_media_row, rv_media_row_select and rv_media_menu_open. Its
 * `count` and `get` answer for songs, episodes, audiobooks, movies, videos and the items
 * of a playlist, without the rows Save Playlist and Clear Playlist. For the chapters they
 * give the audiobook. For the other lists they return RV_UNSUPPORTED.
 *
 * Apple's screen opens when the extension's cannot: without memory, when its
 * module does not load, while the music library loads, for a list without a library
 * and over a lock screen.
 * Browse Album, Browse Artist, Browse Compilation and Start Genius open Apple's Music
 * menu and list below what they show. A screen that is open stays as it is.
 *
 * The Main menu takes a canvas of the main module. It opens at the start, and at
 * the next return to the Main menu when it is set later. Menu, rv_ui_pop and
 * rv_ui_close do not close it. NULL closes it. An extension that replaces it is
 * the interface and starts on trial (docs/interface.md, Trial start).
 *
 * Charging and the idle clock take a canvas of the main module. They open and close
 * without a slide. The iPod closes them (docs/interface.md).
 *
 * Call it from `setting_changed` or a later callback. RV_NOT_FOUND for a screen
 * the extension does not have, and for NULL when it does not replace this one.
 * RV_ALREADY_BOUND when another extension replaces it. RV_BAD_ARGUMENT for the Main
 * menu, charging or the idle clock when `screen` is no canvas of the main module.
 * RV_NO_MEMORY and RV_CONFLICT when the core cannot watch Apple's screens.
 * RV_DISK_ERROR for the Main menu when the core cannot save that the interface is on
 * trial. Apple's screen then stays. UI task. */
int (rv_stock_screen_replace)(rv_extension_handle self, enum rv_stock_screen which,
                              const char *screen);

/* Apple's search, for a canvas in place of RV_STOCK_SCREEN_SEARCH. The iPod searches beside
 * the screen. The canvas redraws as results come. Set `size` before a call that fills a
 * struct. RV_BAD_CONTEXT outside of such a canvas, RV_CONFLICT while another screen covers
 * it, RV_NOT_READY before the extension's `ready`. UI task. */
struct rv_search {
    uint32_t size;
    uint32_t count;    /* the rows found so far */
    uint8_t searching; /* 1 until all are found and in their order */
};
enum rv_search_kind {
    RV_SEARCH_KIND_ARTIST,
    RV_SEARCH_KIND_ALBUM,
    RV_SEARCH_KIND_SONG,
};
/* The texts stay until the next rv_search_row. Each ends after 159 bytes. */
struct rv_search_row {
    uint32_t size;
    const char *title;
    const char *subtitle; /* the artist of a song, else a count such as "8 Songs" */
    uint8_t kind;         /* rv_search_kind */
};
/* Starts a search for UTF-8 `text`. A row has every word of it. "" clears the rows.
 * RV_BAD_CONTEXT in a draw callback. */
int (rv_search_set)(rv_extension_handle self, const char *text);
int (rv_search_get)(struct rv_search *out);
/* A row can have another place in the next draw while `searching` is 1. */
int (rv_search_row)(uint32_t index, struct rv_search_row *out);
/* Opens the artist's or the album's list, or plays the song. Menu there returns to the
 * canvas, which keeps its rows. RV_BAD_CONTEXT in a draw callback. */
int (rv_search_select)(rv_extension_handle self, uint32_t index);

/* Apple's lock screens (rv_interface_lock_set). */
enum rv_lock_kind {
    RV_LOCK_KIND_IPOD,     /* the iPod is locked */
    RV_LOCK_KIND_CODE,     /* Extras > Screen Lock: sets a combination */
    RV_LOCK_KIND_QUESTION, /* Extras > Screen Lock: Lock or Reset */
    RV_LOCK_KIND_VOLUME,   /* the combination of the volume limit */
};
/* A kind in the `kinds` of rv_interface_lock_set. */
#define RV_LOCK_BIT(kind) (1u << (kind))
enum { RV_LOCKS_ALL = (1 << (RV_LOCK_KIND_VOLUME + 1)) - 1 };

enum rv_lock_step {
    RV_LOCK_STEP_LOCKED,  /* the padlock, before Select */
    RV_LOCK_STEP_ENTER,
    RV_LOCK_STEP_NEW,
    RV_LOCK_STEP_CONFIRM,
    RV_LOCK_STEP_WRONG,   /* for about a second */
    RV_LOCK_STEP_CHOOSE,  /* the question */
};

/* What a lock screen shows now, `ctx->arg` of the canvas's `draw`. */
struct rv_lock_screen {
    uint8_t kind;      /* rv_lock_kind */
    uint8_t step;      /* rv_lock_step */
    int8_t selected;   /* the digit 0 to 3, on the question 0 for Lock and 1 for Reset,
                          else -1 */
    uint8_t reserved;
    uint8_t digits[4]; /* 0 to 9 as chosen so far, 0 on a step without digits */
};

/* Draws Apple's lock screens of `kinds` (RV_LOCK_BIT, or RV_LOCKS_ALL) with the canvas
 * screen `screen` of the caller's main module. The caller draws the pages already
 * (rv_interface_set). Another call replaces the canvas and the kinds.
 *
 * Apple's code takes every button, checks the combination and unlocks the iPod. Of the
 * canvas only `draw` runs. It gets the whole screen, a struct rv_lock_screen as
 * `ctx->arg` and no controller. It runs again when the struct changes and after
 * rv_ui_invalidate. rv_cover_get loads no cover in it.
 *
 * Apple's picture shows while the interface is on trial and while a computer or the
 * loading of the music library has the iPod. It also stays on a lock screen that was open
 * before the first call.
 *
 * NULL for `screen` gives the lock screens back, as rv_interface_set with NULL does.
 * RV_NOT_FOUND for a caller that does not draw the pages or without such a canvas,
 * RV_BAD_ARGUMENT for no or unknown kinds, RV_NO_MEMORY without memory for the layouts,
 * RV_BAD_CONTEXT in a draw, RV_NOT_READY before the extension's `ready`,
 * RV_CONFLICT when RepriseOS cannot follow Apple's screens. UI task. */
int (rv_interface_lock_set)(rv_extension_handle self, const char *screen, uint32_t kinds);

/* Apple's screens of a Voice Memos recording (rv_interface_recording_set). */
enum rv_recording_step {
    RV_RECORDING_STEP_RECORDING, /* the recording */
    RV_RECORDING_STEP_PAUSED,    /* the menu of a paused recording */
};
/* A step in the `steps` of rv_interface_recording_set. */
#define RV_RECORDING_BIT(step) (1u << (step))
enum { RV_RECORDINGS_ALL = (1 << (RV_RECORDING_STEP_PAUSED + 1)) - 1 };

#define RV_RECORDING_ROWS 3

/* What the screen shows now, `ctx->arg` of the canvas's `draw`. The texts stay valid until
 * `draw` returns. */
struct rv_recording_screen {
    uint8_t step;         /* rv_recording_step */
    uint8_t paused;       /* 1 while nothing is recorded. A full disk also pauses
                             RV_RECORDING_STEP_RECORDING */
    uint8_t high_quality; /* 1 for High, 0 for Low */
    int8_t selected;      /* the highlighted row of RV_RECORDING_STEP_PAUSED, else -1 */
    uint32_t seconds;     /* recorded so far */
    const char *name;     /* such as "Memo 3", in the iPod's language */
    const char *rows[RV_RECORDING_ROWS]; /* Resume, Stop and Save, Delete in the iPod's
                                          * language, of RV_RECORDING_STEP_PAUSED only */
};

/* Draws Apple's screens of a recording, those of `steps` (RV_RECORDING_BIT, or
 * RV_RECORDINGS_ALL), with the canvas screen `screen` of the caller's main module. The
 * caller draws the pages already (rv_interface_set). Another call replaces the canvas and
 * the steps.
 *
 * Of the canvas only `draw` and `input` run. Both get a struct rv_recording_screen as
 * `ctx->arg` and no controller. `draw` gets the whole screen. It runs again when the struct
 * changes and after rv_ui_invalidate. rv_cover_get loads no cover in it.
 *
 * `input` gets the buttons of RV_RECORDING_STEP_RECORDING and controls the recording with
 * rv_recording_pause, rv_recording_save and rv_recording_delete. Apple's code gets the
 * buttons it leaves: Menu and Play pause and open RV_RECORDING_STEP_PAUSED, a held Menu
 * saves and opens the Main menu. A Menu held for longer does this in any case. Apple's code
 * takes every button of RV_RECORDING_STEP_PAUSED.
 *
 * A crash in the canvas loses the recording. Test it on one you do not need: the trial of
 * an interface can end before its first recording.
 *
 * Apple's picture shows while the interface is on trial and while a computer or the
 * loading of the music library has the iPod. The recording goes on.
 *
 * NULL for `screen` gives the screens back, as rv_interface_set with NULL does.
 * RV_BAD_ARGUMENT for no or unknown steps, RV_NOT_FOUND for a caller that does not draw the
 * pages or without such a canvas, RV_NO_MEMORY without memory for the layouts,
 * RV_BAD_CONTEXT in a draw, RV_NOT_READY before the extension's `ready`, RV_CONFLICT when
 * RepriseOS cannot follow Apple's screens. UI task. */
int (rv_interface_recording_set)(rv_extension_handle self, const char *screen,
                                 uint32_t steps);

/* The calls below are for the extension that draws the pages. They return RV_NOT_FOUND for
 * any other caller and RV_BAD_CONTEXT in a draw. UI task. */

/* Starts a recording and opens its screen, with the list of Voice Memos below it. Music and
 * the radio stop. RV_NOT_FOUND without a microphone, RV_CONFLICT during a recording and
 * while the backlight is off, RV_NOT_READY while a screen closes, RV_NO_MEMORY when it did
 * not start. With a full disk Apple's question is open then. The errors of
 * rv_stock_screen_open come too. */
int (rv_recording_start)(rv_extension_handle self);

/* The three below control the recording whose screen is in front. They return RV_NOT_FOUND
 * without one, before the recording runs and on RV_RECORDING_STEP_PAUSED.
 *
 * Pauses, or goes on for 0 in `on`. The recording screen stays. RV_OK also when nothing
 * changes, RV_CONFLICT when it cannot go on without a microphone, RV_NOT_FOUND also without
 * a canvas for RV_RECORDING_STEP_RECORDING. */
int (rv_recording_pause)(rv_extension_handle self, int on);
/* Saves the recording and closes its screen. The list of Voice Memos is in front then. A
 * recording shorter than a second is deleted. */
int (rv_recording_save)(rv_extension_handle self);
/* Deletes the recording and closes its screen. It asks nothing. */
int (rv_recording_delete)(rv_extension_handle self);

#endif
