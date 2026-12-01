/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "internal.h"

struct context {
    Pkg *self;
    void *controller, *arg;
    const void *item;
    int32_t row;
    void *list;
};

struct row {
    const char *label;
    uint8_t kind, reserved;
    uint16_t key;

    union {
        const char *screen;
        u32 stock;
    };

    void (*action)(const struct context *);
    const char *(*text)(const struct context *);
    const char *id;
};

struct context_row {
    struct row row;
    int (*available)(const struct context *);
};
struct bitmap;

struct pane {
    const char *label;
    const struct bitmap *bitmap;
    const char *(*text)(const struct context *);
    const struct bitmap *(*image)(const struct context *);
    uint8_t plain;
    uint16_t caption;
};

struct pane_extra {
    const char *line;
    const char *(*line_text)(const struct context *);
    const char *number;
    const char *(*number_text)(const struct context *);
    const struct bitmap *badge;
    const struct bitmap *(*image)(const struct context *);
};

struct menu_entry {
    uint16_t menus, shown;
    u32 after;
    struct row row;
    const struct pane *pane;
    const struct pane_extra *extra;
    int (*available)(const struct context *);
    uint8_t preview;
    const char *host, *host_screen, *host_after;
};

struct input {
    uint8_t kind, button;
    int16_t delta;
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

struct graphics {
    u32 size;
    u32 (*color)(uint8_t);
    void (*fill)(const struct rect *, u32);
    void (*text)(int, int, uint8_t, u32, const char *);
    int (*measure)(uint8_t, const char *), (*line_height)(uint8_t);
    void (*bitmap)(int, int, const struct bitmap *), (*bmap)(int, int, const void *);
    int (*paragraph)(int, int, int, uint8_t, u32, const char *, u32);
    void (*row)(int, int, const char *, const char *, int);
    void (*rows)(int, int, const void *, int, u32),
        (*blend)(int, int, const void *, int, uint8_t);
    void (*tile)(int, int, int, const void *);
    void (*card)(int, const char *, const char *, const struct bitmap *);
    void (*text_in)(const struct rect *, uint8_t, u32, const char *, int8_t);
    u32 (*mix)(u32, u32, uint8_t);
    const struct rect *(*clip)(void);
    void (*bar)(const struct rect *);
};

struct screen {
    const char *id, *title;
    uint8_t kind, layout, transition, reserved;

    union {
        struct {
            const struct row *rows;
            u32 count;
            const struct pane *panes;
            int (*available)(const struct context *, u32);
        } list;

        struct {
            uint16_t key, reserved;
            const char *const *labels;
            u32 count;
        } choice;

        struct {
            const char *const *lines;
            u32 count;
        } text;

        struct {
            void (*draw)(const struct context *, const struct graphics *, int, int);
            int (*input)(const struct context *, const struct input *);
            const struct background *background;
        } canvas;

        struct {
            u32 (*count)(const struct context *);
            const char *(*row)(const struct context *, u32, const char **);
            int (*select)(const struct context *, u32);
            u32 (*initial)(const struct context *);
            uint8_t detail;
            int (*status)(const struct context *, u32);
            const char *empty;
        } dynamic;

        struct {
            uint8_t screen;
        } stock;

        struct {
            const char *message, *detail;
            const char *const *buttons;
            uint8_t count, initial;
            int (*chosen)(const struct context *, u32);
        } dialog;

        struct {
            const char *message, *detail;
            void (*bar)(const struct context *, u32 *, u32 *);
            int (*cancel)(const struct context *);
        } progress;
    };

