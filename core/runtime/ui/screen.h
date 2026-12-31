/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "runtime/internal.h"
#include "bitmaps.h"
#include "rv_api.h"

struct context {
    Pkg *self;
    void *controller, *arg;
    const struct rv_media_selection *selection;
    int32_t row;
    void *list;
    u32 leaving; /* from `closed` on */
    const void *data; /* the row's own, in its callbacks */
};

/* Texts are ids into the owner's pool (text.c); the _text callbacks beside
 * them give the text as it is now. */
struct row {
    uint16_t label;
    uint8_t kind, reserved;
    uint16_t key, reserved2;

    union {
        const char *screen;
        u32 stock;
    };

    void (*action)(const struct context *);
    const char *(*text)(const struct context *);
    const char *id;
    const void *data;
};

/* What a callback of row `r` gets. */
static inline struct context rvx_row_context(const struct context *ctx,
                                             const struct row *r)
{
    struct context own = *ctx;
    own.data = r->data;
    return own;
}

struct context_row {
    struct row row;
    int (*available)(const struct context *);
};
struct bitmap;

struct pane {
    uint16_t label, reserved;
    const struct bitmap *bitmap;
    const char *(*text)(const struct context *);
    const struct bitmap *(*image)(const struct context *);
    uint8_t plain;
    uint16_t caption;
};

struct pane_extra {
    uint16_t line, number;
    const char *(*line_text)(const struct context *);
    const char *(*number_text)(const struct context *);
    const struct bitmap *badge;
    const struct bitmap *(*image)(const struct context *);
};

struct menu_entry {
    u32 menus, after;
    uint16_t shown, reserved;
    struct row row;
    const struct pane *pane;
    const struct pane_extra *extra;
    int (*available)(const struct context *);
    uint8_t preview, reserved2[3];
    const char *host, *host_screen, *host_after;
};

struct input {
    uint8_t kind, button;
    int16_t delta, motion;
    uint8_t touched, reserved;
};

struct rect {
    int16_t x, y, w, h;
};

struct bitmap {
    const char *name;
};

struct background {
    uint8_t kind, role, reserved[2];
    const struct bitmap *bitmap;
};

struct screen {
    const char *id;
    uint16_t title;
    uint8_t kind, layout, transition, reserved[3];
    const char *(*title_text)(const struct context *);

    union {
        struct {
            const struct row *rows;
            u32 count;
            const struct pane *panes;
            int (*available)(const struct context *, u32);
        } list;

        struct {
            uint16_t key, reserved;
            const uint16_t *labels;
            u32 count;
        } choice;

        struct {
            const uint16_t *lines;
            u32 count;
            const char *(*line_text)(const struct context *, u32);
        } text;

        struct {
            void (*draw)(const struct context *, int, int);
            int (*input)(const struct context *, const struct input *);
            const struct background *background;
            uint8_t full_screen, wheel_motion, menu_long_press, fixed_top;
            uint16_t tick_ms;
            uint8_t fixed_bottom, keep_awake; /* rv_keep_awake */
            void (*covered)(const struct context *), (*uncovered)(const struct context *);
            void (*tick)(const struct context *, u32);
        } canvas;

        struct {
            u32 (*count)(const struct context *);
            const char *(*row)(const struct context *, u32, const char **);
            int (*select)(const struct context *, u32);
            u32 (*initial)(const struct context *);
            uint8_t detail;
            int (*status)(const struct context *, u32);
            uint16_t empty;
        } dynamic;

        struct {
            uint8_t screen;
        } stock;

        struct {
            uint16_t message, detail;
            const uint16_t *buttons;
            uint8_t count, initial, reserved[2];
            const char *(*message_text)(const struct context *);
            const char *(*detail_text)(const struct context *);
            int (*chosen)(const struct context *, u32);
        } dialog;

        struct {
            uint16_t message, detail;
            const char *(*message_text)(const struct context *);
            const char *(*detail_text)(const struct context *);
            void (*bar)(const struct context *, u32 *, u32 *);
            int (*cancel)(const struct context *);
            uint8_t keep_awake; /* rv_keep_awake */
        } progress;

