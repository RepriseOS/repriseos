/* SPDX-License-Identifier: GPL-3.0-only */

/* The core services an extension may call, and the structs it declares itself
 * with. The services are exports of the library `core` that every build
 * imports from by name (core.toml), so a module only pays for the ones it
 * calls. An import is required, and a core without it refuses the extension. A
 * core export newer than the manifest's `api` links weak. The
 * structs an extension fills in (descriptor, hooks, settings, screens, rows,
 * entries) keep their layout within a major. The manifest's `api` names the
 * minor a module needs, and an older core leaves the extension off. The major
 * changes when an entry or a layout changes meaning. Apple functions are not
 * here; modules call them directly through the symbols header and linker
 * script of the OSOS build named by RV_FIRMWARE_ID.
 *
 * Within major 3 a minor may add exports, append fields and add enum values at
 * the end. It never reorders, resizes, changes a default or changes when a
 * callback runs. The core finds an export by its name. The core refuses an
 * extension of another major, and Settings > Extensions lists it as
 * Incompatible. */

#ifndef RV_API_H
#define RV_API_H
#include "rv_text.h"
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#define RV_API_MAJOR 3
#define RV_API_MINOR 0
#define RV_API_VERSION ((RV_API_MAJOR << 16) | RV_API_MINOR)

/* A field of an Apple struct at an offset of the symbols header:
 * RV_FIELD(eq, ThreeBandEQ_preset, uint32_t). */
#define RV_FIELD(base, offset, type) (*(type *)((uint8_t *)(base) + (offset)))

/* The method of an Apple object at a vtable offset of the symbols header, as a
 * function pointer of `type`: RV_METHOD(item, MediaItem_title_method, getter). */
#define RV_METHOD(object, offset, type)                                                        \
    ((type)RV_FIELD(RV_FIELD(object, 0, void *), offset, void *))

/* Calls `function` when the core found it, else gives `fallback`, (void)0 for
 * a void function: RV_OPTIONAL(dsp_peak, 0, c, 5, rate). For an export of an
 * optional library, and for a core export newer than the manifest's api; a
 * bare call to either does not compile. */
#define RV_OPTIONAL(function, fallback, ...)                                                   \
    ((function) ? (function)(__VA_ARGS__) : (fallback))

/* Compiles a function as ARM. Needed for DSP instructions that exist only in ARM
 * state and for calls into Apple routines that return with `mov pc, lr`; the
 * call must not become a tail call, or the routine returns to the Thumb caller in
 * ARM state. */
#define RV_ARM __attribute__((target("arm"), noinline, optimize("no-optimize-sibling-calls")))

/* The loader's record of the extension; passed back to every call. */
typedef struct rv_extension_record *rv_extension_handle;

struct rv_timer;
struct rv_file;
struct rv_context;
struct rv_debug_info;     /* rv_debug.h */
struct rv_asset_provider; /* rv_theme.h */

enum rv_file_mode {
    RV_FILE_NONE,
    RV_FILE_READ,
    RV_FILE_WRITE, /* reads too; creates a missing file and the folders above it */
};

/* When rv_file_async runs its work. */
enum rv_file_when {
    RV_FILE_WHEN_NONE,
    RV_FILE_WHEN_NOW,
    /* Once the disk runs for something else. At the latest before the iPod
     * sleeps, before disk mode, before a restart and before the module
     * unloads. For data to save: it costs no disk start of its own. */
    RV_FILE_WHEN_DISK_RUNS,
};

enum rv_result {
    RV_OK,
    RV_CONFLICT,   /* it is in use: a site has a handler, a file is open, a session of
                      this extension is open. Or it changed after you read it, as the
                      queue behind an index */
    RV_NO_MEMORY,
    RV_NOT_BOUND,
    RV_BAD_SITE,   /* no site with that id in this core */
    RV_BAD_ARGUMENT,
    RV_NOT_FOUND,
    RV_ALREADY_BOUND, /* the extension's handler is already at the site, or another
                         extension holds the colour roles, the selection shape or
                         the asset provider */
    RV_UNSUPPORTED,   /* this core does not do that */
    RV_DISK_ERROR,
    RV_READ_ONLY,     /* a file, a place, a queue, an alarm or a setting that cannot be
                         changed */
    RV_NOT_READY,     /* too early or busy: the iPod starts, the music library or a cover
                         loads, a computer uses the disk, a send queue is full. The
                         same call works later: from the descriptor's `ready`, a
                         timer or the next draw */
    RV_BAD_CONTEXT,   /* the call does not work from this callback, such as a push from a
                         draw */
};

enum rv_hook_mode {
    RV_HOOK_MODE_NONE,
    RV_HOOK_MODE_FILTER,  /* receives `next`; may continue through rv_hook_next or short-circuit */
    RV_HOOK_MODE_REPLACE, /* exclusive; never continues */
};

/* A handler receives the Apple arguments followed by `next` (in the register
 * after the last argument for sites with at most three register arguments, as
 * the first stack argument for four), then any arguments Apple passes on the
 * stack. A site that adds a value of its own, such as the view behind a blit,
 * hands it through rv_hook_added(next). Site ids are RV_SITE_* from
 * rv_sites.h, or RV_RAW_SITE(n) for the n-th [[site]] of the extension's
 * manifest. The struct must live as long as the binding. Word sites use
 * REPLACE mode and the uint32_t word member instead of a handler. The core
 * writes the instruction directly; it is never called. A
 * word site that holds an address takes one of the module's own objects
 * through RV_HOOK_POINTER; the loader relocates it. A jump site takes the
 * module's replacement function the same way. */
#define RV_RAW_SITE(index) (0xffffff00u | (index))
struct rv_hook {
    uint32_t site;
    union {
        void *handler;
        uint32_t word;
    };
    int16_t priority; /* lower runs first */
    uint8_t mode;     /* rv_hook_mode */
    uint8_t reserved;
};

enum rv_setting_type {
    RV_SETTING_TYPE_NONE,
    RV_SETTING_TYPE_BOOL = 1,
    RV_SETTING_TYPE_INT = 2,
    RV_SETTING_TYPE_STRING = 3,
    RV_SETTING_TYPE_BLOB = 4,
};

/* The key the core keeps in every extension's settings for its enabled flag; an
 * extension never writes it. RV_SETTING_KEY_ALL is what setting_changed
 * receives after Reset All Settings emptied the store. */
#define RV_SETTING_KEY_ENABLED 0
#define RV_SETTING_KEY_ALL 0xffff
/* The core's Logging switch of an extension (docs/logging.md): declaring it
 * with RV_SETTING_LOGGING gives the extension a Logging row in Extensions.
 * The extension may read it; only the core writes it. */
#define RV_SETTING_KEY_LOGGING 0xfffe
/* The core's Smooth Motion switch of an extension with the capability
 * `smooth-motion`, off until the listener turns it on. The extension may read
 * it; only the core writes it. */
#define RV_SETTING_KEY_SMOOTH_MOTION 0xfffd

/* A declared setting: the core applies `fallback` when the store has no record
 * and clears the record on Reset All Settings. An RV_ROW_SETTING row shows a
 * bool or an int without `labels` and `step` as On or Off and flips it between 0 and 1.
 * An int with a `step` is a range (RV_SETTING_RANGE). Its row shows the number.
 * With RV_SCREEN_KIND_SLIDER as `screen` the row opens a slider.
 * An int with `labels` shows the chosen label (nothing for a multi-choice) and
 * steps to the next one, or with one of these kinds as `screen` opens a
 * screen of that kind titled `label`:
 * RV_SCREEN_KIND_CHOICE (the value is the chosen index), RV_SCREEN_KIND_SLIDER
 * (a bar over the labels) or RV_SCREEN_KIND_MULTI_CHOICE (bit n of the value
 * is label n). `captions`, one per label, describe the values: a pane with
 * `caption_setting` shows the caption of the value in place of its label,
 * and a choice screen's pane the caption of the highlighted choice.
 * `label_text` and `caption_text` replace a value's label or caption at run
 * time. Texts are ids (rv_text.h, docs/translations.md); a 0 caption
 * shows the label. `label` shows only as the title of that generated
 * screen; a setting whose screen is declared, or that has none, can take 0. */
struct rv_setting {
    uint16_t key;
    uint8_t type;
    uint8_t screen; /* rv_screen_kind, 0 for no screen of its own */
    int32_t fallback;
    int32_t minimum;
    int32_t maximum;
    rv_text_id label;
    uint16_t step; /* of a range (RV_SETTING_RANGE), else 0 */
    const rv_text_id *labels; /* one per value; at most 32 for a multi-choice */
    uint32_t label_count;
    const rv_text_id *captions; /* one per label, or NULL; a 0 entry shows the label */
    /* Whether value `value` of a labelled setting shows, asked with only
     * ctx->self set; NULL shows every value. A hidden value has no row on the
     * choice or multi-choice screen and a stepping row skips it. Outside a
     * multi-choice, a stored value that is hidden reads as the fallback, or
     * as the first shown value when that is hidden too, on rows, panes and in
     * rv_setting_int_get. A slider and a range show every value. */
    int (*available)(const struct rv_context *ctx, int32_t value);
    /* The label or caption of value `value` as it is now; NULL keeps the
     * declared one, or the number of a range. Asked with only ctx->self set whenever a row, pane or
     * screen shows the value: rows and a slider for the label, a pane with
     * caption_setting and a choice screen's pane for the caption. */
    const char *(*label_text)(const struct rv_context *ctx, int32_t value);
    const char *(*caption_text)(const struct rv_context *ctx, int32_t value);
};

enum rv_row_kind {
    RV_ROW_KIND_NONE,
    RV_ROW_KIND_PUSH,    /* opens `screen` */
    RV_ROW_KIND_ACTION,  /* calls `action` */
    RV_ROW_KIND_SETTING, /* the bool or int setting `key`: shows its value; flips a bool, opens
                            the screen of an int with labels and a screen kind, steps one
                            without to its next label */
    RV_ROW_KIND_INFO,    /* shows `label` or `text`; does nothing when chosen */
    RV_ROW_KIND_STOCK,   /* a stock Settings row `stock` moved into a list screen of the main
                            module while the extension runs, with Apple's title, behaviour
                            and pane. `label` 0 */
};

/* What every UI callback receives: where it runs. `controller` is the Apple
 * controller of the screen or menu, for Apple calls. `arg` is what rv_ui_push
 * passed for this screen, or the `data` of the row that opened it. `data` is
 * the row's own in its `action`, `text` and `available`. A list's `available`
 * gets that of the row it is asked about. It is NULL elsewhere. In a context menu's
 * callbacks, `selection` is what the menu opened on, `row` the model row (-1
 * for an album or artist list's "All" row) and `list` the controller of the
 * list it opened on (NULL for Now Playing). A screen the menu's row or action
 * opens keeps all three for all its callbacks, and so does a screen opened
 * above it; elsewhere `selection` and `list` are NULL and `row` -1. The songs of an
 * album or artist end with the next menu (struct rv_media_selection). A row that
 * opens a screen from a context menu follows the menu with no frame of the
 * screen underneath. `leaving` is 1 from the screen's `closed` on, where
 * `controller` may be NULL. Valid during the callback only. */
struct rv_media_selection;
struct rv_context {
    rv_extension_handle self;
    void *controller;
    void *arg;
    const struct rv_media_selection *selection;
    int32_t row;
    void *list;
    uint32_t leaving;
    const void *data;
};

/* One row of a list screen or an entry in a menu. `text`, when set, gives the
 * label each time the row is drawn, for a value that changes; `label` still
 * names the row and is what a context menu shows. `data` tells
 * rows apart that share a function: `action`, `text` and `available` find it in
 * ctx->data. A screen the row opens gets it as ctx->arg. The core never reads
 * or frees what it points to. */
struct rv_row {
    rv_text_id label;
    uint8_t kind;
    uint8_t reserved;
    uint16_t key;
    uint16_t reserved2;
    union {
        const char *screen;
        uint32_t stock; /* an RV_SETTINGS_* anchor of rv_menus.h */
    };
    void (*action)(const struct rv_context *ctx);
    const char *(*text)(const struct rv_context *ctx);
    /* A name other extensions anchor their hosted rows on (rv_menu_entry
     * host_after); NULL for a row none can follow. */
    const char *id;
    const void *data;
};

/* A row of a screen's long-press menu. `available` is asked each time the menu
 * opens; 0 leaves the row out, NULL always shows it. Its callbacks and the
 * row's get ctx->row, the row highlighted when the menu opened: on a list its
 * index in `rows`, -1 on a hosted row. */
struct rv_context_row {
    struct rv_row row;
    int (*available)(const struct rv_context *ctx);
};

enum rv_screen_kind {
    RV_SCREEN_KIND_NONE,
    RV_SCREEN_KIND_LIST,         /* rows from `list` */
    RV_SCREEN_KIND_DYNAMIC_LIST, /* rows from callbacks, for data known only at run time */
    RV_SCREEN_KIND_CHOICE,       /* one checkmark among `choice.labels`; stores the index in
                               the int setting `choice.key` and pops */
    RV_SCREEN_KIND_MULTI_CHOICE, /* a checkmark per label; bit n of the int setting `choice.key`
                               is label n (at most 32), Select flips it */
    RV_SCREEN_KIND_SLIDER,       /* a bar over the setting's labels or range; wheel and Previous/Next change
                               the int setting `choice.key` */
    RV_SCREEN_KIND_TEXT,         /* the paragraphs of `text` */
    RV_SCREEN_KIND_CANVAS,       /* the extension draws and reads input */
    RV_SCREEN_KIND_STOCK,        /* one of Apple's screens, `stock.screen`, under the
                               extension's title; Apple's controller and bindings */
    RV_SCREEN_KIND_DIALOG,       /* a question over `dialog.buttons`, as the stock EU Volume
                               Limit question */
    RV_SCREEN_KIND_PROGRESS,     /* work in progress: the sync spinner, `progress.message`
                               and an optional bar, as the stock disk-mode screen */
    RV_SCREEN_KIND_STATUS,       /* icon, message and detail or value bar */
};

/* Apple's screens. RV_SCREEN_STOCK shows RV_STOCK_SCREEN_GAMES under a title of the
 * extension. rv_stock_screen_replace (rv_interface.h) replaces any of the others. */