    const char *caption;
    const struct bitmap *bitmap;
    void (*opened)(const struct context *), (*closed)(const struct context *);
    void (*settled)(const struct context *);
    const struct context_row *context_rows;
    u32 context_count;
};

struct frame {
    struct frame *parent;
    struct context ctx;
    const struct screen *screen;
    struct screen setting_screen;
    u32 selected, module;
    u32 media_item[6];
    struct core_screen *native;
    char (*context_actions)[11];
    int32_t range[3];
    void *view, *strip; /* the canvas's views: below the title bar, behind it */
    struct cached_bitmap *bitmaps;
    uintptr_t *stock_methods;
    const uintptr_t *native_methods;
    int split;
    uint8_t leaving; /* popped: its controller is deactivated until destroyed */
    int16_t style;   /* the canvas layout's enter style it opened with, -1: its own */
    uint8_t reveal;  /* opened over a menu as Cover Flow opens */
    uint8_t select_pending; /* ui_select while covered: `selected` on the next show */
    uint8_t bar_layout;     /* a progress screen on its bar layout */
    uint8_t retiring;       /* closing: grace ticks left before it is freed */
};
extern struct frame *rvx_top;
/* Frames whose controller was destroyed, newest first through `parent`, kept
 * until rvx_retire_frames frees them. */
extern struct frame *rvx_closing;
/* The canvas frame whose draw callback runs, NULL outside it. */
extern struct frame *rvx_drawing;
/* The canvas frame the shared canvas title belongs to: the newest open canvas
 * not being popped, else the canvas sliding out; NULL for none. */
struct frame *rvx_canvas_frame(void);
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
 * newest open list holding a moved Settings row. */
u32 rvx_pop_to_screen(u32 screen, u32 push_history, u32 skip_history, const void *next);
extern const struct graphics rvx_graphics;
void rvx_register_controller(void);
struct frame *rvx_shown(void);

/* The screen's height and the title bar's across its top, which a canvas's
 * drawing starts below. */
enum { RVX_SCREEN_HEIGHT = 240, RVX_TITLE_BAR = 20 };
void rvx_begin_draw(void *context, const int32_t *bounds);
/* Paints the background rvx_drawing's screen declares over the view bound by
 * rvx_begin_draw, whose top lies `screen_y` px below the screen's. */
void rvx_paint_background(int screen_y);
int rvx_prepare_native(struct frame *, u32 *screen, u32 *layout);
/* The shared canvas screen and its layout; 0 when it cannot be built. */
int rvx_prepare_canvas(u32 *screen, u32 *layout);
/* The property the canvas screen's title is bound to, 0 until it is built. */
u32 rvx_canvas_title(void);
int rvx_native_property(u32, u32, uintptr_t *);
int rvx_dialog_valid(const struct screen *);
void rvx_dialog_attach(struct frame *);
void rvx_progress_attach(struct frame *);
/* Opens a screen of the runtime's own, with no package as its owner, over
 * `controller` or the top screen when NULL. */
int rvx_open_core(const struct screen *, void *arg, void *controller);
int rvx_native_action(void *, const char *, u32);
void rvx_native_refresh(struct frame *);
/* Tells the views bound to Settings model property `id` to read it again. */
void rvx_native_notify(u32 id);
u32 rvx_row_count(struct frame *);
const char *rvx_setting_label(Pkg *, uint16_t);
/* What a pane with caption_setting shows: rvx_setting_label, or the value's
 * caption when the setting has captions. */
const char *rvx_setting_caption(Pkg *, uint16_t);
/* The text of value `value` of setting `s` of the package: its label_text or,
 * with `caption`, caption_text answer, else with `caption` its caption when it
 * has one, else its label. `value` is below label_count. */
const char *rvx_value_text(Pkg *, const struct rvx_setting *s, u32 value, int caption);
/* Whether setting `s` of the package shows value `value`: its `available`,
 * 1 without one or for a NULL setting. */
int rvx_value_shown(Pkg *, const struct rvx_setting *s, u32 value);
/* The value a labelled setting's rows show: the fallback for a value without
 * a label or one `available` hides (a slider hides none), the first shown
 * value when the fallback is hidden too. A multi-choice or unlabelled
 * setting's value as stored. */
int32_t rvx_shown_value(Pkg *, uint16_t);
/* The choice of row `row` of a choice or multi-choice screen, which is the
 * row's index unless its setting's `available` hides choices before it; the
 * choice count past the last shown one. */
u32 rvx_choice_of_row(const struct frame *, u32 row);
/* The row of choice `value` on a choice screen, -1 when hidden. */
int32_t rvx_row_of_choice(const struct frame *, int32_t value);
const char *rvx_pane_caption(const struct pane *, Pkg *, const struct context *);
const char *rvx_entry_label(const struct menu_entry *, Pkg *);
const void *rvx_frame_bitmap(struct frame *, const struct bitmap *, u32 *size);
int rvx_is_pane_icon(const u32 *image, u32 bytes);
int rvx_push(Pkg *, const char *, void *);
/* The runtime's own screens and rows (info.c), owned by no package. */
extern const struct screen rvx_core_screens[];
extern const u32 rvx_core_screen_count;
extern const struct menu_entry rvx_core_entries[];
extern const u32 rvx_core_entry_count;
void rvx_pop(Pkg *);
void rvx_select(Pkg *, const char *, u32);
int rvx_colors(Pkg *, const u32 *);
int rvx_provider(Pkg *, const void *);
int rvx_act(const struct context *, const struct row *);
extern const struct context *rvx_origin;
const struct rvx_setting *rvx_declaration(Pkg *, uint16_t);

void rvx_refresh_pane(Pkg *);
void rvx_clear_bitmaps(struct frame *);
void rvx_theme_changed(void);