        struct {
            uint16_t message, detail;
            const char *(*message_text)(const struct context *);
            const char *(*detail_text)(const struct context *);
            void (*bar)(const struct context *, u32 *, u32 *);
            int (*input)(const struct context *, const struct input *);
            uint32_t stock_icon;
            uint8_t keep_awake; /* rv_keep_awake */
        } status;
    };

    uint16_t caption, reserved2;
    const char *(*caption_text)(const struct context *);
    const struct bitmap *bitmap;
    void (*opened)(const struct context *), (*closed)(const struct context *);
    void (*released)(const struct context *);
    void (*settled)(const struct context *);
    const struct context_row *context_rows;
    u32 context_count;
    const struct rv_move *move;
    int (*transition_over)(const struct context *, const char *below, struct rv_move *);
    int (*prepare)(const struct context *);
};

struct rvx_page;
struct frame {
    struct frame *parent;
    struct context ctx;
    const struct screen *screen;
    /* A drawn page (pages.h): its declaration, with `screen` the canvas below,
     * the library's record of `room` bytes and the interface. Else all zero. */
    const struct screen *page;
    struct rvx_page *drawn;
    Pkg *drawer;
    u32 room;
    struct screen setting_screen;
    u32 selected, module;
    u32 pass; /* rvx_ui_pass when the controller was destroyed */
    u32 reveal_layout; /* full layout after a reveal, zero for an ordinary push */
    struct rv_media_selection selection; /* with its item, ctx.selection */
    u32 media_item[6];
    struct core_screen *native;
    char (*context_actions)[11];
    union {
        int32_t range[3]; /* of a slider */
        u32 focus_key;    /* of a canvas in place of one of Apple's: its row, 0 for not
                             known */
    };
    void *view; /* the canvas's view below the title bar */
    struct cached_bitmap *bitmaps;
    uintptr_t *stock_methods;
    const uintptr_t *native_methods;
    int split;
    uint8_t push_wait;      /* outstanding push milestones for a slider or canvas */
    uint8_t leaving;        /* popped: its controller is deactivated until destroyed */
    uint8_t select_pending; /* ui_select while covered: `selected` on the next show */
    uint8_t pop_pending;    /* ui_pop while covered: pops once on top again */
    uint8_t bar_layout;     /* a progress screen on its bar layout */
    uint8_t retiring;       /* closing: grace ticks left before it is freed */
    uint8_t opened;         /* `opened` ran and `closed` did not */
    uint8_t released;       /* `released` ran: the frame answers nothing more */
    uint8_t settled;        /* a canvas whose open transition ended */
    uint8_t covered;        /* a canvas another screen covers */
    uint8_t reads_rows;     /* a canvas that read rows of Apple's menus or indicators */
    uint8_t transition;     /* a canvas's rv_transition, chosen at its push */
    uint16_t tick_ms;       /* a canvas's, until rv_ui_tick_set */
    uint16_t control;       /* a page of Now Playing (struct rv_control): its place + 1 */
    struct rv_move move;    /* of `transition`, over another canvas */
    uint8_t stock_look;     /* never a drawn page */
    uint8_t stock_above;    /* a screen that opened Apple's screen above it: */
    uint8_t menu_kept;      /* the page took the held Menu */
    uint8_t root;           /* stands in for the Main menu: nothing closes it */
    /* A screen that opened in place of Apple's: the id of Apple's, and its
     * controller, which never shows. */
    u32 stock_screen;
    void *stock_controller;
};
/* `stock_above`: by which menu's row, or rv_photo_slideshow_open. */
enum { STOCK_SETTING = 1, STOCK_MAIN, STOCK_SLIDESHOW };
extern struct frame *rvx_top;
/* Apple's screen the next frame opens in place of. While `opening`, a pop waits
 * for the message loop: the push can come from a controller that a pop frees. */
extern struct rvx_stand_in {
    void *controller;
    u32 screen;
    uint8_t opening;
} rvx_stand_in;
/* Frames whose controller was destroyed, newest first through `parent`, kept
 * until rvx_retire_frames frees them. */
extern struct frame *rvx_closing;
/* The canvas frame whose draw callback runs, NULL outside it. */
extern struct frame *rvx_drawing;
/* rv_gfx_stock_text for the stock text view with the id `view`: a theme gives some
 * views a colour of their own. */