enum rv_stock_screen {
    RV_STOCK_SCREEN_NONE,
    RV_STOCK_SCREEN_MAIN_MENU,
    RV_STOCK_SCREEN_MUSIC,       /* the Music menu */
    RV_STOCK_SCREEN_NOW_PLAYING, /* not for a video, which plays on Apple's screen */
    RV_STOCK_SCREEN_PLAYLISTS,   /* the list of playlists */
    RV_STOCK_SCREEN_ARTISTS,     /* all artists, or those of a genre */
    RV_STOCK_SCREEN_ALBUMS,      /* all albums, those of an artist or a composer, and Compilations */
    RV_STOCK_SCREEN_SONGS,       /* all songs, or those of an album or an artist */
    RV_STOCK_SCREEN_GENRES,
    RV_STOCK_SCREEN_COMPOSERS,
    RV_STOCK_SCREEN_PLAYLIST_CONTENTS, /* one playlist, or a folder of playlists. A saved Genius
                                        * playlist keeps Apple's */
    RV_STOCK_SCREEN_PODCASTS,
    RV_STOCK_SCREEN_PODCAST_EPISODES,
    RV_STOCK_SCREEN_ITUNES_U, /* the collections of iTunes U */
    RV_STOCK_SCREEN_ITUNES_U_EPISODES,
    RV_STOCK_SCREEN_AUDIOBOOKS,
    RV_STOCK_SCREEN_AUDIOBOOK_CHAPTERS, /* of an audiobook that has two or more. Any other plays
                                         * when it is chosen */
    RV_STOCK_SCREEN_MOVIES,
    RV_STOCK_SCREEN_TV_SHOWS,
    RV_STOCK_SCREEN_TV_SEASONS, /* of a show that has two or more. Any other opens its episodes */
    RV_STOCK_SCREEN_TV_EPISODES,
    RV_STOCK_SCREEN_MUSIC_VIDEOS, /* its artists, and the videos of an artist. `list` of
                                   * rv_media_list_info tells them apart */
    RV_STOCK_SCREEN_VIDEO_PLAYLISTS,
    RV_STOCK_SCREEN_VIDEO_PLAYLIST_CONTENTS, /* one playlist, or a folder of playlists */
    RV_STOCK_SCREEN_CHARGING,   /* Charging or Charged, in place of sleep on external power. The
                                 * button that closes it does not reach the screen */
    RV_STOCK_SCREEN_IDLE_CLOCK, /* the clock a minute after the backlight went off, while music
                                 * plays on battery. The button that closes it reaches the
                                 * screen first */
    RV_STOCK_SCREEN_PHOTOS, /* the albums of Photos */
    RV_STOCK_SCREEN_RADIO,  /* the radio. It closes when the radio is unplugged */
    RV_STOCK_SCREEN_COVER_FLOW, /* with its list of songs */
    RV_STOCK_SCREEN_SEARCH,
    RV_STOCK_SCREEN_CALENDAR, /* the month of the calendar rv_calendar_chosen tells */
    RV_STOCK_SCREEN_CLOCKS,
    RV_STOCK_SCREEN_STOPWATCH,
    RV_STOCK_SCREEN_STOPWATCH_SESSION, /* the one rv_stopwatch_chosen tells */
    RV_STOCK_SCREEN_DATE,              /* the date, the time and the time zone of the iPod */
    RV_STOCK_SCREEN_TIME,
    RV_STOCK_SCREEN_TIME_ZONE,
    RV_STOCK_SCREEN_ALARM_DATE, /* of the alarm rv_alarm_chosen tells */
    RV_STOCK_SCREEN_ALARM_TIME,
    RV_STOCK_SCREEN_GENIUS, /* the songs of the last Start Genius. A saved Genius playlist is
                             * a playlist */
    RV_STOCK_SCREEN_GENIUS_MIXES,
    RV_STOCK_SCREEN_RENTALS,
    RV_STOCK_SCREEN_GAMES, /* the Games list, over the games service's list */
    RV_STOCK_SCREEN_COUNT, /* their number, not a screen */
};

/* How a list screen (list, choice, multi-choice, dynamic list) is laid out.
 * Left at AUTO it follows the screen it opens from: split under Settings or a
 * split list, full width elsewhere, as the stock menus do. */
enum rv_layout {
    RV_LAYOUT_AUTO,
    RV_LAYOUT_FULL,  /* the list over the whole screen */
    RV_LAYOUT_SPLIT, /* the list on the left, the Settings preview pane on the right */
};

/* How a slider or canvas screen opens. */
enum rv_transition {
    RV_TRANSITION_SLIDE,     /* slides in from the right, as Settings > About. Over another
                             canvas the content slides and the title bar stays still. A
                             full-screen canvas has `fixed_top` for that */
    RV_TRANSITION_FROM_PANE, /* opened from a split list, it starts where the preview pane is
                             and slides into place, as Extras > Stopwatch; from anywhere
                             else as RV_TRANSITION_SLIDE. The whole screen moves, so this
                             suits a screen whose picture continues what the pane showed.
                             It closes as Settings > About does */
    RV_TRANSITION_REVEAL,    /* the screen it opens over slides away to the left and reveals it,
                             as Music > Cover Flow opens. The title bar drops in when the
                             slide ends, except on a full-screen canvas. On close the
                             screen below slides back over it. This works over the Main, Music and Videos menus. Over any
                             other screen it opens as RV_TRANSITION_SLIDE */
    RV_TRANSITION_INSTANT,   /* opens and closes at once, nothing slides. A screen that opens
                             over it uses its own transition */
    /* The next ones are for two canvases with a title bar or two full-screen ones. Any
     * other pair opens as RV_TRANSITION_SLIDE. */
    RV_TRANSITION_COVER,    /* moves over the screen below, which stays still */
    RV_TRANSITION_UNCOVER,  /* the screen below moves away and uncovers it */
    RV_TRANSITION_PARALLAX, /* moves over the screen below, which moves a third of the way */
    RV_TRANSITION_OFFSETS,  /* both move as `above` and `below` of the rv_move say */
    RV_TRANSITION_DRAWN,    /* `draw` of the rv_move paints every picture. Without one it
                             opens as RV_TRANSITION_SLIDE */
};

/* The edge a canvas comes from. Menu sends it back there. */
enum rv_edge { RV_EDGE_RIGHT, RV_EDGE_LEFT, RV_EDGE_BOTTOM, RV_EDGE_TOP };

/* The speed over the time of a move, on the way in and on the way back. */
enum rv_curve {
    RV_CURVE_EASE_OUT,    /* starts fast and slows down, as Apple's screens */
    RV_CURVE_EASE_IN_OUT, /* starts slowly and slows down */
    RV_CURVE_EASE_IN,     /* starts slowly and ends fast */
    RV_CURVE_LINEAR,      /* one speed */
};

/* A bitmap asset of the extension by name, from a PNG in manifest.toml:
 * `.bitmap = RV_BITMAP("eq-icon")`. A menu pane's bitmap is an asset with
 * `kind = "icon"`, a 78 x 121 coverage mask the system draws in its own colour
 * like the stock Settings icons, or `kind = "picture"`, a colour picture of one
 * of the pane sizes; its badge is a `kind = "badge"` asset. A status
 * indicator's icon is a `kind = "indicator"` mask. The core decodes only the
 * ones shown. */
struct rv_bitmap {
    const char *asset;
};
#define RV_BITMAP(name) (&(const struct rv_bitmap){.asset = (name)})

/* Drawing, for canvas screens. Coordinates count from the top left of the
 * canvas, below the title bar or at the screen's top for a full-screen canvas;
 * the canvas is clipped for the extension. */
struct rv_rect {
    int16_t x, y, width, height;
};

typedef uint32_t rv_color; /* 0xAARRGGBB */

struct rv_move;

/* One picture of an RV_TRANSITION_DRAWN move. `below` and `above` are the pictures of the
 * two canvases between the rows that stay still, `out` is what shows next. A row starts
 * `stride` pixels after the one before. A pixel is 0xffRRGGBB. */
struct rv_move_frame {
    uint32_t *out; /* it holds an old picture: write every pixel */
    const uint32_t *below, *above;
    int width, height, stride;
    int top;      /* the row of the canvas that row 0 is: its `fixed_top`, else 0 */
    int progress; /* 0: `below` shows, 1024: `above` shows. The curve is in it. It goes
                   * back to 0 when the canvas closes */
    const struct rv_move *move; /* the one of this push */
};

/* How a canvas moves over another one, for RV_TRANSITION_SLIDE and the ones from
 * RV_TRANSITION_COVER on. The way back is the same in reverse. All 0 is a move from the
 * right in the time and with the curve of Apple's screens. */
struct rv_move {
    uint8_t from;  /* rv_edge. Not for RV_TRANSITION_OFFSETS */
    uint8_t curve; /* rv_curve */
    uint16_t ms;   /* how long it takes, at most 2000. 0: 270, as Apple's screens */
    /* RV_TRANSITION_OFFSETS: where the canvas above starts and where the one below ends,
     * in percent of the canvas's width and height, -100 to 100. {100, 0} is just off the
     * right edge, {0, -100} just off the top. */
    struct {
        int8_t x, y;
    } above, below;
    uint8_t below_in_front; /* RV_TRANSITION_OFFSETS: 1 has the one below in front */
    struct rv_rect rect;    /* RV_TRANSITION_DRAWN: a place on the canvas for `draw`, as
                             * the cover rv_move_zoom grows from */
    /* RV_TRANSITION_DRAWN: paints one picture, up to 60 times a second, on the UI task.
     * A slow one shows fewer pictures in the same time. The rv_gfx drawing calls draw
     * nothing here; rv_gfx_color and rv_gfx_mix work. rv_transitions.h has ready ones. */
    void (*draw)(const struct rv_move_frame *frame);
};
/* `.move = RV_MOVE(.from = RV_EDGE_BOTTOM, .ms = 400)` */
#define RV_MOVE(...) (&(const struct rv_move){__VA_ARGS__})

/* The stock colours of the list screens; a theme may change what a role is. */
enum rv_color_role {
    RV_COLOR_ROLE_BACKGROUND,
    RV_COLOR_ROLE_TEXT,
    RV_COLOR_ROLE_HIGHLIGHT,      /* the selected row */
    RV_COLOR_ROLE_HIGHLIGHT_TEXT, /* text on the selected row */
    RV_COLOR_ROLE_DIM,            /* secondary text, such as a row's detail */
    RV_COLOR_ROLE_PARAGRAPH,      /* the text of a text page */
    RV_COLOR_ROLE_ACCENT_TEXT,    /* the highlight's colour as text, such as the Search box's caret */
    /* The selection bar rv_gfx_selection_bar draws: its top line, the gradient from
     * `start` at the top to `end` at the bottom, and its bottom line. */
    RV_COLOR_ROLE_SELECTION_TOP_LINE,
    RV_COLOR_ROLE_SELECTION_START,
    RV_COLOR_ROLE_SELECTION_END,
    RV_COLOR_ROLE_SELECTION_BOTTOM_LINE,
    RV_COLOR_ROLE_FILL,        /* faint fills and grid lines, such as a bar's groove */
    RV_COLOR_ROLE_SEPARATOR,   /* lines between cells */
    RV_COLOR_ROLE_ACCENT_WASH, /* the background tinted toward the accent: a selected cell */
    RV_COLOR_ROLE_COUNT,
};

/* What a canvas shows behind its drawing. The core paints it over the whole
 * screen, the strip behind the title bar too, and paints it again under each
 * draw. Build one with RV_BACKGROUND_ROLE, RV_BACKGROUND_BITMAP or
 * RV_BACKGROUND_ABOUT (rv_ui.h). */
enum rv_background_kind {
    RV_BACKGROUND_KIND_NONE,
    RV_BACKGROUND_KIND_ROLE,   /* colour role `role` */
    RV_BACKGROUND_KIND_BITMAP, /* `bitmap` with its top left at the screen's, on
                                  RV_COLOR_ROLE_BACKGROUND */
    RV_BACKGROUND_KIND_ABOUT,  /* the background of Settings > About, under
                                  rv_gfx_about_top */
};
struct rv_background {
    uint8_t kind; /* rv_background_kind */
    uint8_t role; /* rv_color_role, RV_BACKGROUND_KIND_ROLE only */
    uint8_t reserved[2];
    const struct rv_bitmap *bitmap; /* RV_BACKGROUND_KIND_BITMAP only */
};

/* The stock fonts: the title bar's, the text pages' and the preview pane's
 * large caption. */
enum rv_font { RV_FONT_TITLE, RV_FONT_TEXT, RV_FONT_LARGE, RV_FONT_COUNT };

/* Where rv_gfx_text_in puts the text across its rectangle. */
enum rv_align { RV_ALIGN_LEFT = -1, RV_ALIGN_CENTER, RV_ALIGN_RIGHT };

/* The height of a row drawn by rv_gfx_row, as the stock list rows. */
#define RV_GFX_ROW_HEIGHT 25
/* The `y` of rv_gfx_about_top where Settings > About has its band. */
#define RV_GFX_ABOUT_TOP_Y 41

/* What a canvas draws with, inside its draw callback: the drawing exports
 * below act on the canvas being drawn. Outside a draw callback they draw
 * nothing. rv_gfx_measure and rv_gfx_line_height return 0 there.
 * rv_gfx_paragraph returns `y` there. rv_gfx_clip returns an empty rect
 * there. rv_gfx_color, rv_gfx_mix, rv_gfx_stock_text and rv_gfx_stock_tint
 * work anywhere. */
rv_color (rv_gfx_color)(uint8_t role);
/* Each channel of `from` moved toward `to` by weight/255, rounded to
 * nearest; opaque. For the greys and tints between two roles. */
rv_color (rv_gfx_mix)(rv_color from, rv_color to, uint8_t weight);
/* The colour a stock label drawn in `c` takes in the current look. `c`'s
 * alpha stays. For text in a fixed stock colour, such as white on the About
 * band. */
rv_color (rv_gfx_stock_text)(rv_color c);
/* The colour a stock icon mask tinted `c` takes in the current look while it
 * is not highlighted, such as the Settings menu icons. `c`'s alpha stays. */
