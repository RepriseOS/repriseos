/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include <stdint.h>

/* One record per feature. Keys are stored on disk; never reuse one. DARK was the
 * core's Dark Mode switch; the Appearance extension imports it. */
enum {
    REPRISE_STORE_PLAYBACK_LOG = 0x474f4c50,    /* "PLOG" */
    REPRISE_STORE_CROSSFEED = 0x44454658,       /* "XFED" */
    REPRISE_STORE_CUSTOM_EQ = 0x20514543,       /* "CEQ " */
    REPRISE_STORE_DARK = 0x4b524144,            /* "DARK" */
    REPRISE_STORE_MENU_VISIBILITY = 0x5349564d, /* "MVIS" */
    REPRISE_STORE_NIGHT_SHIFT = 0x5448474e,     /* "NGHT" */
    REPRISE_STORE_CRASHED = 0x48535243,         /* "CRSH" */
    REPRISE_STORE_INTERFACES = 0x46544e49,      /* "INTF" */
};

/* The extensions blamed for crashes, as up to REPRISE_CRASH_MARKS struct
 * reprise_crash_mark in the order they were added: the FNV-1a hash of the id and the
 * size and body hash of the .rvx file. The runtime skips a marked package at
 * boot while a file with the same id, size and hash is found and calls
 * reprise_recovery_release() once it is gone or changed. */
struct reprise_crash_mark {
    uint32_t hash, size, content;
};

#define REPRISE_CRASH_MARKS 4

/* What the core knows of each interface's file, as up to REPRISE_INTERFACES struct
 * reprise_interface: the body hash of the .rvx file and its state (libraries/trial).
 * States are stored on disk; never reuse one. */
enum reprise_interface_state {
    REPRISE_INTERFACE_NEW, /* not stored */
    REPRISE_INTERFACE_LOADED,
    REPRISE_INTERFACE_TRIAL,
    REPRISE_INTERFACE_KEPT,
};
struct reprise_interface {
    uint32_t content, state;
};
#define REPRISE_INTERFACES 8

/* Settings live in RAM and reach the disk only through reprise_store_flush(), which
 * runs at boot when no valid store file existed, before sleep and around USB
 * disk mode. */
void reprise_store_load(void);
/* Copies at most capacity bytes of the record and returns the bytes copied, or 0 if
 * absent: a record written by a newer build may be longer, so readers take its prefix. */
uint32_t reprise_store_get(uint32_t key, void *data, uint32_t capacity);
void reprise_store_set(uint32_t key, const void *data, uint32_t size);
/* Drops every record. Reset All Settings calls it so records of features that
 * became extensions are not imported again on the next boot. */
void reprise_store_clear(void);
/* Preserves the last valid file in .bak before writing. Failed writes stay dirty.
 * 1 when the file on the disk holds every record. */
int reprise_store_flush(void);

/* Independent stores share the CFWP envelope, checksum and backup policy.
 * Capacity is in words, including the four-word header. */
enum {
    REPRISE_RECORDS_PRIMARY = 0,
    REPRISE_RECORDS_BACKUP = 1,
    REPRISE_RECORDS_EMPTY = 2,
    REPRISE_RECORDS_BLOCKED = 4,
};

int reprise_records_load(const char *primary, const char *bak, uint32_t *data,
                         uint32_t capacity);
int reprise_records_save(const char *primary, const char *bak, uint32_t *data,
                         uint32_t *previous, uint32_t capacity);