rv_color rvx_stock_view_text(rv_color, u32 view);
/* Redraws `rect` {top, left, bottom, right} of the root. From a draw callback
 * the rectangle waits for rvx_canvas_drawn. */
void rvx_invalidate(const int32_t *rect);
/* On the UI task between two frames. */
void rvx_canvas_drawn(void);
/* Counts those calls: what one pop destroys has the same count. */
extern u32 rvx_ui_pass;
/* Redraws canvas `f`, which shows. */
void rvx_canvas_redraw(struct frame *f);
/* The list behind a canvas's rv_media_menu_ and rv_media_row_select calls
 * (libraries/medialist), NULL without one: its context menu is over `frame`.
 * `opening` while Apple builds the menu for `row`. */
struct rvx_media_list {
    void *controller;
    struct frame *frame;
    int32_t row;
    uint8_t opening;
};
extern struct rvx_media_list rvx_media_list;
struct rvx_media_list_calls {
    /* An event of the canvas: 1 when it was a row of the list's menu. */
    int (*chosen)(struct frame *, void *event);
    /* One grace tick; returns whether a list still waits for one. */
    int (*tick)(void);
    /* The rows of Apple's `controller`, a list (enum rv_media_list) that a screen
     * opens in place of. 0 for a list without a library. */
    int (*replaced)(u32 list, void *controller, struct rv_media_selection *out);
    /* Whether `controller` is the list of an open canvas. */
    int (*holds)(const void *controller);
    /* The screen in place of the list `controller` closed or never opened. */
    void (*closed)(const void *controller);
    /* rv_media_list_get, rv_media_row and rv_media_row_select, for the pages library. */
    int (*info)(const struct rv_media_selection *, struct rv_media_list_info *);
    int (*row)(const struct rv_media_selection *, u32 index, struct rv_media_row *);
    int (*select)(rv_extension_handle, const struct rv_media_selection *, u32 index);
    /* rv_media_menu_prepare, _row and _row_select. `menu_rows` counts the rows of the menu
     * that is ready for canvas `f`, 0 for none. `menu_close` forgets it. */
    int (*menu_prepare)(rv_extension_handle, const struct rv_media_selection *,
                        u32 index);
    int (*menu_row)(rv_extension_handle, u32 index, struct rv_menu_row *);
    int (*menu_select)(rv_extension_handle, u32 index);
    u32 (*menu_rows)(const struct frame *f);
    void (*menu_close)(void);
};
const struct rvx_media_list_calls *rvx_media_list_library(void);
/* Loads it for `p`, whose modules need not import from it. */
int rvx_media_list_need(Pkg *p);
/* Loads the library moves for `p` when one of `screens` can open with a move that
 * Apple's slide does not have. Without it the screen slides. */
void rvx_moves_need(Pkg *p, const struct screen *screens, u32 count);
/* One grace tick for the closing frames: frees those whose ticks ran out and
 * releases a screen module that no open or closing frame shows. Returns
 * whether any is left. */
int rvx_retire_frames(void);
/* Arms the grace timer that retires closing frames and stopped extension
 * timers. */
void rvx_retire_later(void);
/* Whether an open or closing frame shows a screen of the module. */
int rvx_module_open(const Pkg *, u32 module);
extern void *rvx_bank;
/* NavigatorAction_PopToScreen filter: a pop to the Settings menu ends on the
 * newest open list holding a moved Settings row, or on the canvas that opened
 * the page. */
void rvx_register_controller(void);
struct frame *rvx_shown(void);
u32 rvx_screen_id(void *controller);
/* Binds the check of the row Apple's equalizer page previews (stock_rows.c). */
void rvx_guard_previews(void);

/* The screen's height and the title bar's across its top, which a canvas's
 * drawing starts below. */
enum { RVX_SCREEN_WIDTH = 320, RVX_SCREEN_HEIGHT = 240, RVX_TITLE_BAR = 20 };
/* Makes `context`, bound to the canvas view, the one the rv_gfx_ exports draw
 * into, with `bounds` {top, left, bottom, right} as the canvas origin;
 * rvx_end_draw leaves them drawing nothing. */