rv_color (rv_gfx_stock_tint)(rv_color c);
/* A rectangle in `color`; an alpha below 0xff blends it over what is there. */
void (rv_gfx_fill)(const struct rv_rect *rect, rv_color color);
/* The stock selection bar across `rect`: the RV_COLOR_ROLE_SELECTION_* top line, the
 * gradient and the bottom line; under three rows, the gradient alone. `radius`
 * rounds the corners: 0 for a square bar, the radius of rv_ui_selection_shape
 * on a page laid out by it. */
void (rv_gfx_selection_bar)(const struct rv_rect *rect, uint8_t radius);
/* `y` is the top of the text line. */
void (rv_gfx_text)(int x, int y, uint8_t font, rv_color color, const char *utf8);
/* `utf8` on one line in `rect`: vertically centred, across it by `align`
 * (rv_align). Nothing is clipped to the rectangle. */
void (rv_gfx_text_in)(const struct rv_rect *rect, uint8_t font, rv_color color, const char *utf8,
                      int8_t align);
int (rv_gfx_measure)(uint8_t font, const char *utf8); /* width in pixels */
int (rv_gfx_line_height)(uint8_t font);
/* `utf8` wrapped at spaces to `width` from (x, y), at most `lines` lines;
 * a word wider than `width` breaks between characters, and a line break starts
 * a new line. Returns the y below the last line. */
int (rv_gfx_paragraph)(int x, int y, int width, uint8_t font, rv_color color, const char *utf8,
                       uint32_t lines);
/* A bitmap asset with its top left at (x, y); nothing when it is missing.
 * The core decodes it on first use and keeps it until the canvas closes. */
void (rv_gfx_asset)(int x, int y, const struct rv_bitmap *bitmap);
/* A BMap the extension made or holds itself. */
void (rv_gfx_bitmap)(int x, int y, const void *bmap);
/* An asset is not a BMap: it stops the build here. */
#define rv_gfx_bitmap(x, y, bmap)                                                                 \
    ((void)sizeof(struct {                                                                        \
         _Static_assert(_Generic((bmap), struct rv_bitmap *: 0, const struct rv_bitmap *: 0,      \
                                 default: 1),                                                     \
                        "rv_gfx_asset draws an asset");                                           \
         int unused;                                                                              \
     }),                                                                                          \
     (rv_gfx_bitmap)(x, y, bmap))
/* A BMap that is a coverage mask, such as an indicator's icon, in the colour `tint`. A
 * picture draws in its own colours. */
void (rv_gfx_mask)(int x, int y, const void *mask, rv_color tint);
/* The top `rows` of a BMap at (x, y), nothing for 0. A coverage mask draws in black. */
void (rv_gfx_bitmap_rows)(int x, int y, const void *bmap, int rows);
/* rv_gfx_bitmap_rows for a picture that fades, at `alpha`/255 of its opacity;
 * a coverage mask draws nothing. */
void (rv_gfx_bitmap_rows_blend)(int x, int y, const void *bmap, int rows, uint8_t alpha);
/* A BMap repeated across `width` columns from (x, y), the last copy cut to fit. */
void (rv_gfx_bitmap_tile)(int x, int y, int width, const void *bmap);
/* A list row RV_GFX_ROW_HEIGHT tall at `y` across `width`: the label left,
 * `value` (may be NULL) right, on the stock highlight when `highlighted`. */
void (rv_gfx_row)(int y, int width, const char *label, const char *value, int highlighted);
/* The top of Settings > About, on RV_BACKGROUND_ABOUT: its band, 39 rows
 * from `y` across the canvas, `icon` (a menu bitmap of the extension, NULL for
 * none) on the box of the Settings icons centred on the band, and `left` and
 * `right` centred in the stock frames on either side of it. The band, the
 * background, the labels and a mask icon follow the theme. */
void (rv_gfx_about_top)(int y, int width, const char *left, const char *right,
                        const struct rv_bitmap *icon);

/* Apple's title bars: the light one of the menus and the black one of Cover
 * Flow. The style also picks the pictures that go with a light or a dark bar. */
enum rv_title_bar_style { RV_TITLE_BAR_LIGHT, RV_TITLE_BAR_DARK };

/* Set `size` and leave the rest 0 for what the comments call 0. */
struct rv_title_bar {
    uint32_t size;
    const char *title;   /* UTF-8, NULL for none. One too long ends in an ellipsis */
    int16_t width;       /* 320, or 160 as on Apple's Main menu */
    int8_t align;        /* RV_ALIGN_LEFT or RV_ALIGN_CENTER */
    uint8_t style;       /* rv_title_bar_style */
    rv_color start, end; /* your own opaque background, top to bottom. 0: Apple's */
    rv_color text;       /* 0: Apple's */
    uint8_t play_state;  /* 1: play or pause, and the lock while Hold is on */
    uint8_t battery;     /* 1: the battery */
    uint16_t reserved;
};
/* Apple's title bar at the top of a full-screen canvas, with its parts where Apple
 * has them. A theme changes it as it changes Apple's. It is 20 pixels high. Apple's
 * dark one is 24 and lets what is under it through, so call this after your own
 * drawing. When the battery, the charger, the play state or Hold changes, the core
 * redraws the bar's rows: draw runs again, and rv_gfx_clip gives those rows. */
void (rv_gfx_title_bar)(const struct rv_title_bar *bar);
/* The part of the canvas this draw covers, in canvas coordinates: the
 * whole canvas, or what rv_ui_invalidate asked for cut to it. Drawing
 * outside it is clipped away, so a canvas may skip it. */
const struct rv_rect *(rv_gfx_clip)(void);
/* Copies what this draw has painted in `rect` as RGB565, row after row, for a
 * picture that fades into it. RV_BAD_CONTEXT outside a draw and RV_BAD_ARGUMENT
 * when part of `rect` lies outside rv_gfx_clip: `pixels` stay as they were. */
int (rv_gfx_read)(const struct rv_rect *rect, uint16_t *pixels)
    __attribute__((warn_unused_result));

/* RV_INPUT_KIND_HOLD_SWITCH: the hold switch moved; `delta` is 1 when it locked, 0 when it
 * unlocked. What the input callback returns for it is ignored. It also comes
 * while an Apple screen covers the canvas. A status screen does not get it.
 * RV_INPUT_KIND_LONG_PRESS: `button` has been held for half a second; it comes once,
 * and no release follows it. A long press of Menu is the system's unless the canvas
 * has `menu_long_press`.
 * A headphone remote's buttons: RV_BUTTON_VOLUME_UP and _DOWN are
 * its volume keys, and those of an accessory, and RV_BUTTON_REMOTE_CENTER is
 * its centre button. One the callback leaves goes to Apple: the volume keys move the iPod's
 * volume, and the centre button controls the iPod's player.
 * A click of the centre button is an RV_INPUT_KIND_PRESS and then its
 * RV_INPUT_KIND_RELEASE; act on the release. Two and three clicks
 * come as RV_INPUT_KIND_DOUBLE_CLICK and RV_INPUT_KIND_TRIPLE_CLICK, and two clicks with
 * the second held as RV_INPUT_KIND_DOUBLE_CLICK_HOLD. The callback's return value
 * counts for each of its events. The other buttons send none of the three. */
enum rv_input_kind {
    RV_INPUT_KIND_NONE,
    RV_INPUT_KIND_WHEEL,
    RV_INPUT_KIND_PRESS,
    RV_INPUT_KIND_RELEASE,
    RV_INPUT_KIND_HOLD_SWITCH,
    RV_INPUT_KIND_LONG_PRESS,
    RV_INPUT_KIND_DOUBLE_CLICK,
    RV_INPUT_KIND_TRIPLE_CLICK,
    RV_INPUT_KIND_DOUBLE_CLICK_HOLD,
};
enum rv_button {
    RV_BUTTON_NONE,
    RV_BUTTON_CENTER,
    RV_BUTTON_MENU,
    RV_BUTTON_PREVIOUS,
    RV_BUTTON_NEXT,
    RV_BUTTON_PLAY,
    RV_BUTTON_VOLUME_UP,
    RV_BUTTON_VOLUME_DOWN,
    RV_BUTTON_REMOTE_CENTER,
};

struct rv_input {
    uint8_t kind;
    uint8_t button; /* rv_button for presses and releases */
    int16_t delta;  /* wheel steps, signed */
    /* For a canvas with `wheel_motion`, 0 elsewhere. */
    int16_t motion;  /* how far the finger moved since the last event, 96 a turn, signed */
    uint8_t touched; /* 1 while a finger is on the wheel */
    uint8_t reserved;
};

/* Where a dynamic list row shows its detail. */
enum rv_detail {
    RV_DETAIL_BESIDE,        /* on the right of the label, as a setting's value */
    RV_DETAIL_BELOW,         /* a second line under the label */
    RV_DETAIL_BELOW_SUBMENU, /* a second line, and the row shows it opens a screen */
    RV_DETAIL_BELOW_COVER,   /* a second line, and a cover on the left as in Apple's Albums
                                list: MediaListSelection's RowArtwork for the row's index,
                                answered by an extension at IndexedProperty_slot. The row
                                shows no status */
};

/* A stock status symbol at the trailing edge of a dynamic-list row. */
enum rv_row_status {
    RV_ROW_STATUS_NONE,
    RV_ROW_STATUS_PLAYING,
};

/* What a pane shows while a row is highlighted: a caption and a bitmap, or
 * from the callbacks as they are now. An entry's pane is the menu's pane
 * (docs/menus.md); a list screen's per-row pane is the Settings preview
 * pane beside it, a caption line and an icon on the system's box, or without
 * the box for a row without a bitmap or with `plain_icon`. */
struct rv_pane {
    rv_text_id caption;
    uint16_t reserved;
    const struct rv_bitmap *bitmap;
    const char *(*caption_text)(const struct rv_context *ctx);
    const struct rv_bitmap *(*bitmap_for)(const struct rv_context *ctx);
    uint8_t plain_icon; /* 1 shows the bitmap without the system's box */
    /* With neither caption_text nor caption, the key of a declared setting
     * whose value the caption shows: its label, or On or Off for a bool or an
     * unlabelled int, following the setting when it changes. */
    uint16_t caption_setting;
};

/* The parts of a menu pane only some shapes have, each static or computed:
 * the line over the 130 x 128 picture, the number in large digits under it,
 * and the 20 x 16 badge (`kind = "badge"`) before the 146 x 110 pane's
 * caption. A NULL result of line_text or number_text shows `line` or
 * `number`. */
struct rv_pane_extra {
    rv_text_id line;
    rv_text_id number;
    const char *(*line_text)(const struct rv_context *ctx);
    const char *(*number_text)(const struct rv_context *ctx);
    const struct rv_bitmap *badge;
    const struct rv_bitmap *(*badge_for)(const struct rv_context *ctx);
};

/* `keep_awake` of a progress or status screen or a canvas. The iPod stays
 * awake for as long as the screen is open, also while another screen covers
 * it. RV_KEEP_AWAKE_BACKLIGHT_ON holds the backlight on only while the screen
 * is on top. */
enum rv_keep_awake {
    RV_KEEP_AWAKE_OFF,               /* the backlight follows the Backlight setting and
                                        the iPod sleeps as on any screen */
    RV_KEEP_AWAKE_BACKLIGHT_ON,      /* the iPod stays awake with the backlight on, as on
                                        the stock disk-mode screen */
    RV_KEEP_AWAKE_BACKLIGHT_SETTING, /* the iPod stays awake and the backlight follows
                                        the Backlight setting */
};

/* A screen the core registers for the extension. `id` is what RV_ROW_PUSH,
 * rv_ui_push and a module's manifest trigger call it, local to the extension.
 * Texts are ids into the extension's pool (rv_text.h); the `_text` callbacks
 * beside them give a text as it is now, read whenever the screen draws it,
 * and NULL or a NULL result falls back to the id. Nothing is copied. */
