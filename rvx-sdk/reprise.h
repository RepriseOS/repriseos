/* SPDX-License-Identifier: GPL-3.0-only */

/* What the RepriseOS core exports as the library `reprise` (reprise.toml).
 * The core answers the id itself. List it under `[libraries] required` when the
 * extension needs it. List it under `optional` when the extension also runs on
 * a core without it. These functions are NULL there. Call them through
 * RV_OPTIONAL, or test one and call it as `(name)(...)`. */

#ifndef REPRISE_H
#define REPRISE_H
#include <stdint.h>

/* Whether an installed extension runs, or why it stopped. The core reads
 * every .rvx file in /Reprise/Extensions at boot. It starts extensions in path
 * order, loading their libraries first. RUNNING includes packages yet to start
 * and unused libraries. Check reprise_extension_loaded for the actual load
 * state. A file it refuses has no manifest. Its category is NONE, its kind is
 * EXTENSION, it has a path and at most an id, and its state is NO_MEMORY or one
 * from INCOMPATIBLE to DUPLICATE. */
enum reprise_extension_state {
    REPRISE_EXTENSION_STATE_RUNNING,
    REPRISE_EXTENSION_STATE_CONFLICT,       /* `holder` (NULL: the core) holds a content
                                         folder, hook site or stock row it needs */
    REPRISE_EXTENSION_STATE_NO_LIBRARY,     /* `library` is missing or failed */
    REPRISE_EXTENSION_STATE_LIBRARY_SYMBOL, /* `library` lacks a function it imports */
    REPRISE_EXTENSION_STATE_NO_MEMORY,
    REPRISE_EXTENSION_STATE_SITE_MISMATCH, /* a hook site differs on this firmware */
    REPRISE_EXTENSION_STATE_FAILED,        /* any other load failure */
    REPRISE_EXTENSION_STATE_CRASHED,       /* reserved: skipped after a crash */
    REPRISE_EXTENSION_STATE_INCOMPATIBLE,  /* packed for another API layout or firmware */
    REPRISE_EXTENSION_STATE_TOO_NEW,       /* needs a newer RepriseOS */
    REPRISE_EXTENSION_STATE_UNREADABLE,    /* damaged, or a manifest the core refuses */
    REPRISE_EXTENSION_STATE_DUPLICATE,     /* an earlier file has the same id */
    REPRISE_EXTENSION_STATE_DISABLED,      /* skipped by user preference */
};

/* The manifest's category. Values are never reused. A library reports NONE
 * and the kind LIBRARY. A newer manifest may carry a value this list lacks; list it as
 * OTHER. */
enum reprise_extension_category {
    REPRISE_EXTENSION_CATEGORY_NONE, /* a refused file or a library */
    REPRISE_EXTENSION_CATEGORY_EFFECTS = 1,
    REPRISE_EXTENSION_CATEGORY_MEDIA = 2,
    REPRISE_EXTENSION_CATEGORY_SYSTEM = 3,
    REPRISE_EXTENSION_CATEGORY_OTHER = 4,
    REPRISE_EXTENSION_CATEGORY_CODECS = 6,
    REPRISE_EXTENSION_CATEGORY_DISPLAY = 7,
};

/* What the manifest describes. A library is shared code that other
 * extensions call. The core loads it while an extension that uses it is on. */
enum reprise_extension_kind {
    REPRISE_EXTENSION_KIND_EXTENSION, /* also a refused file */
    REPRISE_EXTENSION_KIND_LIBRARY,   /* the manifest says library = true */
};

/* An installed extension. The texts stay valid until the iPod restarts. A
 * manifest text the extension leaves out is "", as are all manifest texts of
 * a refused file. The struct keeps this size: a later fact about an extension
 * comes as its own function, as reprise_extension_loaded does. */
struct reprise_extension {
    const char *path; /* "/Reprise/Extensions/balance.rvx" */
    const char *id, *name, *version, *author, *description, *note;
    uint8_t category;  /* reprise_extension_category, 255 past a byte */
    uint8_t stability; /* 0 unset, 1 alpha, 2 beta, 3 stable */
    uint8_t state;     /* reprise_extension_state */
    uint8_t kind;      /* reprise_extension_kind */
    const char *library; /* the library id NO_LIBRARY and LIBRARY_SYMBOL name */
    const char *holder;  /* the name of the extension CONFLICT names */
    /* The heap it holds (its record, manifest, modules, blocks, files,
     * timers, settings, menu rows and screen layouts) and the most it held
     * since the iPod started. */
    uint32_t live, peak;
};

/* Installed packages by path, including unused libraries, then refused files. */
uint32_t (reprise_extension_count)(void);

/* Fills `out` for extension `index`; 0 past the last. */
int (reprise_extension)(uint32_t index, struct reprise_extension *out);

/* Manifest library `n` of extension `index`, the required ones first; sets
 * *optional when `optional` is a pointer. NULL past the last. */
const char *(reprise_extension_library)(uint32_t index, uint32_t n, int *optional);

/* Whether package `index` has started and remains loaded. Returns 0 for
 * unused libraries, failed packages and indices past the last. */
int (reprise_extension_loaded)(uint32_t index);

/* The heap the core holds: the runtime image and its own screens. */
uint32_t (reprise_core_bytes)(void);

/* A switch of an extension. The getters return one of the three.
 * The setters take OFF or ON and return RV_BAD_ARGUMENT for another value. */
enum reprise_switch {
    REPRISE_SWITCH_NONE, /* the extension has no such switch */
    REPRISE_SWITCH_OFF,
    REPRISE_SWITCH_ON,
};

/* The Logging switch of extension `index` (docs/logging.md): NONE when it
 * declares none or is not running. reprise_extension_logging_set stores
 * `state` in the extension's settings: RV_OK; RV_NOT_FOUND when it declares
 * none or is not running; RV_NO_MEMORY when the store is full. */
int (reprise_extension_logging)(uint32_t index);
int (reprise_extension_logging_set)(uint32_t index, int state);

/* The Smooth Motion switch of extension `index`: NONE without the capability
 * `smooth-motion` or while it is not running. The setter returns what
 * reprise_extension_logging_set does. */
int (reprise_extension_smooth_motion)(uint32_t index);
int (reprise_extension_smooth_motion_set)(uint32_t index, int state);

/* The Startup switch: NONE for a library, a refused file and the Extensions
 * manager. Pending compares the choice with the state the extension booted
 * with. It is 0 for a crashed extension, which stays quarantined. The setter
 * returns RV_OK at once and the core saves the choice on a task of its own.
 * When that fails, the switch goes back to the saved state. Restart waits for
 * the save and does not return once the iPod restarts. RV_NOT_FOUND without a
 * pending change, RV_NOT_READY while the save waits, RV_DISK_ERROR when it
 * failed. */
int (reprise_extension_startup)(uint32_t index);
int (reprise_extension_startup_set)(uint32_t index, int state);
int (reprise_extension_pending)(uint32_t index);
int (reprise_restart_pending)(void);
int (reprise_restart)(void);

#endif