void rvx_begin_draw(void *context, const int32_t *bounds);
void rvx_end_draw(void);
/* Paints the background rvx_drawing's screen declares over the view bound by
 * rvx_begin_draw, whose top lies `screen_y` px below the screen's. */
void rvx_paint_background(int screen_y);
/* The text pages' font draws only the characters built into its strikes.
 * Apple's preload builds the characters of the stock strings and the text
 * pools. rvx_text_glyphs returns the font's set of wanted characters, or NULL
 * when the font draws every character. A page's texts go into it with
 * BitSet_AddUtf8. rvx_build_text_glyphs then builds the characters no strike
 * holds yet as one more strike, and FontCache_BuildAllGlyphs builds those the
 * font sends to its fallback fonts. The build deletes the set, so get it again
 * before adding. Apple's next preload frees every strike but the permanent
 * ones once the font holds ten or more. */
void *rvx_text_glyphs(void);
/* The same for a font of rv_font. rvx_build_text_glyphs builds all three. */
void *rvx_font_glyphs(unsigned index);
void rvx_build_text_glyphs(void);
/* How often a build of Apple's may have freed characters (font_lock.c). */
extern u32 rvx_strikes_freed;
/* Asks a font of rv_font for the characters of a text (glyphs.c). UI task. */
void rvx_want_glyphs(unsigned font, const char *text);
/* Builds those that were asked for, 1 when there were any. They wait for the end of
 * Apple's preload. Not in a draw. */
int rvx_build_wanted_glyphs(void);
int rvx_prepare_native(struct frame *, u32 *screen, u32 *layout);
int rvx_native_property(u32, u32, uintptr_t *);
/* The open or closing frame whose screen owns resource `id`, else NULL. */
struct frame *rvx_owner_of(u32 id);
int rvx_dialog_valid(const struct screen *);
void rvx_dialog_attach(struct frame *);
void rvx_follow_bar(struct frame *);
/* Whether progress.c's timer serves a screen of this declaration. */
int rvx_progress_ticks(const struct screen *);
void rvx_progress_attach(struct frame *);
/* Opens a screen of the runtime's own, with no package as its owner, over
 * `controller` or the top screen when NULL. With `stock_look` no interface
 * draws it. */
int rvx_open_core(const struct screen *, void *arg, void *controller, int stock_look);
int rvx_native_action(void *, const char *, u32);
void rvx_native_refresh(struct frame *);
int32_t rvx_highlighted(const struct frame *);
/* Highlights row `row`, clamped to the rows there are, of the screen on top. */
void rvx_highlight(struct frame *, u32 row);
/* Builds the characters of text page `f`'s paragraphs into the text font
 * (rvx_text_glyphs), before the page draws them. */
void rvx_native_build_glyphs(struct frame *f);
/* Tells the views bound to Settings model property `id` to read it again. */
void rvx_native_notify(u32 id);
u32 rvx_row_count(struct frame *);
const char *rvx_setting_label(Pkg *, uint16_t);
/* What a pane with caption_setting shows: rvx_setting_label, or the value's
 * caption when the setting has captions. */
const char *rvx_setting_caption(Pkg *, uint16_t);
/* The text of value `value` of setting `s` of the package: its label_text or,
 * with `caption`, caption_text answer, else with `caption` its caption when it
 * has one, else its label. A range without an answer gives the number, valid until
 * the next call. For any other setting `value` is below label_count. */
const char *rvx_value_text(Pkg *, const struct rvx_setting *s, int32_t value, int caption);
int rvx_is_range(const struct rvx_setting *s);
/* The positions of a slider over setting `s`: the steps of a range or the labels. 0
 * without a setting. */
u32 rvx_positions(const struct rvx_setting *s);
/* The value at `position` of a slider over `s`, and the position of the value shown. */
int32_t rvx_position_value(const struct rvx_setting *s, u32 position);
u32 rvx_shown_position(Pkg *, const struct rvx_setting *s);
/* Whether setting `s` of the package shows value `value`: its `available`,
 * 1 without one or for a NULL setting. */