struct rv_screen {
    const char *id;
    rv_text_id title;
    uint8_t kind;
    uint8_t layout;     /* rv_layout, list kinds only */
    uint8_t transition; /* rv_transition, slider and canvas only */
    uint8_t reserved[3];
    const char *(*title_text)(const struct rv_context *ctx);
    union {
        struct {
            const struct rv_row *rows;
            uint32_t count;
            const struct rv_pane *panes; /* one per row for the split layout, or NULL */
            /* Whether row `row` (its index in `rows`) shows, asked each time
             * the screen opens and on rv_ui_refresh; NULL shows every row. A
             * hidden row keeps its index, its pane and its id: rows hosted
             * after it take its place. */
            int (*available)(const struct rv_context *ctx, uint32_t row);
        } list;
        struct {
            uint16_t key;
            uint16_t reserved;
            const rv_text_id *labels;
            uint32_t count;
        } choice;
        struct {
            const rv_text_id *paragraphs;
            uint32_t count;
            /* Paragraph `index` as it is now, for one made at run time. */
            const char *(*paragraph_text)(const struct rv_context *ctx, uint32_t index);
        } text;
        struct {
            /* Draws the canvas, `width` by `height` pixels, over the background
             * the core painted; input returns 1 when consumed, 0 to leave the
             * key to the system. A release goes where its press went whatever
             * input returns for it. */
            void (*draw)(const struct rv_context *ctx, int width, int height);
            int (*input)(const struct rv_context *ctx, const struct rv_input *input);
            const struct rv_background *background; /* NULL: RV_COLOR_ROLE_BACKGROUND */
            /* 1: the canvas fills the screen, 320 x 240 with no title bar.
             * Over a screen that is not such a canvas the whole screen slides, as
             * Extras > Games opens a game. With RV_TRANSITION_REVEAL it opens as
             * Cover Flow does and no title bar drops in. draw may run up to
             * three times for one redraw; rv_gfx_clip gives the part. */
            uint8_t full_screen;
            /* 1: input gets every wheel event, also one that is no whole step.
             * `delta` is then 0, and `motion` and `touched` tell what happened.
             * A finger that comes down or lifts brings an event with motion 0. */
            uint8_t wheel_motion;
            /* 1: a held Menu reaches input as RV_INPUT_KIND_LONG_PRESS after half
             * a second. Return 0 to go to the Main menu as elsewhere. No release
             * follows. Menu held for another second goes to the Main menu from
             * every canvas. A drawn progress page (rv_interface.h) keeps a held Menu. */
            uint8_t menu_long_press;
            /* Rows at the top of a full-screen canvas that stay still while it
             * opens over another full-screen canvas or closes, 0 for none: a
             * title bar. An edge stays still when both canvases give the same
             * number. Else its rows move with their screen. The rows show the new
             * screen from the first frame on. */
            uint8_t fixed_top;
            /* Minimum interval in whole milliseconds, 0 to disable ticks. Apple's
             * main loop gives up to 30 ticks a second. 16 ms, the capability
             * `smooth-motion`, its switch and Dynamic Frame Rate give up to 60. */
            uint16_t tick_ms;
            uint8_t fixed_bottom; /* the same at the bottom: a player bar */
            uint8_t keep_awake;   /* rv_keep_awake: a stopwatch */
            /* covered runs when another screen, the extension's or Apple's,
             * comes over the canvas; uncovered when the canvas shows again
             * after that screen closed. Each runs once per change, and only
             * before `closed`. They run inside the push or pop of the other
             * screen and must leave screens alone: no rv_ui_push,
             * rv_ui_pop or rv_ui_close there. Either may be NULL. */
            void (*covered)(const struct rv_context *ctx);
            void (*uncovered)(const struct rv_context *ctx);
            /* Every tick_ms while the canvas is on top and the display is
             * on: from `settled` until it is covered or closes, and again
             * from `uncovered`.
             * elapsed_ms counts from the last tick; the first tick after
             * `settled` or `uncovered` counts from that moment. After sleep
             * timing restarts with the display on. For animation: update the
             * state, then rv_ui_invalidate. May be NULL. */
            void (*tick)(const struct rv_context *ctx, uint32_t elapsed_ms);
        } canvas;
        struct {
            uint32_t (*count)(const struct rv_context *ctx);
            /* Row `index`; a detail text goes to *detail (NULL for none). */
            const char *(*row)(const struct rv_context *ctx, uint32_t index,
                               const char **detail);
            int (*select)(const struct rv_context *ctx, uint32_t index); /* 1 pops the screen */
            /* The row highlighted when the screen opens; NULL keeps the list's
             * own, which may be a row of the last list shown. */
            uint32_t (*initial)(const struct rv_context *ctx);
            uint8_t detail;                /* rv_detail: where the detail goes */
            /* NULL shows no status; normal and selected artwork follows the row. */
            enum rv_row_status (*status)(const struct rv_context *ctx, uint32_t index);
            rv_text_id empty; /* centered text while count is zero, 0 for none */
        } dynamic;
        struct {
            uint8_t screen; /* rv_stock_screen */
        } stock;
        struct {
            rv_text_id message; /* the question, in bold */
            rv_text_id detail;  /* the text under it, 0 for none */
            const rv_text_id *buttons;
            uint8_t count;   /* buttons, 1 to 3 */
            uint8_t initial; /* the button highlighted when the dialog opens */
            uint8_t reserved[2];
            const char *(*message_text)(const struct rv_context *ctx);
            const char *(*detail_text)(const struct rv_context *ctx);
            /* Select on button `index`. 1 pops the dialog; 0 leaves it up until
             * something pops it. May be NULL: Select pops. Menu pops it without
             * calling chosen. */
            int (*chosen)(const struct rv_context *ctx, uint32_t index);
        } dialog;
        struct {
            rv_text_id message; /* the large line */
            rv_text_id detail;  /* the small line under it, 0 for none; it
                                   gives way to the bar once that reports a
                                   maximum, and returns when it reports 0 */
            const char *(*message_text)(const struct rv_context *ctx);
            const char *(*detail_text)(const struct rv_context *ctx);
            /* Asked every 250 ms while the screen shows and on rv_ui_refresh: the
             * bar shows *value of *maximum. NULL shows no bar. It must not
             * push or pop a screen. */
            void (*bar)(const struct rv_context *ctx, uint32_t *value, uint32_t *maximum);
            /* Menu. 1 closes the screen; 0 leaves it up until rv_ui_pop, and 0
             * when it pushed or popped a screen itself. NULL: Menu does
             * nothing. The other buttons do nothing either way. */
            int (*cancel)(const struct rv_context *ctx);
            uint8_t keep_awake; /* rv_keep_awake */
        } progress;

        struct {
            rv_text_id message; /* the large line */
            rv_text_id detail;  /* the small line under it, 0 for none; it
                                   gives way to the bar once that reports a
                                   maximum, and returns when it reports 0 */
            const char *(*message_text)(const struct rv_context *ctx);
            const char *(*detail_text)(const struct rv_context *ctx);
            /* Asked on rv_ui_refresh, and every 250 ms on a screen with a
             * detail: the bar shows *value of *maximum. NULL shows no bar.
             * It must not push or pop a screen. */
            void (*bar)(const struct rv_context *ctx, uint32_t *value, uint32_t *maximum);
            /* As on a canvas, 1 consumes the event. */
            int (*input)(const struct rv_context *, const struct rv_input *);
            /* A stock bitmap, a RES_*_Bitmap id of the symbols header, shown
             * when the screen's `bitmap` is NULL, a mask or larger than
             * 128 x 128. 0 for none. */
            uint32_t stock_icon;
            uint8_t keep_awake; /* rv_keep_awake */
        } status;
    };
    /* A list in the split layout shows these in the preview pane beside the
     * title: a line of text and an icon on the system's box; 0 and NULL show
     * nothing. A choice screen's line names the highlighted choice, as
     * Settings > EQ does. */
    rv_text_id caption;
    uint16_t reserved2;
    const char *(*caption_text)(const struct rv_context *ctx);
    const struct rv_bitmap *bitmap;
    /* `opened` runs after the screen was pushed, often after its first draw. What
     * that draw needs belongs in `prepare`. `closed` runs as it leaves,
     * and only after `opened`: stop sound, timers and loading there. The screen
     * still slides out then, so the callbacks that draw it or give its texts,
     * rows and values go on, with ctx->leaving 1. No input, tick, select or
     * other event follows `closed`. `released` is the last callback, up to 2 s
     * later: free what the screen shows and `arg` there. It runs once for every
     * push that returned RV_OK, never inside a draw, and before the same screen
     * opens again. Each may be NULL. On a core that turns extensions off while
     * it runs, neither is called when the extension unloads under an open
     * screen; unload covers that. */
    void (*opened)(const struct rv_context *ctx);
    void (*closed)(const struct rv_context *ctx);
    void (*released)(const struct rv_context *ctx);
    /* Slider and canvas screens: once the open transition has ended and
     * opened has returned, while the screen is still active. Called at most once
     * per push. With RV_TRANSITION_REVEAL the title bar starts its 90 ms drop
     * then, except on a full-screen canvas. May be NULL. */
    void (*settled)(const struct rv_context *ctx);
    /* List and dynamic-list screens: the rows a long press of Select offers,
     * at most 16, before the system's Cancel row. */
    const struct rv_context_row *context;
    uint32_t context_count;
    /* Canvas screens: the edge, the time and the rest of `transition` over another
     * canvas. NULL: from the right, as Apple's screens. */
    const struct rv_move *move;
    /* Canvas screens: how this one opens now, in place of `transition`. Asked
     * once per push. `below` is the id of the extension's own screen under it,
     * NULL when that is another screen or a page. The pop is the push in reverse.
     * RV_TRANSITION_REVEAL is an answer only for a screen whose `transition` it is.
     * A canvas that draws pages (rv_interface.h) answers for each page, with the page as
     * ctx->arg. The page has no rows yet. `*move` holds what `.move` declares, or zeros:
     * change it for this push. May be NULL. */
    enum rv_transition (*transition_over)(const struct rv_context *ctx, const char *below,
                                          struct rv_move *move);
    /* Before the push, so before the first draw, row or text callback:
     * allocate and load what the screen shows here. RV_OK opens the screen.
     * Another rv_result keeps it closed, and rv_ui_push returns that result. No
     * other callback of this push runs then. Free here what you made. After
     * RV_OK `released` always runs once. Without memory for the screen it runs
     * at once, without `opened` and `closed`, and rv_ui_push returns RV_OK.
     * ctx->controller is NULL. No rv_ui_push, rv_ui_pop or rv_ui_close here.
     * May be NULL. */
    int (*prepare)(const struct rv_context *ctx);
};

/* The menus an entry can add a row to, as bits of its `menus` (RV_MENU_BIT):
 * Main, Music, Extras, Settings, Videos and Photos, and the context menus, the ones a
 * long press of Select opens on Now Playing or on a row of a media list: songs
 * (song, playlist and Genius lists), albums, artists, podcast and iTunes U
 * episodes, audiobooks, movies, TV episodes and video playlist entries. Movies
 * and TV episodes have no stock context menu; the core opens one for the
 * extensions' rows. ctx->selection is the item, or the songs of the
 * album or artist. */
enum rv_menu {
    RV_MENU_NONE,
    RV_MENU_MAIN,
    RV_MENU_MUSIC,
    RV_MENU_EXTRAS,
    RV_MENU_SETTINGS,
    RV_MENU_VIDEOS,
    /* After Settings, before the albums, with Apple's photo pane; only
     * RV_PHOTOS_SETTINGS or 0 as `after`. The menu shows while the library
     * has photos. */
    RV_MENU_PHOTOS,
    RV_MENU_NOW_PLAYING_CONTEXT,
    RV_MENU_SONG_CONTEXT,
    RV_MENU_ALBUM_CONTEXT,
    RV_MENU_ARTIST_CONTEXT,
    RV_MENU_PODCAST_EPISODE_CONTEXT,
    RV_MENU_ITUNES_U_EPISODE_CONTEXT,
    RV_MENU_AUDIOBOOK_CONTEXT,
    RV_MENU_MOVIE_CONTEXT,
    RV_MENU_TV_EPISODE_CONTEXT,
    RV_MENU_VIDEO_PLAYLIST_CONTEXT,
};
#define RV_MENU_BIT(menu) ((uint32_t)1 << (menu))

/* The stock pane a music or video item shows while its row is highlighted,
 * as the stock Music and Videos rows do: the note or the film picture with the
 * library's song or video count beneath, the artwork when Menu Covers shows it
 * and "No Music" or "No Videos" for an empty library. A Music row is a music
 * item and a Videos row a video item; a Main row says which it is in `preview`. */
enum rv_preview {
    RV_PREVIEW_NONE,
    RV_PREVIEW_MUSIC,
    RV_PREVIEW_VIDEOS,
};

/* A row the extension adds to every menu in `menus`, at least one unless
 * `host` is set. `after` is a stock row of that menu from rv_menus.h
 * (RV_SETTINGS_LEGAL), 0 for the end and the only value for several menus.
 * While the row is highlighted the menu's pane shows `pane`: under Settings
 * the label, the caption as the line below and the bitmap, an icon, on the box
 * the system draws behind stock Settings icons unless the pane's `plain_icon`
 * is set; under Main, Music, Videos and Extras the picture with the caption,
 * or without one the label, in the pane shape the picture's size picks
 * (docs/menus.md), with `extra` where the shape has room for it. A music
 * or video item (a Music or Videos row, a Main row with `preview`) with
 * neither `pane` nor `extra` shows the stock pane of its kind instead
 * (rv_preview). With `shown_by`, the key of a declared bool setting, the row
 * shows while that setting is on; under Main and Music, Settings > Main Menu
 * and Music Menu list the row and flip it. */
struct rv_menu_entry {
    uint32_t menus;    /* RV_MENU_BIT of each rv_menu */
    uint32_t after;
    uint16_t shown_by; /* a bool setting key, 0 for always shown */
    uint16_t reserved;
    struct rv_row row;
    const struct rv_pane *pane;
    const struct rv_pane_extra *extra;
    /* Whether the row shows; NULL always shows it. A context menu asks each time it
     * opens, with the item and row it opened on. A row of any other menu is asked with
     * only ctx->self and ctx->data set: once the iPod has started, after a setting of
     * the extension changed and on rv_ui_refresh(self, NULL). It must not call
     * rv_ui_refresh or change a setting. With `shown_by` too, both must agree. */
    int (*available)(const struct rv_context *ctx);
    /* Main rows only: the stock pane the row shows without a pane of its own.
     * A Music or Videos row has its menu's. */
    uint8_t preview; /* rv_preview */
    uint8_t reserved2[3];
    /* A hosted row: while the extension with manifest id `host` runs, the row
     * is in its main module's list screen `host_screen`, after the row whose
     * id is `host_after` (NULL: after the last row); otherwise in the menus
     * after `after`. `menus` may then be 0 (no row while the host is off) or
     * one menu. The pane, shown_by and available apply in both places.
     * NULL `host` for a row of the menus alone. */
    const char *host;
    const char *host_screen;
    const char *host_after;
};

/* A status indicator on Now Playing, before Apple's shuffle and repeat glyphs:
 * `text`, then `icon`. The text takes the glyphs' font. Both take the glyphs'
 * ink, so a theme reaches them. Indicators follow the extensions' load order,
 * then their list order. Those past 160 px are left out. `available` (NULL:
 * always) and `text` (NULL or a NULL result: no text) get only ctx->self set.
 * The core asks them on the UI task whenever Now Playing asks for its glyphs
 * and on rv_ui_refresh(self, NULL); they must not call rv_ui_refresh. `icon` is
 * a `kind = "indicator"` asset, a mask of at most 32 x 14. `kinds` is that of
 * rv_control. */
struct rv_indicator {
    const char *(*text)(const struct rv_context *ctx);
    const struct rv_bitmap *icon;
    int (*available)(const struct rv_context *ctx);
    uint32_t kinds;
};

/* A control the centre button of Now Playing reaches, one of two kinds.
 * - With `values`: a strip of two or three values under the cover, as Apple's shuffle
 *   control, after the rating and before shuffle. The wheel moves along the values.
 * - With `screen`: a page over Now Playing, as Apple's lyrics, after all other steps.
 *   The centre button goes on from it unless the canvas's `input` takes the press.
 * Controls of a kind follow the extensions' load order, then their list order. An
 * interface that draws Now Playing shows them too (rv_control_get). Every callback runs
 * on the UI task with only ctx->self set and must not call rv_ui_refresh. Call
 * rv_ui_refresh(self, NULL) from elsewhere when the value changed. */
