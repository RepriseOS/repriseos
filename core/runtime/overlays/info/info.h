/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

/* The packages RepriseOS Info lists and their texts, read by packages.c and
 * shown by info.c. */

#include "runtime/ui/screen.h"
#include "runtime/services/text.h"
#include "osos.h"
#include "runtime/services/directory.h"
#include "osos-2.0.5.h"
#include "rv_api.h"
#include <stddef.h>

enum { EXTENSIONS, THEMES, GAMES, APPS, KINDS };

/* What the lists and pages show of a package. */
struct meta {
    char name[48];
    char version[32];
    char author[64];
    char license[32];
    char repository[168];
    uint8_t reprise_only; /* an eApp that Apple's own host cannot start */
};

#define INFO_CART_ID 17 /* 16 hex digits */
#define INFO_EAPP_ID 64

struct package {
    Pkg *pkg;      /* an extension, or the extension that carries Classic */
    char file[128]; /* a theme's file without .rvt, a game's or app's folder or
                     * .eapp file, or a PodBox Arcade game's file */
    char cart[INFO_CART_ID]; /* the id of a PodBox Arcade game, else empty */
    char eapp[INFO_EAPP_ID]; /* the id in an .eapp file, else empty */
    char name[48];
};

/* The packages of info_kind, by name. */
extern struct package *info_packages;
extern u32 info_package_count;
extern uint8_t info_kind;
/* The notice or licence text of the open page. */
extern char *info_body;
/* The SDK emits six parts. An unpaginated 144 KiB file needs a seventh. */
#define LICENCE_PARTS 7

void info_release(char **memory);
/* `size` bytes at `from` up to a NUL into `out`, NUL-terminated. A text that
 * does not fit ends after its last whole character. */
void info_copy_field(char *out, u32 size, const void *from);
/* `s` at `out`, within `end`; where the text ends. */
char *info_put(char *out, const char *end, const char *s);
/* A data entry of an open package or of the asset trailer as text. */
int info_entry_text(void *file, const struct entry *e, char **out);

/* The name, author and version in an open .pbg file, and its id; 0 for another
 * file. */
int info_cart_meta(void *file, struct meta *m, char id[INFO_CART_ID]);

/* Moves an open .eapp file to the start of the file `name` in it, with its
 * size in `bytes`; 0 without one. */
int info_eapp_find(void *file, const char *name, u32 *bytes);

int info_meta_of(const struct package *package, struct meta *m);
/* Whether `package` carries a licence text. */
int info_licence_of(const struct package *package);
/* The notice or, with `licence`, the licence text of `package` into info_body. */
int info_text_of(const struct package *package, int licence);

/* Reads the packages of `which` that can be shown, by name: a running
 * extension under its name in the iPod's language, a theme, game or app
 * whose metadata reads. */
void info_read_packages(u32 which);
void info_free_packages(void);
/* How many packages of `which` the list shows. */
u32 info_count_of(u32 which);