int rvx_value_shown(Pkg *, const struct rvx_setting *s, int32_t value);
/* The value a labelled setting's rows show: the fallback for a value without
 * a label or one `available` hides (a slider hides none), the first shown
 * value when the fallback is hidden too. A range's value within its ends. A
 * multi-choice or unlabelled setting's value as stored. */
int32_t rvx_shown_value(Pkg *, uint16_t);
/* 1 while a setting of the package waits for a write. */
int rvx_settings_dirty(const Pkg *);
/* The choice of row `row` of a choice or multi-choice screen, which is the
 * row's index unless its setting's `available` hides choices before it; the
 * choice count past the last shown one. */
u32 rvx_choice_of_row(const struct frame *, u32 row);
/* The row of choice `value` on a choice screen, -1 when hidden. */
int32_t rvx_row_of_choice(const struct frame *, int32_t value);
const char *rvx_pane_caption(const struct pane *, Pkg *, const struct context *);
const char *rvx_entry_label(const struct menu_entry *, Pkg *);
const void *rvx_frame_bitmap(struct frame *, const struct bitmap *, u32 *size);
/* `bitmap` of `owner` from `list`, decoded into it when it is new. */
const void *rvx_cached_bitmap(Pkg *owner, struct cached_bitmap **list,
                              const struct bitmap *bitmap, u32 *size);
void rvx_clear_cached_bitmaps(struct cached_bitmap **list);
/* Drops the entries of pictures that did not load. */
void rvx_forget_missing_bitmaps(struct cached_bitmap **list);
/* `bitmap` for the canvas that draws: the pages of an interface share theirs. */
const void *rvx_drawn_bitmap(const struct bitmap *bitmap, u32 *size);
/* The pictures an interface draws its pages with, kept once for all pages. */
extern struct cached_bitmap *rvx_interface_bitmaps;
/* The icon of status screen `f`, NULL for none. */
const void *rvx_status_icon(struct frame *f);
/* The text of choice `index` of a choice, multi-choice or slider screen, or
 * with `caption` its caption. */
const char *rvx_choice_text(const struct frame *, u32 index, int caption);
/* Paragraph `index` of a text page. */
const char *rvx_paragraph_text(struct frame *, u32 index);
/* Moves slider `f` by `steps`; 1 when the value changed. */
int rvx_slide(struct frame *f, int steps);
/* The controller on top of the navigation stack. */
void *rvx_top_controller(void);
/* Opens screen `id` of `p`, a core overlay's for NULL. */
int rvx_open(Pkg *p, const char *id, void *arg, void *controller);
int rvx_push(Pkg *, const char *, void *);
/* 1 when the last push failed after its `prepare` returned OK. */
extern uint8_t rvx_push_released;
/* The runtime's own rows (info.c), owned by no package; their screens are
 * core overlays (overlay.c). */
extern const struct menu_entry rvx_core_entries[];
extern const u32 rvx_core_entry_count;
void rvx_pop(Pkg *);
int rvx_close(Pkg *, const char *);
int rvx_is_top(const Pkg *, const char *id);
void rvx_pop_frame(struct frame *);
/* Closes `f` from a timer, in no callback. */
void rvx_pop_later(struct frame *);
void rvx_select(Pkg *, const char *, u32);
struct rv_look;
int rvx_look(Pkg *, const struct rv_look *);
rv_color rvx_role_color(uint8_t role); /* what rv_gfx_color gives */
int rvx_provider(Pkg *, const void *);
/* Runs a row's selection. `pane` is the pane that shows the row, NULL for
 * none: a screen generated for a setting row shows its picture. */
int rvx_act(const struct context *, const struct row *, const struct pane *pane);
extern const struct context *rvx_origin;
const struct rvx_setting *rvx_declaration(Pkg *, uint16_t);

void rvx_refresh_pane(Pkg *);
/* After a language switch: the row labels the runtime copied into resources
 * (menus.c), and the labels of every built long-press menu (native_screens.c). */
void rvx_menus_relabel(void);
void rvx_screens_relabel(void);
void rvx_clear_bitmaps(struct frame *);
/* After a theme change: the bitmaps a list or choice screen shows, decoded
 * again in place (bitmaps.h). */
void rvx_renew_bitmaps(struct frame *);
void rvx_theme_changed(void);