struct rv_control {
    rv_text_id label;         /* its name, for an interface. Apple's screen shows none */
    const char *screen;       /* the id of the page, a canvas of this extension. NULL for
                                 a strip. A page has only `label`, `available` and
                                 `kinds` */
    const rv_text_id *values; /* the texts of the values, two or three */
    uint32_t value_count;
    const struct rv_bitmap *icon; /* left of the values, a `kind = "indicator"` asset, or
                                     NULL. It takes the colour of the shuffle icon */
    int (*value)(const struct rv_context *ctx);           /* the value now, from 0 */
    void (*set)(const struct rv_context *ctx, int value); /* the listener chose `value` */
    /* 0 leaves the control out; NULL: always there. Asked when the centre button gets
     * to it. */
    int (*available)(const struct rv_context *ctx);
    /* What the control is for: MediaKind_Music, MediaKind_Podcast and the other kinds of
     * osos-2.0.5.h, joined with |. It shows while an item of one of them plays. 0: for all. */
    uint32_t kinds;
};

/* Apple's controls on Now Playing after the song position. */
enum rv_stock_control {
    RV_STOCK_CONTROL_GENIUS,
    RV_STOCK_CONTROL_RATING,
    RV_STOCK_CONTROL_SHUFFLE,
    RV_STOCK_CONTROL_COUNT
};
/* Whether the centre button of Now Playing stops at one of Apple's controls. It leaves
 * the rating and the shuffle setting as they are. Holds until the iPod restarts: call it
 * from `setting_changed`. The last call counts when several extensions make it. UI
 * task. */
int (rv_stock_control_show)(rv_extension_handle self, enum rv_stock_control which, int shown);
/* 1 unless an extension hid it. An interface that draws Now Playing reads it. UI task. */
int (rv_stock_control_shown)(rv_extension_handle self, enum rv_stock_control which);

/* Returned by a module's entry and defined with RV_DESCRIPTOR; everything it points to lives as long as the
 * module is loaded. The main module's declares everything. A screen or
 * manual module's declares only its own hooks, screens and unload: the core
 * binds and registers them when it loads and drops them when it unloads, so
 * a screen module's screens, and the code they call, take no memory until one
 * of them is opened. Its screen ids are the ones its manifest entry lists.
 * A module with a screen kind the core does not know fails to load. */
struct rv_descriptor {
    uint32_t size; /* sizeof(struct rv_descriptor) when built */
    /* The size of each struct the descriptor leads to, as the module was
     * built. Core 3.0 does not read them. A later core whose structs have grown
     * can tell from them how to read this module's tables. */
    uint16_t setting_size, row_size, screen_size, entry_size, context_row_size;
    uint16_t indicator_size, pane_size, pane_extra_size, background_size, bitmap_size;
    uint16_t control_size, unused;
    const struct rv_hook *hooks;
    uint32_t hook_count;
    const struct rv_setting *settings;
    uint32_t setting_count;
    void (*unload)(void); /* before the hooks are unbound; may be NULL */
    /* After a setting changed, whether from a row, a choice or slider screen or
     * the extension's own write; RV_SETTING_KEY_ALL once the main module has
     * loaded and after Reset All Settings. At the start of the iPod that call
     * comes before Apple's player, library and settings exist: see `ready`. UI
     * task; may be NULL. */
    void (*setting_changed)(uint16_t key);
    const struct rv_screen *screens;
    uint32_t screen_count;
    const struct rv_menu_entry *entries;
    uint32_t entry_count;
    const struct rv_indicator *indicators;
    uint32_t indicator_count;
    /* A table of the module's own functions for the extension's other modules,
     * read with rv_module_service; may be NULL. */
    const void *service;
    /* The events the manifest lists for the module (rv_events.h). UI task. */
    void (*event)(uint32_t event, uint32_t value);
    /* Once per start of the iPod, when Apple's software is up and the music
     * library is loaded: before the first screen opens and before any timer,
     * post or event. Calls that return RV_NOT_READY while the iPod starts work
     * from here on. rv_ui_push, rv_stock_screen_open and the
     * library reload need an open screen and still return it. The first
     * menu waits for this callback: put long work in a timer. The main
     * module's only. UI task; may be NULL. */
    void (*ready)(void);
    const struct rv_control *controls;
    uint32_t control_count;
};

/* The section rvx-pack reads the descriptor from. A host build has none. */
#ifdef __arm__
#define RV_DESCRIPTOR_SECTION __attribute__((section(".rv_descriptor"), used))
#else
#define RV_DESCRIPTOR_SECTION
#endif

/* Defines the module's descriptor `name_`, which its entry returns:
 * RV_DESCRIPTOR(extension, RV_HOOKS(hooks), .unload = unload); */
#define RV_DESCRIPTOR(name_, ...)                                                              \
    static const struct rv_descriptor name_ RV_DESCRIPTOR_SECTION = {                          \
        .size = sizeof(struct rv_descriptor),                                                  \
        .setting_size = sizeof(struct rv_setting),                                             \
        .row_size = sizeof(struct rv_row),                                                     \
        .screen_size = sizeof(struct rv_screen),                                               \
        .entry_size = sizeof(struct rv_menu_entry),                                            \
        .context_row_size = sizeof(struct rv_context_row),                                     \
        .indicator_size = sizeof(struct rv_indicator),                                         \
        .control_size = sizeof(struct rv_control),                                             \
        .pane_size = sizeof(struct rv_pane),                                                   \
        .pane_extra_size = sizeof(struct rv_pane_extra),                                       \
        .background_size = sizeof(struct rv_background),                                       \
        .bitmap_size = sizeof(struct rv_bitmap) __VA_OPT__(, ) __VA_ARGS__}

/* The extension itself, as the calls that change or own something take it. Defined
 * by RV_EXTENSION, for every file of the module. */
extern rv_extension_handle rv_self;

/* Everything a module needs besides its tables and functions: the descriptor, the
 * entry that returns it and rv_self.
 * RV_EXTENSION(RV_SCREENS(screens), RV_ENTRIES(entries), .ready = ready);
 * A module whose entry has work of its own defines rv_module_entry and uses
 * RV_DESCRIPTOR. */
#define RV_EXTENSION(...)                                                                      \
    RV_DESCRIPTOR(rv_extension_descriptor __VA_OPT__(, ) __VA_ARGS__);                         \
    rv_extension_handle rv_self;                                                               \
    const struct rv_descriptor *rv_module_entry(rv_extension_handle self);                     \
    const struct rv_descriptor *rv_module_entry(rv_extension_handle self)                      \
    {                                                                                          \
        rv_self = self;                                                                        \
        return &rv_extension_descriptor;                                                       \
    }                                                                                          \
    extern rv_extension_handle rv_self

/* Core services. Each is an export of the library `core`, which rv.mk hands
 * every build: a call becomes an import the loader fills in by name when the
 * module loads. The name stands in parentheses so the guard rv.mk generates
 * for an export newer than the manifest's api (core.toml, `since`) leaves
 * the declaration alone; such an export is weak, and a bare call to it fails
 * to compile: use RV_OPTIONAL, or test it and call `(name)(...)`. The rv_
 * prefix belongs to the core and the SDK's inline helpers. UI task unless
 * said otherwise. */

/* Bind beyond the descriptor; unbind only what rv_hook_bind bound (the
 * descriptor's hooks are unbound by the loader). A handler the extension
 * already has at the site returns RV_ALREADY_BOUND and binds nothing. A
 * handler may unbind itself once its rv_hook_next has returned: the core
 * reads nothing of the hook after the call. An unbind does not wait for a
 * handler that runs on another task: free what the handler reads, and unload
 * its module, only once it has returned (docs/hook-sites.md). */
int (rv_hook_bind)(rv_extension_handle self, const struct rv_hook *hook);
int (rv_hook_unbind)(rv_extension_handle self, const struct rv_hook *hook);
/* Continue a filter chain; pass 0 for the arguments the site lacks. Any
 * task. `next` is valid during the handler call only. */
uint32_t (rv_hook_next)(const void *next, uint32_t a, uint32_t b, uint32_t c, uint32_t d,
                        uint32_t e, uint32_t f);

/* A bool or int setting: its value, the declared fallback when the store
 * has none. rv_setting_int_set clamps to the declared minimum and maximum (0
 * and 1 for a bool; a multi-choice keeps only its labels' bits) and stores;
 * when the value changed it redraws the rows that show it and calls
 * setting_changed. Inside the main module's entry the declarations are
 * not known yet: no fallback, no clamp, no callback. */
int32_t (rv_setting_int_get)(rv_extension_handle self, uint16_t key);
int (rv_setting_int_set)(rv_extension_handle self, uint16_t key, int32_t value);
/* Any setting as bytes, for strings and blobs: rv_setting_read copies at most
 * `capacity` bytes and returns how many, 0 when absent; rv_setting_write
 * stores at most 255 bytes and calls setting_changed when they changed.
 * Neither applies a fallback. The core's keys are refused. */
uint32_t (rv_setting_read)(rv_extension_handle self, uint16_t key, void *out, uint32_t capacity);
int (rv_setting_write)(rv_extension_handle self, uint16_t key, uint8_t type, const void *data,
                       uint32_t bytes);
/* Writes the extensions' unsaved settings and logs and Apple's alarms to
 * disk. It leaves Apple's own settings and menu items (rv_stock_setting_set,
 * rv_stock_menu_item_set, rv_stock_date_time_set) unwritten. The iPod saves
 * those before sleep. RV_DISK_ERROR when a setting of this extension is
 * still unwritten: the core tries again at the next save. */
int (rv_setting_flush)(rv_extension_handle self);

/* Apple's own settings, each with the values below. A set changes
 * the setting as Settings does, updates Settings' rows and is saved before
 * sleep. RV_BAD_ARGUMENT for an unknown id or a value outside its range, also
 * for a set of VOLUME_CEILING; RV_READ_ONLY for a Volume Limit change while
 * the combination lock is on; RV_NOT_READY before `ready`; RV_NOT_FOUND when Apple holds
 * a value the list lacks. UI task. */
enum rv_stock_setting {
    RV_STOCK_SETTING_NONE,
    RV_STOCK_SETTING_SHUFFLE,         /* 0 Off, 1 Songs, 2 Albums */
    RV_STOCK_SETTING_REPEAT,          /* 0 Off, 1 One, 2 All */
    RV_STOCK_SETTING_SOUND_CHECK,     /* 0 Off, 1 On */
    RV_STOCK_SETTING_EQ,              /* the row of Settings > EQ, 0 Off, below
                                         RV_STOCK_EQ_COUNT */
    RV_STOCK_SETTING_VOLUME_LIMIT,    /* a volume level up to VOLUME_CEILING, which is Off */
    RV_STOCK_SETTING_VOLUME_CEILING,  /* the loudest volume level; read only */
    RV_STOCK_SETTING_AUDIOBOOK_SPEED, /* -1 Slower, 0 Normal, 1 Faster */
    RV_STOCK_SETTING_RADIO_REGION,    /* 0 Americas, 1 Asia, 2 Australia, 3 Europe, 4 Japan */
    RV_STOCK_SETTING_BACKLIGHT,       /* seconds: 0 Always Off, 2, 5, 10, 20, 30;
                                         -1 Always On; a get can return 15 */
    RV_STOCK_SETTING_BRIGHTNESS,      /* 0 to 100 */
    RV_STOCK_SETTING_CLICKER,         /* 0 Off, 1 speaker, 2 headphones, 3 both */
    RV_STOCK_SETTING_CLOCK_24H,       /* 0 12-hour, 1 24-hour */
    RV_STOCK_SETTING_TIME_IN_TITLE,   /* 0 Off, 1 On */
    RV_STOCK_SETTING_TIME_ZONE,       /* the row of Settings > Date & Time > Time Zone,
                                         below RV_STOCK_TIME_ZONE_COUNT; changing it
                                         moves the clock.
                                         RV_NO_MEMORY when the heap cannot hold
                                         Apple's zone list */
    RV_STOCK_SETTING_DAYLIGHT_SAVING, /* 0 Off, 1 On; changing it moves the clock an hour */
    RV_STOCK_SETTING_SORT_BY,         /* Contacts: 0 First Name, 1 Last Name */
    RV_STOCK_SETTING_LANGUAGE,        /* the row of Settings > Language, below
                                         RV_STOCK_LANGUAGE_COUNT */
    RV_STOCK_SETTING_EU_VOLUME_LIMIT, /* 0 Off, 1 On. It moves VOLUME_CEILING. RV_NOT_FOUND on
                                         an iPod whose Settings lack it */
};
/* How many rows Apple's lists hold. */
enum {
    RV_STOCK_EQ_COUNT = 23,
    RV_STOCK_LANGUAGE_COUNT = 21,
    RV_STOCK_RADIO_REGION_COUNT = 5,
    RV_STOCK_TIME_ZONE_COUNT = 205,
    RV_ALARM_REPEAT_COUNT = 7,
    RV_ALARM_LABEL_COUNT = 23,
};
int (rv_stock_setting_get)(enum rv_stock_setting setting, int32_t *value);
int (rv_stock_setting_set)(rv_extension_handle self, enum rv_stock_setting setting, int32_t value);

/* Apple's alarms, in the order of Extras > Alarms, calendar
 * alarms included. `time` is the next ring in local wall-clock seconds since
 * 1970. A change works as the alarm screen does, and the alarms are saved
 * before sleep. rv_alarm_add writes the new alarm's index to `index`, which
 * may be NULL. RV_BAD_ARGUMENT for an index or field out of range;
 * RV_READ_ONLY for a change of a calendar alarm, which comes from a synced
 * calendar; RV_CONFLICT while Apple's alarm screen edits an alarm;
 * RV_NOT_READY before `ready`, when rv_alarm_count is 0;
 * RV_NO_MEMORY when rv_alarm_add cannot create the alarm. UI task.
 *
 * An index holds within one callback. A ringing alarm leaves the list until
 * it is dismissed or snoozed. A snoozed or repeating one returns as the last
 * alarm. A Once alarm is deleted after it rings or when the clock moves past
 * it. To change an alarm later, find it again by its time, repeat and label.
 * An added alarm is an ordinary alarm of Extras > Alarms. It stays when the
 * extension is turned off or removed. */
struct rv_alarm {
    uint32_t time;
    uint8_t on;
    uint8_t repeat;   /* 0 Once, 1 Daily, 2 Weekdays, 3 Weekends, 4 Weekly, 5 Monthly,
                         6 Yearly; below RV_ALARM_REPEAT_COUNT */
    uint8_t label;    /* Apple's alarm labels, 0 Wake Up, below RV_ALARM_LABEL_COUNT */
    uint8_t calendar; /* 1 for a calendar alarm */
    int16_t tone;     /* of rv_alarm_tone_name, -1 none */
    int16_t playlist; /* the playlist's row in Music > Playlists less one, -1 none */
};
int (rv_alarm_count)(void);
int (rv_alarm_get)(int index, struct rv_alarm *alarm);
int (rv_alarm_set)(rv_extension_handle self, int index, const struct rv_alarm *alarm);
int (rv_alarm_add)(rv_extension_handle self, const struct rv_alarm *alarm, int *index);
int (rv_alarm_remove)(rv_extension_handle self, int index);
/* The alarm a canvas in place of RV_STOCK_SCREEN_ALARM_DATE or _TIME is for. rv_alarm_set
 * changes that one although Apple's screen below edits it. RV_NOT_FOUND without one. */
int (rv_alarm_chosen)(int *index);
/* Apple's alarm sounds: how many, and the name of one into `out`, cut at a
 * character boundary and NUL-terminated within `capacity`. Returns the bytes
 * written before the NUL; "" for an index out of range. */
int (rv_alarm_tone_count)(void);
uint32_t (rv_alarm_tone_name)(int index, char *out, uint32_t capacity);
/* The Sleep Timer of Extras > Alarms: its choices (0 is Off), each one's
 * minutes, the choice set and its minutes left (0 while Off), and a new
 * choice, which starts the countdown. RV_BAD_ARGUMENT for a choice out of
 * range; rv_sleep_timer_minutes returns -1 for one. RV_NOT_READY, a count of 0
 * and -1 before `ready`. UI task. */
int (rv_sleep_timer_count)(void);
int (rv_sleep_timer_minutes)(int choice);
int (rv_sleep_timer_get)(int *choice, uint32_t *minutes_left);
int (rv_sleep_timer_set)(rv_extension_handle self, int choice);

/* Whether an item of Apple's Main Menu or Music Menu shows, by its RV_MAIN_ or
 * RV_MUSIC_ id (rv_menus.h): 0 hidden, 1 shown. A set works as
 * Settings > Main Menu or Music Menu does. RV_BAD_ARGUMENT for another id or
 * a value other than 0 and 1; RV_UNSUPPORTED for an item this iPod keeps no
 * saved setting for, such as Rentals; RV_NOT_READY before `ready`. UI task. */
int (rv_stock_menu_item_get)(uint32_t item, int32_t *shown);
int (rv_stock_menu_item_set)(rv_extension_handle self, uint32_t item, int32_t shown);

/* The iPod's local date and time. */
struct rv_date_time {
    uint16_t year;   /* 2000 to 2099 */
    uint8_t month;   /* 1 to 12 */
    uint8_t day;     /* 1 to 31 */
    uint8_t hour;    /* 0 to 23 */
    uint8_t minute;  /* 0 to 59 */
    uint8_t second;  /* 0 to 59 */
    uint8_t weekday; /* 0 Sunday to 6 Saturday; a set ignores it */
};
/* A set works as Settings > Date & Time does. RV_BAD_ARGUMENT for NULL or a
 * date that does not exist, RV_NOT_READY for a set before `ready`. UI task. */
int (rv_stock_date_time_get)(struct rv_date_time *now);
int (rv_stock_date_time_set)(rv_extension_handle self, const struct rv_date_time *now);

/* A row of Settings > Date & Time > Time Zone. */
struct rv_time_zone {
    char city[48];           /* the row's city as Settings shows it */
    int16_t minutes;         /* standard time east of UTC */
    uint8_t daylight_saving; /* 1 while the zone keeps daylight saving now */
    uint8_t region;          /* 1 Africa, 2 Asia, 3 Australia, 4 Atlantic, 5 Europe,
                                6 North America, 7 Pacific, 8 South America */
};
/* RV_BAD_ARGUMENT for NULL or a row of RV_STOCK_TIME_ZONE_COUNT and up;
 * RV_NO_MEMORY when the heap cannot hold Apple's zone list; RV_NOT_READY before
 * `ready`. UI task. */
int (rv_stock_time_zone)(int32_t row, struct rv_time_zone *zone);

/* Zeroed memory from the Apple heap, counted against the extension. On a
 * core that turns extensions off while it runs, what is not freed when the
 * extension unloads is freed after its unload callbacks, so nothing outside
 * it may point there by then. Any task, outside an interrupt and outside
 * rv_irq_save: the heap takes a blocking lock. A block that holds colour
 * roles (rv_ui_look_set), an asset provider (rv_asset_provider_set) or
 * the text of a reload offer (rv_media_library_reload_offer) is freed on the
 * UI task. */
void *(rv_alloc)(rv_extension_handle self, uint32_t bytes);
void (rv_free)(rv_extension_handle self, void *block);
/* Bytes free on the Apple heap at the call, across all its free blocks.
 * The largest single block may be smaller. Any task. */
uint32_t (rv_heap_free_bytes)(void);

/* Masks IRQ and FIQ and returns the state before; rv_irq_restore puts that
 * state back. For a handoff to an interrupt or audio handler that must not
 * see it half done, such as swapping a coefficient table; keep the masked
 * stretch to a few instructions. Any task. */
uint32_t (rv_irq_save)(void);
void (rv_irq_restore)(uint32_t state);

/* Manual-trigger modules by their index in the manifest. rv_module_load
 * returns RV_OK at once for a loaded module; rv_module_unload releases it,
 * and it unloads once no screen of it is open and its preload class does
 * not keep it (docs/modules.md). A module that lists events loads on the
 * UI task. A call from the module's own code
 * unloads it within a second, after that code has returned; an
 * rv_module_load before then keeps it loaded. Call it from another module
 * only while no code of the unloading module waits on the stack, such as a
 * service function of it that called out. */
int (rv_module_load)(rv_extension_handle self, uint32_t module);
void (rv_module_unload)(rv_extension_handle self, uint32_t module);
/* The `service` of the module at `module` in the manifest, 0 for main, or
 * NULL while it is not loaded. Modules share no symbols, so this is how
 * one calls another: main reaches a manual module between its rv_module_load
 * and rv_module_unload, and that module reaches main's table, valid for as
 * long as the extension is loaded, from its own entry. One module owns
 * each load and unload pair. */
const void *(rv_module_service)(rv_extension_handle self, uint32_t module);
/* The `service` of the main module of the loaded extension with manifest
 * id `id`, or NULL while no such extension runs or it has none. Use it at
 * once: on a core that turns extensions off while it runs, the table goes
 * when that extension unloads. For a dependency the caller can live
 * without; a required one is a library. */
const void *(rv_extension_service)(const char *id);

/* rv_timer_start calls `callback(arg)` once on the UI task, after `ms`.
 * rv_timer_repeat calls it every `ms`, and waits while the screen is dark
 * unless the manifest lists the capability `background` (docs/events.md).
 * NULL when the heap is full.
 * rv_timer_stop stops `*timer` when it runs and sets it to NULL. A timer of
 * rv_timer_start ends by itself once it fired. Its handle is stale then, and
 * stopping it may stop a newer timer of the extension: its callback sets the
 * stored handle to NULL first. The core stops a module's timers before the
 * module unloads. UI task. */
struct rv_timer *(rv_timer_start)(rv_extension_handle self, uint32_t ms,
                                  void (*callback)(void *arg), void *arg);
struct rv_timer *(rv_timer_repeat)(rv_extension_handle self, uint32_t ms,
                                   void (*callback)(void *arg), void *arg);
void (rv_timer_stop)(rv_extension_handle self, struct rv_timer **timer);
/* Calls `callback(arg)` once on the UI task, soon after the call.
 * For a callback of another task, such as an accessory, USB or PCM callback,
 * that needs a service of the UI task. The core queues up to 8 calls for all
 * extensions and runs them in order. RV_NO_MEMORY when the queue is full. A
 * `callback` and `arg` pair that already waits is not queued twice, and the
 * call returns RV_OK: a callback that posts for every packet takes one
 * place. `callback` may call any service of the UI task, rv_ui_post too; a
 * call it posts runs after the ones that already wait. The core drops the
 * waiting calls whose `callback` or `arg` lies in a module that unloads. Any
 * task. Not in an interrupt handler and not between rv_irq_save and
 * rv_irq_restore: the call takes Apple's timer locks. A lock may wait. */
int (rv_ui_post)(rv_extension_handle self, void (*callback)(void *arg), void *arg);

/* Screens by id, from code on the UI task: rows, timers, hooks there.
 * rv_ui_push opens one above the top screen, loading the screen's module
 * first; `arg` reaches the screen's callbacks as ctx->arg. RV_NOT_FOUND
 * for an unknown id, RV_BAD_CONTEXT inside a draw callback, RV_NOT_READY while the iPod
 * is locked, over a lock screen and before the first screen is open. rv_ui_pop closes the extension's top screen;
 * a screen another one covers closes when it is on top again. When rv_ui_push asks for it before that, its `closed` and `released`
 * run and a new one opens. rv_ui_pop takes no screen id: code that closes one
 * screen from a timer or an event calls rv_ui_close.
 * rv_ui_close closes the extension's open screen `screen` wherever it is
 * among the open screens: at once on top, and when it is on top
 * again while another screen covers it. Of several open screens with the id
 * it closes the newest. RV_NOT_FOUND when no screen with the id is open. */
int (rv_ui_push)(rv_extension_handle self, const char *screen, void *arg);
void (rv_ui_pop)(rv_extension_handle self);
int (rv_ui_close)(rv_extension_handle self, const char *screen);
/* Whether the extension's screen `screen` is the one in use: open, on top and
 * not closing. Any of its screens for NULL. */
int (rv_ui_screen_is_top)(rv_extension_handle self, const char *screen);
/* The battery. Set `size` before the call. The first call starts the measurement, and
 * the percentage settles within a minute. RV_EVENT_BATTERY tells of a change. UI task. */
struct rv_battery {
    uint32_t size;
    int8_t percent;     /* 0 to 100 in steps of 1, -1 while the iPod has no reading */
    uint8_t plugged_in; /* on external power */
    uint8_t charging;   /* 0 on external power too, once the battery is full */
    uint8_t reserved;
};
int (rv_battery_get)(struct rv_battery *out);
/* 1 while the canvas in front asks for the main loop's fast rhythm: its tick_ms is
 * under 33, the Smooth Motion switch of its extension is on and the backlight is on.
 * With the backlight on it is 1 too while two canvases move by RV_TRANSITION_COVER or a
 * later one, or by a slide with an edge, a curve or a time of its own. That needs no
 * switch.
 * For the extension that times the main loop. UI task. */
int (rv_ui_smooth_motion_active)(void);
/* Changes `tick_ms` of the extension's canvas in front: 0 stops the tick, 1 to
 * 65535 starts it again. elapsed_ms counts from the call. The value lasts until
 * the canvas closes. RV_NOT_FOUND when the canvas in front is not the
 * extension's or has no `tick`. Start a fast tick when an animation begins and
 * stop it when the animation ends: a stopped tick costs no battery. UI task. */
int (rv_ui_tick_set)(rv_extension_handle self, uint32_t ms);
/* 1 while a screen that can wait should not open by itself: a game or an app, a
 * video, a question before a video or a lock screen is on top, or the iPod is
 * locked. Ask before opening a tip or a message from a timer or an event. The answer is advice:
 * rv_ui_push still opens a screen, except while the iPod is locked. A screen over a
 * game ends the game. Under a screen over a video the video plays on, and its
 * picture comes back only when the listener opens the video again. UI task. */
int (rv_ui_popup_should_wait)(void);
/* Redraws the rows of screen `screen` whose text changed and asks a list's
 * `available` again, or that of a choice screen's setting. A choice screen
 * keeps the highlighted position when rows come or go. NULL reads every open
 * screen of the extension again, the panes that last showed a row of it
 * (caption_text, line_text, number_text, bitmap_for, badge_for and
 * caption_setting) and its status indicators. It also asks the `available` of
 * its menu rows. */
void (rv_ui_refresh)(rv_extension_handle self, const char *screen);
/* Highlight a dynamic-list row, clamped to its current count. If covered
 * by another screen, apply on return. An empty list has no selection. */
void (rv_ui_highlight)(rv_extension_handle self, const char *screen, uint32_t row);
/* Redraws the canvas on top when it is the extension's: `rect` of it, in
 * its coordinates, or the whole canvas for NULL. The draw callback runs
 * with rv_gfx_clip at the rectangle. A call from the draw callback asks for
 * the next frame: an animation that ends each draw with it draws in
 * every turn of the UI loop. */
void (rv_ui_invalidate)(rv_extension_handle self, const struct rv_rect *rect);
/* Redraws everything on screen, for a change that touched colours or
 * artwork the stock views already drew. */
void (rv_ui_redraw)(rv_extension_handle self);
/* How many times rv_ui_redraw has run this boot: it changes whenever the
 * colours or the stock artwork may have changed, for an extension that
 * keeps something made from them. Any task. */
uint32_t (rv_ui_redraw_count)(void);
/* The look of the pages extensions draw. `colors` are the colour roles
 * rv_gfx_color reads, RV_COLOR_ROLE_COUNT values. `radius` and `margin` are the
 * shape of the selection bar: its corner radius, 0 for the square bar, and the
 * pixels it keeps from the screen's edges. */
struct rv_look {
    uint32_t size; /* sizeof(struct rv_look) */
    const rv_color *colors;
    uint8_t radius, margin;
    uint16_t reserved;
};
/* Sets the whole look, NULL gives it up. The struct is copied, `colors` is read
 * for as long as it is set. The core drops the colours when the block or the
 * module that holds them goes, and the look when the extension unloads.
 *
 * A theme and an interface can each hold a look at the same time. An extension
 * with the capability `interface` sets the interface's, any other one the
 * theme's. The interface's look shows while it is set, with its own shape.
 * Without `colors` it keeps the theme's colours, and a theme without `colors`
 * the stock ones. RV_ALREADY_BOUND while another extension of the same sort
 * holds one. RV_BAD_ARGUMENT for a wrong `size` or a `reserved` other than 0.
 *
 * Everything on screen draws again. Apple's lists do not change with it: a theme
 * reshapes those itself. UI task. */
int (rv_ui_look_set)(rv_extension_handle self, const struct rv_look *look);
/* The shape of the selection bar that shows, all zero for the square bar.
 * `padding` is rv_ui_selection_padding(radius). */
struct rv_selection_shape {
    uint8_t radius, margin, padding, reserved;
};
void (rv_ui_selection_shape)(struct rv_selection_shape *out);
/* How far text moves in from where it starts on a square bar: 3 pixels at
 * radius 11, where the corners reach the text's height. */
static inline uint8_t rv_ui_selection_padding(uint8_t radius)
{
    return radius > 6 ? (uint8_t)((3 * (radius - 6) + 2) / 5) : 0;
}
/* The id of the stock view a view of a picture pane was copied from, for
 * a hook that tells views apart by their stock id (View_id): the 142 x 87,
 * 130 x 128, 146 x 110 and 132 x 145 panes are copies of Apple templates
 * whose views take new ids. `view` itself for every other view. */
uint32_t (rv_ui_stock_view)(uint32_t view);

/* A string resource id for a stock or extension text, for a place in Apple's
 * UI that names its text by resource id, such as a row of a table a hook
 * extends. The id follows the language. One of the extension's 4,096 ids; the
 * text is freed with the extension. 0 for missing or empty text or when the
 * ids or the heap run out. */
uint32_t (rv_resource_text)(rv_extension_handle self, rv_text_id id);
/* A bitmap resource id that resolves to a copy of the BMap `bmap`, for a
 * place in Apple's UI that names its bitmap by resource id, such as a
 * bitmap view's property. One of the extension's 4,096 ids; the copy is
 * freed with the extension. 0 for a partial BMap or when the ids or the
 * heap run out. */
uint32_t (rv_resource_bmap)(rv_extension_handle self, const void *bmap);
/* Stores the BMap `bmap` behind `id`, an id rv_resource_bmap returned to this
 * extension. One of the same size is copied over the old copy in place,
 * and the views on it draw the new pixels when they next redraw; one of
 * another size replaces the copy, so no view may show `id` until the call
 * returns. 1 when stored; 0 for a partial BMap, another extension's id or
 * when the heap runs out. */
int (rv_resource_bmap_update)(rv_extension_handle self, uint32_t id, const void *bmap);

/* Assets from manifest.toml by name. rv_asset_load returns the decoded asset
 * in a block from rv_alloc, *bytes its size, or NULL when it is missing,
 * damaged or does not fit; free it with rv_free. A preloaded asset is copied
 * from RAM. rv_asset_read copies up to `bytes` from `offset` of an asset
 * stored raw (compress = false), *got the count; RV_BAD_ARGUMENT for a
 * compressed one, RV_NOT_FOUND when it is missing, RV_DISK_ERROR when it is
 * unreadable. */
void *(rv_asset_load)(rv_extension_handle self, const char *name, uint32_t *bytes);
int (rv_asset_read)(rv_extension_handle self, const char *name, uint32_t offset, void *out,
                    uint32_t bytes, uint32_t *got);
/* Before the core decodes a bitmap asset for a Settings pane or a canvas
 * it asks `provider` (rv_theme.h; any function may be NULL, and a
 * replacement needs replacement and replacement_read) for a replacement,
 * and offers what it decoded itself for adjustment. The table and its
 * functions live in the main module or the heap: the core releases the
 * provider when the module or block holding the table goes.
 * A replacement is counted to the holder's memory. One extension at a
 * time: RV_ALREADY_BOUND while another holds it; NULL releases. Setting
 * or releasing it decodes the bitmaps on screen again. */
int (rv_asset_provider_set)(rv_extension_handle self, const struct rv_asset_provider *provider);

/* Files. A name starts at one of these places:
 *
 *   presets/rock.bin       the extension's data folder
 *   cache:covers/a.bin     the extension's cache folder
 *   content:Themes/a.rvt   a folder the manifest lists in `content`
 *   asset:song             an asset with `compress = false, preload = "never"`
 *   firmware:              the booted firmware image
 *   /iPod_Control/...      the disk from its root
 *
 * "/" and "\" both separate the parts. The extension can write in its data
 * and cache folders, and on the disk where the manifest's `writes` says so.
 * The cache folder is for what the extension can make again: the user may
 * delete it at any time. Nothing under
 * /Reprise opens by a disk name.
 *
 * Opening an asset reads no disk. Its first read opens the file, on the task
 * that reads, and returns what went wrong there.
 *
 * Results of every call here: RV_BAD_ARGUMENT for a bad name, place, handle or
 * mode. RV_NOT_FOUND when the file or a folder above it is missing.
 * RV_READ_ONLY for a write to a place or a handle that is only for reading.
 * RV_CONFLICT when the file is open in a way that excludes this one, or when
 * another task is in a call on the handle. RV_NO_MEMORY. RV_DISK_ERROR for
 * every other failure, a full disk too.
 *
 * Any task, not in an interrupt handler. A call waits while a hard disk
 * starts, about two seconds: use rv_file_async for that on the UI task. */

/* Opens a file. RV_FILE_WRITE keeps what the file holds and starts at offset 0.
 * To append, seek to rv_file_size. To replace a file, delete it first. *file is
 * NULL after an error. The core closes what is still open when the extension
 * unloads. When disk mode starts, the core closes every file on the disk: a
 * later call on the handle returns RV_DISK_ERROR, and rv_file_close is still
 * due. */
int (rv_file_open)(rv_extension_handle self, const char *name, enum rv_file_mode mode,
                   struct rv_file **file);
/* Reads up to `bytes` from the handle's position and moves it. RV_OK with *got
 * below `bytes` at the end of the file, 0 past it. */
int (rv_file_read)(rv_extension_handle self, struct rv_file *file, void *out,
                   uint32_t bytes, uint32_t *got);
/* Writes at the handle's position and moves it. After an error the file may
 * hold a part of the data. */
int (rv_file_write)(rv_extension_handle self, struct rv_file *file, const void *data,
                    uint32_t bytes);
/* Moves the position to `offset`. RV_BAD_ARGUMENT past the end of the file. */
int (rv_file_seek)(rv_extension_handle self, struct rv_file *file, uint32_t offset);
int (rv_file_size)(rv_extension_handle self, struct rv_file *file, uint32_t *bytes);
/* Waits for a call of another task on the handle. NULL is allowed. */
void (rv_file_close)(rv_extension_handle self, struct rv_file *file);
int (rv_file_delete)(rv_extension_handle self, const char *name);
/* Calls `each` for every entry of a folder until it returns 0. "" is the data
 * folder, "cache:" the cache folder, "content:Themes" a content folder, "/" the disk. `entry` is the name
 * alone and valid during the call. `each` must not delete or create entries of
 * the folder. RV_OK also for a missing folder, which has no entries. */
int (rv_file_list)(rv_extension_handle self, const char *name,
                   int (*each)(const char *entry, int is_folder, void *arg), void *arg);

/* Runs `work(arg)` on the core's file task and then `done(arg, result)` on the
 * UI task, with what `work` returned. The screen keeps running while the disk
 * starts. `done` may be NULL.
 *
 * `work` may call rv_file_*, rv_asset_read, rv_format, rv_log_write, rv_irq_save and
 * rv_irq_restore, and nothing that waits for the UI task or belongs to it. All
 * extensions share the task: a long `work` holds the others, and a sleep waits
 * up to 10 seconds for it. A call on a handle returns RV_CONFLICT while `work`
 * is in one on the same handle.
 *
 * The same work, done and arg that still wait are not queued twice. A second
 * call with RV_FILE_WHEN_NOW ends the wait for the disk. During disk mode the
 * work waits for its end.
 *
 * `work` and `done` are functions of loaded modules of the extension, else
 * RV_BAD_ARGUMENT. It is also returned for a module that is loading or
 * unloading, so not in the module's entry. When a module unloads, the core
 * first runs its work of RV_FILE_WHEN_DISK_RUNS with its `done`, and cancels the
 * rest. RV_NO_MEMORY. UI task. */
int (rv_file_async)(rv_extension_handle self, enum rv_file_when when,
                    int (*work)(void *arg), void (*done)(void *arg, int result),
                    void *arg);
/* Drops the extension's work with this `arg`, without its `done`. NULL drops the
 * work that was given NULL. Waits for one that runs. After the call `arg` can be
 * freed. UI task. */
void (rv_file_async_cancel)(rv_extension_handle self, const void *arg);

/* Text into `out`, NUL-terminated within `capacity`; the length. A number
 * with thousands separators ("12,345"); bytes as KB or MB with one decimal
 * ("6.0 KB"). Any task. */
uint32_t (rv_format_number)(char *out, uint32_t capacity, uint32_t value);
uint32_t (rv_format_size)(char *out, uint32_t capacity, uint32_t bytes);
/* rv_vformat of rv_libc.h, which calls this in an extension. Any task. */
uint32_t (rv_format_args)(char *out, uint32_t capacity, const char *format, va_list args);
/* The text of `id` in the iPod's language (rv_text.h, docs/translations.md):
 * a key of the extension's translations/en.toml, or one of the core's
 * words. "" for 0 and for an id the pool lacks. The pointer stays valid
 * while the extension is loaded, across language switches; a switch leaves it
 * on the old language and a new call gives the new one. Any task. */
const char *(rv_text)(rv_extension_handle self, rv_text_id id);
/* The iPod's locale as Apple names it, such as "en_US" or "de_DE", or the
 * tag of rv_language_set. Any task. */
const char *(rv_text_locale)(void);
/* A language Apple lacks: `tag`, such as "uk_UA" (2 to 7 characters),
 * replaces the iPod's locale, so the core and every extension read the pools
 * of that tag, then its language, then English. Apple's language preference
 * stays as stored. A NULL tag returns to Apple's language. On a core that
 * unloads extensions, the tag ends when the extension unloads. RV_CONFLICT
 * while another extension holds a tag, RV_BAD_ARGUMENT for a bad tag. UI
 * task. */
int (rv_language_set)(rv_extension_handle self, const char *tag);

/* A song, video, podcast episode or audiobook of the library. Declare one and let a
 * call fill it: rv_player_item, rv_media_record_item, `get` of a selection. It holds
 * nothing to free and can be copied. The rv_media_item_ calls of rv_media.h read it. Use
 * it in the callback that got it: a library reload frees the record behind it. */
struct rv_media_item {
    uintptr_t opaque[6];
};

/* The texts of an item, for rv_media_item_text. */
enum rv_media_text {
    RV_MEDIA_TEXT_TITLE,
    RV_MEDIA_TEXT_ARTIST,
    RV_MEDIA_TEXT_ALBUM,
    RV_MEDIA_TEXT_GENRE,
    RV_MEDIA_TEXT_COMPOSER,
};

/* What a list or a row stands for: one item, or the songs of an album, an artist or
 * a list. `item` is set for one song, episode, audiobook or video. `count` and `get`
 * return an rv_result. `get` fills `out`, whatever it held. After a failure `out` is an
 * item that is not valid, and the core leaves that item out. The core runs both with the
 * player locked. `owner` and `value` belong to who made the selection.
 *
 * In ctx->selection the first `count` of an album or artist walks the library, so it
 * belongs in the row's action and not in its `available`. The songs of an album or
 * artist end when the action returns. A screen the action opens keeps them in its
 * own ctx->selection until the next menu. `count` and `get` return RV_CONFLICT
 * after that. */
struct rv_media_selection {
    uint32_t size;
    const struct rv_media_item *item; /* NULL for more than one item */
    const void *owner;
    uint32_t value;
    int (*count)(const struct rv_media_selection *selection, uint32_t *count);
    int (*get)(const struct rv_media_selection *selection, uint32_t index,
               struct rv_media_item *out);
};

/* Apple's media lists. */
enum rv_media_list {
    RV_MEDIA_LIST_NONE,
    RV_MEDIA_LIST_SONGS,
    RV_MEDIA_LIST_ALBUMS,
    RV_MEDIA_LIST_PODCAST_EPISODES,
    RV_MEDIA_LIST_ARTISTS,
    RV_MEDIA_LIST_GENRES,
    RV_MEDIA_LIST_COMPOSERS,
    RV_MEDIA_LIST_PLAYLISTS,
    RV_MEDIA_LIST_PLAYLIST_CONTENTS, /* the songs of a playlist, or the lists in a folder */
    RV_MEDIA_LIST_PODCASTS,
    RV_MEDIA_LIST_ITUNES_U, /* the collections */
    RV_MEDIA_LIST_ITUNES_U_EPISODES,
    RV_MEDIA_LIST_AUDIOBOOKS,
    RV_MEDIA_LIST_AUDIOBOOK_CHAPTERS, /* the rows are chapters. The selection itself stands
                                       * for the audiobook: selection->item */
    RV_MEDIA_LIST_MOVIES,
    RV_MEDIA_LIST_TV_SHOWS,
    RV_MEDIA_LIST_TV_SEASONS,
    RV_MEDIA_LIST_TV_EPISODES,
    RV_MEDIA_LIST_MUSIC_VIDEO_ARTISTS,
    RV_MEDIA_LIST_MUSIC_VIDEOS, /* those of an artist, or all */
    RV_MEDIA_LIST_VIDEO_PLAYLISTS,
    RV_MEDIA_LIST_VIDEO_PLAYLIST_CONTENTS, /* the items of a playlist, or the lists in a
                                            * folder */
    RV_MEDIA_LIST_GENIUS,                  /* the songs of the last Start Genius */
    RV_MEDIA_LIST_RENTALS,                 /* the rented movies and the time left */
    RV_MEDIA_LIST_GENIUS_MIXES,
};
/* The rows of an Apple list as a selection. `model` is the LibraryModelRef of the
 * rows, as an Apple list holds it at MediaListController_model. The selection
 * borrows it. For SONGS, ALBUMS and PODCAST_EPISODES; RV_BAD_ARGUMENT for any other
 * list. The rows of ALBUMS are no media items: its `count` and `get` return
 * RV_UNSUPPORTED. */
int (rv_media_selection_model)(rv_extension_handle self, enum rv_media_list list,
                               const void *model, struct rv_media_selection *out);

/* What such a list shows, for a canvas that draws it. `selection` is the ctx->selection
 * of a screen in place of one of Apple's lists (rv_stock_screen_replace), or from
 * rv_media_selection_model. */
struct rv_media_list_info {
    uint32_t size;
    uint32_t count;    /* rows, with All, Genius and the actions */
    const char *title; /* as Apple's title bar: "Albums", the artist, the playlist. "" for a
                        * selection of rv_media_selection_model */
    uint8_t list;      /* enum rv_media_list */
    uint8_t reserved[3];
};
enum rv_media_row_kind {
    RV_MEDIA_ROW_KIND_ITEM,  /* a song, episode, audiobook, movie or video */
    RV_MEDIA_ROW_KIND_GROUP, /* an album, artist, genre, composer, podcast, iTunes U
                              * collection, TV show or season */
    RV_MEDIA_ROW_KIND_PLAYLIST, /* or a Genius Mix */
    RV_MEDIA_ROW_KIND_FOLDER, /* a folder of playlists */
    RV_MEDIA_ROW_KIND_ALL,    /* All Songs, All Albums, All Artists */
    RV_MEDIA_ROW_KIND_GENIUS, /* Genius at the top of Playlists */
    RV_MEDIA_ROW_KIND_ACTION, /* such as Clear Playlist in On-The-Go, or Resume above the
                               * chapters of an audiobook */
    RV_MEDIA_ROW_KIND_CHAPTER,
};
struct rv_media_row {
    uint32_t size;
    const char *title;
    const char *subtitle; /* Apple's second line, "" for none */
    uint32_t items;       /* how many songs, episodes or videos an album, playlist, folder,
                           * podcast, collection, show or season has. 0 when the row has no
                           * count, as for an artist. For a show Apple's subtitle can count
                           * seasons */
    uint32_t artwork;     /* the id of the cover, 0 for none */
    uint8_t kind;         /* enum rv_media_row_kind */
    uint8_t unplayed;     /* 1 for an episode of a podcast or of iTunes U not played yet, and
                           * for a podcast or collection that has one */
    uint8_t video;        /* 1 for a video, and for a podcast or collection that has one */
    uint8_t reserved;
};
/* `index` is the row as Apple shows it, from 0. Set `size` before the call. The texts
 * stay until the next of these calls or until the callback returns; those of a row end
 * after 159 bytes. RV_CONFLICT while another list holds Apple's rows, as once a screen
 * opened over the canvas. A canvas that slides out draws once more then, on an empty
 * background: draw the texts it kept. RV_NOT_FOUND for a row the list lacks.
 * RV_BAD_ARGUMENT for any other selection. UI task. */
int (rv_media_list_get)(const struct rv_media_selection *selection,
                        struct rv_media_list_info *info);
int (rv_media_row)(const struct rv_media_selection *selection, uint32_t index,
                   struct rv_media_row *row);
/* For a canvas that draws the rows of such a selection. `index` is the row.
 * rv_media_menu_open opens the context menu Apple's list shows for the row while
 * Select is held, with the rows of extensions, over the canvas. `title` (UTF-8,
 * copied) is what the title bar shows, such as the album's name. An action that
 * opens no screen returns to the canvas. Browse Album and Browse Artist leave for
 * the main menu and close it.
 * rv_media_row_select does what Select does on the row in Apple's list: a song, an
 * episode or a video plays with the rows after it and Now Playing opens. An audiobook
 * plays, or opens its chapters when it has two or more. A chapter plays the audiobook
 * from there. Resume goes on where it stopped. Any other row opens its list. Save
 * Playlist saves and returns to Playlists. Clear Playlist asks first. Menu there returns
 * to the canvas. Selecting an album leaves it selected on the model's browser.
 * RV_UNSUPPORTED for any other selection. RV_BAD_ARGUMENT when no canvas of the
 * extension is on top and for a row the model lacks; for an album pass a row it has.
 * RV_NO_MEMORY when the list cannot be created; RV_NOT_FOUND when Apple opened no
 * menu. UI task, from a callback of the canvas other than its draw, covered and
 * uncovered. */
int (rv_media_menu_open)(rv_extension_handle self, const struct rv_media_selection *selection,
                         uint32_t index, const char *title);
int (rv_media_row_select)(rv_extension_handle self, const struct rv_media_selection *selection,
                          uint32_t index);

/* A row of one of Apple's menus (rv_menu_row in rv_interface.h) or of the context menu that
 * rv_media_menu_prepare built. */
struct rv_menu_row {
    uint32_t size;
    uint32_t item;         /* for rv_menu_row_select: Apple's row in rv_menus.h, or a
                              number the core gave the extension's row at the start. It
                              stays the same until the iPod restarts. 0 in a context menu */
    const char *label;
    const char *value;     /* "" for none */
    const char *extension; /* the id of the extension that added the row, "reprise" for
                              RepriseOS, "" for Apple's */
    const char *id;        /* the row's id, NULL for none */
    uint8_t kind;          /* rv_row_kind, RV_ROW_KIND_STOCK for Apple's */
    uint8_t opens;         /* 1 for a row Apple draws with an arrow, and for RV_ROW_PUSH */
    uint8_t reserved[2];
};
/* `index` with a NULL `selection`: the item that plays. */
#define RV_MEDIA_MENU_PLAYING 0xffffffffu
/* The context menu of a row, for a canvas that draws the menu itself.
 * rv_media_menu_prepare builds what rv_media_menu_open would show and opens nothing.
 * `selection` and `index` are those of rv_media_menu_open. NULL and
 * RV_MEDIA_MENU_PLAYING build the menu of Now Playing, without Start Genius. Cancel is
 * left out of both.
 *
 * rv_media_menu_row gives row `index`, RV_NOT_FOUND past the last and without a menu.
 * Set `size` before the call. Its texts stay valid as those of rv_menu_row do. It
 * works in a draw callback.
 *
 * rv_media_menu_row_select does what choosing the row does and ends the menu. Browse
 * Album and Browse Artist leave for the Main menu. RV_NOT_FOUND without a menu and for
 * a row it lacks.
 *
 * The rows are fixed when the menu is built, at most 24. Only the canvas that was on
 * top in rv_media_menu_prepare can read and choose them. The menu ends with the canvas,
 * with the next rv_media_menu_prepare, and with rv_media_menu_open and
 * rv_media_row_select.
 *
 * rv_media_menu_prepare gives RV_NOT_FOUND when Apple has no menu for the row or nothing
 * plays. RV_BAD_ARGUMENT for NULL with another index and for RV_MEDIA_MENU_PLAYING with
 * a selection. Its other errors are those of rv_media_menu_open. rv_media_menu_prepare
 * and rv_media_menu_row_select need the canvas on top and a callback other than its
 * draw, `covered` and `uncovered`. UI task. */
int (rv_media_menu_prepare)(rv_extension_handle self,
                            const struct rv_media_selection *selection, uint32_t index);
int (rv_media_menu_row)(rv_extension_handle self, uint32_t index, struct rv_menu_row *row);
int (rv_media_menu_row_select)(rv_extension_handle self, uint32_t index);
/* The cover `artwork` (the field of rv_media_row, or rv_media_item_artwork) as a picture of
 * `size` by `size` pixels, 1 to 240, for rv_gfx_bitmap. Call it in the draw callback for each
 * cover on screen. It never waits for the disk: covers load in the background, those of
 * the latest draw first and in the order of the calls. A cover that a later draw of the
 * same part of the canvas does not ask for is not loaded any more. The picture stays until
 * the draw callback returns.
 *
 * RV_OK: *bitmap is the cover.
 * RV_NOT_READY: it loads, or the music library is not there yet. *bitmap is Apple's empty
 * cover. The canvas draws again when that changes.
 * RV_NOT_FOUND: there is none, or it cannot be read. *bitmap is Apple's empty cover.
 * RV_NO_MEMORY: no room beside the other covers of this draw, or on the heap. *bitmap is
 * Apple's empty cover, and the canvas does not draw again for it.
 * RV_BAD_CONTEXT: outside a draw callback of the extension. *bitmap is NULL.
 * RV_BAD_ARGUMENT: a wrong size. *bitmap is NULL.
 *
 * *bitmap can also be NULL when there is no memory for the empty cover. rv_gfx_bitmap draws
 * nothing then. The core keeps the last covers, 384 KB. Two seconds after the canvas was
 * covered it frees those that are not on it, and all when less than 1 MB of the heap is
 * free. Two seconds after the canvas closed it frees all. A canvas that is covered or
 * slides out gets the covers it had and loads none. */
int (rv_cover_get)(rv_extension_handle self, uint32_t artwork, int size, const void **bitmap);
/* Apple's music reload, as after disk mode: playback stops, the core's
 * loading screen, titled with the extension's name, shows the load's
 * progress, and the load ends on the main menu. RV_OK when it started;
 * RV_NOT_READY while a sync, disk mode or a load is in progress, while the iPod is
 * locked, during a slideshow of rv_photo_slideshow_open or a Voice Memos recording and
 * before the first screen is open;
 * RV_NO_MEMORY when the loading screen cannot open. */
int (rv_media_library_reload)(rv_extension_handle self);
/* Opens the core's dialog "Reload the music library?" with `title` and
 * `detail` (NULL for none) and the buttons Reload and Later, Later
 * highlighted. Reload runs the reload, whose loading screen opens above
 * the dialog under `title` and the load's finish pops both. Later calls
 * `later(arg)` (may be NULL), which must not push or pop a screen, and
 * closes the dialog; Menu closes it without calling `later`. The strings
 * stay the caller's and must live until the dialog closes; when the module
 * or heap block holding them goes the dialog forgets them, and closes when
 * it is on top. RV_OK; RV_CONFLICT while the dialog is open; RV_NOT_READY while the
 * library is busy, during a slideshow of rv_photo_slideshow_open or a Voice Memos
 * recording, while the iPod is locked or before the first screen is open; RV_NO_MEMORY
 * when it cannot open; RV_BAD_ARGUMENT without `title`. */
int (rv_media_library_reload_offer)(rv_extension_handle self, const char *title,
                                    const char *detail, void (*later)(void *arg), void *arg);

/* Work before the music library loads: after a computer gave the
 * disk back, or in a reload this extension asked for. The disk is mounted and
 * no library is in memory, so the work may replace the iTunesDB. */
enum rv_library_load { RV_LIBRARY_LOAD_NONE, RV_LIBRARY_LOAD_DISK_MODE, RV_LIBRARY_LOAD_RELOAD };
struct rv_library_step {
    uint32_t size;
    uint32_t module;    /* a manual module whose service is a rv_library_work */
    const char *screen; /* open until the library has loaded, NULL for none */
    int (*wanted)(enum rv_library_load reason); /* UI task; 0 skips this load */
};
/* `run` is called on Apple's loading task and must not call UI services. The
 * core loads the module before it and unloads it after it; the extension must
 * not do either. */
struct rv_library_work {
    void (*run)(enum rv_library_load reason);
};
/* Declares the step, from the main module's entry. The core copies `step`.
 * RV_CONFLICT for a second one, RV_BAD_ARGUMENT for a module that is not
 * manual. */
int (rv_media_library_step_set)(rv_extension_handle self, const struct rv_library_step *step);
/* 1 once a computer waits for the disk: end `run` soon. Only inside `run`. */
int (rv_media_library_step_stop)(void);

/* The extension's log in /Reprise/Logs/<id>/ (docs/logging.md), written only
 * while its RV_SETTING_LOGGING switch is on. rv_log_write formats one line as
 * rv_format does into the core's buffer and returns the bytes waiting there,
 * 0 when logging is off; any task. rv_log_start makes the next write to disk
 * open a new file; any task. rv_log_flush writes the buffer to disk, on a
 * task that may use the disk: RV_OK when the lines are in the file, RV_NOT_FOUND when logging
 * is off or the file cannot be written, RV_CONFLICT while the core writes
 * the buffer itself. */
enum rv_log_level {
    RV_LOG_LEVEL_NONE,
    RV_LOG_LEVEL_DEBUG,
    RV_LOG_LEVEL_INFO,
    RV_LOG_LEVEL_WARN,
    RV_LOG_LEVEL_ERROR,
};
uint32_t (rv_log_write)(rv_extension_handle self, uint32_t level, const char *format, ...)
    __attribute__((format(printf, 3, 4)));
void (rv_log_start)(rv_extension_handle self);
int (rv_log_flush)(rv_extension_handle self);
#define rv_log_debug(self, ...) rv_log_write(self, RV_LOG_LEVEL_DEBUG, __VA_ARGS__)
#define rv_log_info(self, ...) rv_log_write(self, RV_LOG_LEVEL_INFO, __VA_ARGS__)
#define rv_log_warn(self, ...) rv_log_write(self, RV_LOG_LEVEL_WARN, __VA_ARGS__)
#define rv_log_error(self, ...) rv_log_write(self, RV_LOG_LEVEL_ERROR, __VA_ARGS__)
/* Where the core's state is in memory, for a debugger (rv_debug.h). May
 * return NULL on a core without a debugger record. */
const struct rv_debug_info *(rv_debug_info)(void);

/* The value a site adds after Apple's arguments, on a site whose table row
 * names one: the view behind an artwork blit, the entry an artist or album
 * filter compare judges. Readable during the whole handler call. Pass nothing
 * of it to rv_hook_next. Meaningless on other sites. */
static inline uint32_t rv_hook_added(const void *next)
{
    return ((const uint32_t *)next)[1];
}

/* Every module exports this as rv_module_entry. The main module returns its
 * descriptor; another module may return NULL when it declares nothing. */
typedef const struct rv_descriptor *(*rv_module_entry_fn)(rv_extension_handle self);

#endif
