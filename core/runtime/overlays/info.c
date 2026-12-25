/* SPDX-License-Identifier: GPL-3.0-only */

/* The screens of Settings > RepriseOS Info, a core overlay (overlay.c). The
 * row and its pane are info.c. The Info list shows RepriseOS first, then Extensions, Themes, Games and Apps while
 * one of the kind is installed. RepriseOS opens its Notice, the credits page
 * with the version, the build and the runtime's texts, and its Licence, the
 * text of the license entry in reprise.bin's asset trailer. A kind opens the
 * list of its packages by name. A package opens its Notice, its version and
 * author with the notice it carries, and its Licence, the licence text it
 * carries. A package without a notice shows its name, version, author,
 * licence and repository. They come from:
 * - an extension: its manifest and the rvx entries notice and license;
 * - a theme: the header of /Reprise/Themes/<id>.rvt and its sections notice
 *   and license, each matching its CRC-32;
 * - a game or app: the Manifest.plist of /Reprise/Games/<id>/ or
 *   /Reprise/Apps/<id>/ and its files NOTICE and COPYING.
 * A list is read when it opens and a text when its page opens. Each stays
 * until the next one of its kind replaces it or Info closes. The runtime
 * installs the row and the screens with no package as their owner, so their
 * texts come from the runtime's pool. */

#include "runtime/ui/screen.h"
#include "runtime/services/text.h"
#include "osos.h"
#include "runtime/services/directory.h"
#include "osos-2.0.5.h"
#include "rv_api.h"
#include <stddef.h>

#define MAX_TEXT (144u << 10) /* RVT_LICENSE_TEXT_MAX, above every notice */
/* A theme file of format 8 (extensions repository themes/rvt/data/rvt.h): its
 * header and the section table after it. The CRC-32 covers both. An entry of
 * the table is a package's catalog entry and the CRC-32 of the decoded bytes. */
#define RVT_MAGIC 0x30545652u
#define RVT_VERSION 8
#define RVT_SECTIONS_MAX 12
#define RVT_NOTICE_MAX 8192
struct section {
    struct entry entry;
    u32 crc;
};
struct theme {
    u32 magic;
    uint16_t version, count;
    u32 crc;
    uint8_t fingerprint[8];
    char id[32], name[48], version_text[32], author[64], license[32], repository[168];
    char font_family[32];
    struct section sections[RVT_SECTIONS_MAX];
};
_Static_assert(sizeof(struct section) == 24, "theme section size");
_Static_assert(offsetof(struct theme, crc) == 8 && offsetof(struct theme, id) == 20 &&
                   offsetof(struct theme, version_text) == 100 &&
                   offsetof(struct theme, repository) == 228 &&
                   offsetof(struct theme, sections) == 428,
               "theme header layout");
#define RVX_DATA 1

/* A Notice page with a Contributors list shows it in four paragraphs, so the
 * heading can take the bold font: the text before, the heading, the names and
 * the text after. They point into paragraph. */
#define PEOPLE_PARTS 4
static const char *people[PEOPLE_PARTS];
static uint8_t has_people;
static int split_people(void);
static const uint16_t people_lines[PEOPLE_PARTS] = {0, CORE_TEXT(info, credits), 0, 0};
/* The credits page: the version and the build are the build's, the others
 * the runtime's texts (translations/en.toml). */
static const uint16_t credits[] = {
    0,
    CORE_TEXT(info, about),
    0,
    CORE_TEXT(info, project),
    CORE_TEXT(info, issues_title),
    CORE_TEXT(info, issues),
    CORE_TEXT(info, back_up),
    CORE_TEXT(info, warranty),
    CORE_TEXT(info, section_rule),
    CORE_TEXT(info, contributors),
    CORE_TEXT(info, firmware_contributors),
    CORE_TEXT(info, rockbox),
    CORE_TEXT(info, giek),
    CORE_TEXT(info, x17),
    CORE_TEXT(info, icons),
    CORE_TEXT(info, licence),
    CORE_TEXT(info, section_rule),
    CORE_TEXT(info, install),
    CORE_TEXT(info, installer_contributors_title),
    CORE_TEXT(info, installer_contributors),
};

enum { EXTENSIONS, THEMES, GAMES, APPS, KINDS };
static const char *const folders[KINDS] = {NULL, "/Reprise/Themes", "/Reprise/Games",
                                           "/Reprise/Apps"};
static const uint16_t kind_labels[KINDS] = {
    CORE_TEXT(packages, extensions), CORE_TEXT(packages, themes),
    (uint16_t)RV_TEXT_STOCK(games), (uint16_t)RV_TEXT_STOCK(apps)};
/* The pane icon of a kind's lists: core/runtime/assets/<name>.png. */
static const struct bitmap kind_icons[KINDS] = {{"extensions"}, {"themes"}, {"games"}, {"apps"}};
static struct bitmap kind_icon;

/* What the lists and pages show of a package. */
struct meta {
    char name[48];
    char version[32];
    char author[64];
    char license[32];
    char repository[168];
};

struct package {
    Pkg *pkg;      /* an extension, or the extension that carries Classic */
    char file[33]; /* a theme's file without .rvt, or a game's or app's folder */
    char name[48];
};

static u32 counts[KINDS];
static uint8_t counted;
static struct package *packages;
static u32 package_count;
static uint8_t kind; /* of the packages listed */
static u32 selected; /* the package whose pages open */
/* The open text page: the metadata paragraph and the notice or licence text. */
static char *paragraph, *body;
/* The Licence page's paragraphs: body cut into parts of at most PART_BYTES,
 * as a text view draws nothing of a text near 32 KB. A page declares as many
 * paragraphs as the text has parts: an empty one adds its gap at the bottom. */
/* The SDK emits six parts. An unpaginated 144 KiB file needs a seventh. */
#define LICENCE_PARTS 7
#define PART_BYTES 24000
static const char *parts[LICENCE_PARTS];
static u32 part_count;
static char line[24];
/* The pane caption of a package's Notice and Licence list: its licence id. */
static char licence_id[32];
static uint8_t has_licence; /* the package carries a licence text */

static const char *text(uint16_t id)
{
    return rvx_text(NULL, id);
}

static void release(char **memory)
{
    rvx_free(NULL, *memory);
    *memory = NULL;
}

static u32 crc32(const uint8_t *p, u32 n)
{
    u32 crc = 0xffffffffu;
    while (n--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++)
            crc = crc >> 1 ^ (0xedb88320u & -(crc & 1));
    }
    return ~crc;
}

static uint8_t lower(uint8_t c)
{
    return c >= 'A' && c <= 'Z' ? (uint8_t)(c + 32) : c;
}

/* `size` bytes at `from` up to a NUL into `out`, NUL-terminated. A text that
 * does not fit ends after its last whole character. */
static void copy_field(char *out, u32 size, const void *from)
{
    const char *in = from;
    u32 i = 0;
    while (in && i + 1 < size && in[i]) {
        out[i] = in[i];
        i++;
    }
    while (i && (in[i] & 0xc0) == 0x80)
        i--;
    out[i] = 0;
}

/* `s` at `out`, within `end`; where the text ends. */
static char *put(char *out, const char *end, const char *s)
{
    while (s && *s && out + 1 < end)
        *out++ = *s++;
    if (out < end)
        *out = 0;
    return out;
}

/* Template `id` with each %s replaced by the next of `args`. */
static void fill(char *out, const char *end, uint16_t id, const char *const *args, u32 n)
{
    const char *t = text(id);
    u32 used = 0;
    while (*t && out + 1 < end) {
        if (t[0] == '%' && t[1] == 's') {
            out = put(out, end, used < n ? args[used] : "");
            used++;
            t += 2;
        } else {
            *out++ = *t++;
        }
    }
    *out = 0;
}

/* "/Reprise/<folder>/<name><suffix>" into `path`. */
static void path_of(struct osos_path *path, u32 which, const char *name, const char *suffix)
{
    char text_path[96], *out = text_path, *end = text_path + sizeof text_path;
    out = put(out, end, folders[which]);
    out = put(out, end, "/");
    out = put(out, end, name);
    put(out, end, suffix);
    osos_path_init(path, text_path);
}

static int read_exact(void *file, void *out, u32 n)
{
    u32 got = 0;
    return !osos_file_read(file, out, n, &got) && got == n;
}

/* Texts */

/* `bytes` of the open file from its position, decoded when `lz` with
 * `stored` bytes of stream, into a NUL-terminated block in *out. */
static int read_text(void *file, u32 bytes, int lz, u32 stored, char **out)
{
    if (!bytes || bytes > MAX_TEXT || (lz && (!stored || stored > MAX_TEXT)))
        return 0;
    char *t = rvx_alloc(NULL, bytes + LICENCE_PARTS);
    if (!t)
        return 0;
    int ok;
    if (lz) {
        uint8_t *stream = rvx_alloc(NULL, stored);
        ok = stream && read_exact(file, stream, stored) &&
             rvx_decode(stream, stored, (uint8_t *)t, bytes);
        rvx_free(NULL, stream);
    } else {
        ok = read_exact(file, t, bytes);
    }
    t[bytes] = 0;
    if (!ok) {
        rvx_free(NULL, t);
        return 0;
    }
    *out = t;
    return 1;
}

/* A data entry of an open package or of the asset trailer as text. */
static int entry_text(void *file, const struct entry *e, char **out)
{
    return e->kind == RVX_DATA && !osos_file_seek(file, e->offset, 0) &&
           read_text(file, e->size, e->codec != 0, e->stored, out);
}

/* A whole file as text. */
static int file_text(const struct osos_path *path, char **out)
{
    void *file;
    u32 size = 0;
    if (osos_file_open(path, 1, &file))
        return 0;
    int ok = !osos_file_size(file, &size) && read_text(file, size, 0, 0, out);
    osos_file_close(file);
    return ok;
}

/* Keep the packer's form feeds when they fit. For unpaginated files, leave
 * enough room in the remaining views even if the only newline is near the
 * beginning. Reserve one byte per view in read_text for the terminators. */
static void split_body(void)
{
    part_count = 0;
    for (u32 i = 0; i < LICENCE_PARTS; i++)
        parts[i] = NULL;
    if (!body)
        return;

    u32 size = 0, start = 0, breaks = 0;
    int packed = 1;
    for (; body[size]; size++) {
        if (body[size] == '\f') {
            breaks++;
            start = size + 1;
        } else if (size - start >= PART_BYTES) {
            packed = 0;
        }
    }
    if (!packed || breaks >= LICENCE_PARTS)
        for (u32 i = 0; i < size; i++)
            if (body[i] == '\f')
                body[i] = '\n';

    /* Each fallback split consumes at least 22,977 bytes. Seven views
     * therefore cover MAX_TEXT even when every split uses a newline. */
    char *at = body;
    while (size) {
        parts[part_count++] = at;
        u32 n = 0, line = 0, blank = 0;
        while (n < size && n < PART_BYTES && at[n] != '\f') {
            if (at[n] == '\n' && n >= PART_BYTES - 1024) {
                line = n;
                if (at[n + 1] == '\n')
                    blank = n;
            }
            n++;
        }
        if (n == size)
            break;
        if (at[n] != '\f' && at[n] != '\n') {
            if (line) {
                n = blank ? blank : line;
            } else {
                /* A full line has no delimiter to replace. Insert one before
                 * a complete UTF-8 character, including the final NUL in the move. */
                while (n > PART_BYTES - 3 && ((unsigned char)at[n] & 0xc0) == 0x80)
                    n--;
                for (u32 i = size + 1; i > n; i--)
                    at[i] = at[i - 1];
                size++;
            }
        }
        at[n++] = 0;
        at += n;
        size -= n;
    }
}

/* Extensions */

/* Manifest text `field` (manifest.py TEXT_FIELDS); the name in the iPod's
 * language. */
static const char *manifest_field(const Pkg *p, unsigned field)
{
    if (field == 1 && p->pool)
        return rvx_text(p, RV_TEXT_MANIFEST_NAME);
    u32 offset = p->manifest ? p->manifest->text[field] : 0;
    return p->manifest && offset < p->manifest->strings ? p->strings + offset : "";
}

static void extension_meta(const Pkg *p, struct meta *m)
{
    copy_field(m->name, sizeof m->name, manifest_field(p, 1));
    copy_field(m->version, sizeof m->version, manifest_field(p, 3));
    copy_field(m->author, sizeof m->author, manifest_field(p, 4));
    copy_field(m->license, sizeof m->license, manifest_field(p, 5));
    copy_field(m->repository, sizeof m->repository, manifest_field(p, 6));
}

/* The data entry `name` of extension `p`, NULL without one. */
static const struct entry *extension_entry(const Pkg *p, const char *name)
{
    u32 hash = rvx_hash(name);
    for (u32 i = p->manifest ? p->manifest->modules : p->entries; i < p->entries; i++)
        if (p->catalog[i].name == hash && p->catalog[i].kind == RVX_DATA)
            return p->catalog + i;
    return NULL;
}

static int extension_text(const Pkg *p, const char *name, char **out)
{
    const struct entry *e = extension_entry(p, name);
    struct osos_path path;
    void *file;
    if (!e)
        return 0;
    osos_path_init(&path, p->path);
    if (osos_file_open(&path, 1, &file))
        return 0;
    int ok = entry_text(file, e, out);
    osos_file_close(file);
    return ok;
}

/* Themes */

/* The extension that carries Classic as its data entry "classic", NULL
 * without one. The entry holds a whole .rvt, stored as is. */
static Pkg *classic_owner(void)
{
    for (Pkg *p = rvx_packages; p; p = p->next) {
        const struct entry *e = p->state == 2 && p->manifest ? extension_entry(p, "classic") : NULL;
        if (e && !e->codec && e->size)
            return p;
    }
    return NULL;
}

/* Whether id `id` of a theme file is the lower-case stem `file` of its name. */
static int theme_named(const char id[32], const char *file)
{
    u32 i = 0;
    while (i < 32 && id[i] && id[i] == file[i])
        i++;
    return i < 32 && !id[i] && !file[i];
}

/* The checked header of `package`, a .rvt file named after its id or Classic
 * inside its extension, into `t`, with the file left open. `base` is where the
 * .rvt starts in it. A theme file is longer than its largest header. The
 * catalog fingerprint is left to Appearance: a theme made for another catalog
 * still has its notice and licence here. */
static void *theme_open(const struct package *package, struct theme *t, u32 *base)
{
    struct osos_path path;
    void *handle;
    *base = 0;
    if (package->pkg) {
        const struct entry *e = extension_entry(package->pkg, "classic");
        if (!e)
            return NULL;
        *base = e->offset;
        osos_path_init(&path, package->pkg->path);
    } else {
        path_of(&path, THEMES, package->file, ".rvt");
    }
    if (osos_file_open(&path, 1, &handle))
        return NULL;
    if (!osos_file_seek(handle, *base, 0) && read_exact(handle, t, sizeof *t) &&
        t->magic == RVT_MAGIC && t->version == RVT_VERSION && t->count &&
        t->count <= RVT_SECTIONS_MAX && (package->pkg || theme_named(t->id, package->file))) {
        u32 crc = t->crc;
        t->crc = 0;
        if (crc32((const uint8_t *)t,
                  offsetof(struct theme, sections) + t->count * sizeof *t->sections) == crc)
            return handle;
    }
    osos_file_close(handle);
    return NULL;
}

/* The section `name` of a checked header, NULL without one. */
static const struct section *theme_section(const struct theme *t, const char *name)
{
    u32 hash = rvx_hash(name);
    for (u32 i = 0; i < t->count; i++)
        if (t->sections[i].entry.name == hash)
            return t->sections + i;
    return NULL;
}

static int theme_meta(const struct package *package, struct meta *m)
{
    struct theme t;
    u32 base;
    void *handle = theme_open(package, &t, &base);
    if (!handle)
        return 0;
    osos_file_close(handle);
    copy_field(m->name, sizeof m->name, t.name);
    copy_field(m->version, sizeof m->version, t.version_text);
    copy_field(m->author, sizeof m->author, t.author);
    copy_field(m->license, sizeof m->license, t.license);
    copy_field(m->repository, sizeof m->repository, t.repository);
    return 1;
}

/* The section `name`, notice or license, of a theme as text. */
static int theme_text(const struct package *package, const char *name, char **out)
{
    struct theme t;
    u32 base;
    void *handle = theme_open(package, &t, &base);
    if (!handle)
        return 0;
    const struct section *section = theme_section(&t, name);
    int ok = 0;
    if (section) {
        struct entry e = section->entry;
        e.offset += base;
        ok = entry_text(handle, &e, out);
        if (ok && crc32((const uint8_t *)*out, e.size) != section->crc) {
            release(out);
            ok = 0;
        }
    }
    osos_file_close(handle);
    return ok;
}

/* Games and apps */

/* The <string> after `key` in `plist` into out, with the XML entities it may
 * hold. */
static void plist_value(const char *plist, const char *key, char *out, u32 size)
{
    static const char *const entities[] = {"&amp;&", "&lt;<", "&gt;>", "&quot;\"", "&apos;'"};
    out[0] = 0;
    for (const char *p = plist; *p; p++) {
        const char *k = key, *q = p;
        while (*k && *q == *k)
            q++, k++;
        if (*k)
            continue;
        while (*q == ' ' || *q == '\t' || *q == '\n' || *q == '\r')
            q++;
        for (const char *s = "<string>"; *s; s++)
            if (*q++ != *s)
                return;
        u32 i = 0;
        while (*q && *q != '<' && i + 1 < size) {
            char c = *q++;
            for (u32 e = 0; c == '&' && e < sizeof entities / sizeof *entities; e++) {
                const char *n = entities[e] + 1, *r = q;
                while (*n != ';' && *r == *n)
                    n++, r++;
                if (*n == ';' && *r == ';') {
                    c = n[1];
                    q = r + 1;
                    break;
                }
            }
            out[i++] = c;
        }
        out[i] = 0;
        return;
    }
}

static int app_meta(u32 which, const char *folder, struct meta *m)
{
    struct osos_path path;
    char *plist;
    path_of(&path, which, folder, "/Manifest.plist");
    if (!file_text(&path, &plist))
        return 0;
    plist_value(plist, "<key>Name</key>", m->name, sizeof m->name);
    plist_value(plist, "<key>Version</key>", m->version, sizeof m->version);
    plist_value(plist, "<key>Author</key>", m->author, sizeof m->author);
    plist_value(plist, "<key>License</key>", m->license, sizeof m->license);
    plist_value(plist, "<key>Repository</key>", m->repository, sizeof m->repository);
    rvx_free(NULL, plist);
    return m->name[0] != 0;
}

/* One package of `kind` */

static int meta_of(const struct package *package, struct meta *m)
{
    m->name[0] = m->version[0] = m->author[0] = m->license[0] = m->repository[0] = 0;
    if (kind == EXTENSIONS) {
        extension_meta(package->pkg, m);
        return 1;
    }
    if (kind == THEMES)
        return theme_meta(package, m);
    return app_meta(kind, package->file, m);
}

/* Whether `package` carries a licence text. */
static int licence_of(const struct package *package)
{
    if (kind == EXTENSIONS) {
        const struct entry *e = extension_entry(package->pkg, "license");
        return e && e->size;
    }
    void *handle;
    int ok;
    if (kind == THEMES) {
        struct theme t;
        u32 base;
        handle = theme_open(package, &t, &base);
        if (!handle)
            return 0;
        ok = theme_section(&t, "license") != NULL;
    } else {
        struct osos_path path;
        u32 size = 0;
        path_of(&path, kind, package->file, "/COPYING");
        if (osos_file_open(&path, 1, &handle))
            return 0;
        ok = !osos_file_size(handle, &size) && size;
    }
    osos_file_close(handle);
    return ok;
}

/* The notice or, with `licence`, the licence text of `package` into body. */
static int text_of(const struct package *package, int licence)
{
    if (kind == EXTENSIONS)
        return extension_text(package->pkg, licence ? "license" : "notice", &body);
    if (kind == THEMES)
        return theme_text(package, licence ? "license" : "notice", &body);
    struct osos_path path;
    path_of(&path, kind, package->file, licence ? "/COPYING" : "/NOTICE");
    if (file_text(&path, &body) && !licence) {
        u32 n = 0;
        while (body[n])
            n++;
        if (n > RVT_NOTICE_MAX)
            release(&body); /* a notice past the formats' cap */
    }
    return body != NULL;
}

/* The folder listings of themes, games and apps */

struct scan {
    u32 count, capacity;
};

/* The stem of a theme's file name in lower case; 0 for another file or
 * Classic, which Appearance carries. */
static int theme_stem(const char *name, char *out, u32 size)
{
    u32 n = 0;
    while (name[n])
        n++;
    if (n < 5 || n - 4 >= size || name[n - 4] != '.' || lower((uint8_t)name[n - 3]) != 'r' ||
        lower((uint8_t)name[n - 2]) != 'v' || lower((uint8_t)name[n - 1]) != 't')
        return 0;
    for (u32 i = 0; i < n - 4; i++)
        out[i] = (char)lower((uint8_t)name[i]);
    out[n - 4] = 0;
    const char *classic = "classic";
    for (u32 i = 0; out[i] == classic[i]; i++)
        if (!out[i])
            return 0;
    return 1;
}

/* A theme file, game or app folder of `kind`: counted while packages is
 * NULL, else added with its name when its metadata reads. A folder name past
 * the file field drops out. */
static void scanned(const char *name, int is_folder, struct scan *s)
{
    char stem[33];
    u32 n = 0;
    while (name[n])
        n++;
    if (kind == THEMES ? is_folder || !theme_stem(name, stem, sizeof stem)
                       : !is_folder || name[0] == '.' || n >= sizeof stem)
        return;
    if (kind != THEMES)
        copy_field(stem, sizeof stem, name);
    if (!packages) {
        s->count++;
        return;
    }
    if (package_count >= s->capacity)
        return;
    struct package *package = packages + package_count;
    struct meta m;
    package->pkg = NULL;
    copy_field(package->file, sizeof package->file, stem);
    if (meta_of(package, &m)) {
        copy_field(package->name, sizeof package->name, m.name);
        package_count++;
    }
}

/* Each entry of folder `which` through scanned(). */
static void list_folder(u32 which, struct scan *s)
{
    struct osos_directory_iterator dir;
    struct osos_native_path_string entry;
    uint8_t is_folder;
    osos_path_string_init(&entry);
    osos_directory_init(&dir, folders[which], 0);
    while (osos_directory_next(&dir, &entry, &is_folder))
        scanned(osos_path_string_text(&entry), is_folder, s);
    osos_directory_destroy(&dir);
    osos_path_string_destroy(&entry);
}

static void free_packages(void)
{
    rvx_free(NULL, packages);
    packages = NULL;
    package_count = 0;
}

static int before(const struct package *a, const struct package *b)
{
    for (u32 i = 0;; i++) {
        int x = lower((uint8_t)a->name[i]), y = lower((uint8_t)b->name[i]);
        if (x != y || !x)
            return x < y;
    }
}

/* Swaps two packages field by field. */
static void swap(struct package *a, struct package *b)
{
    Pkg *pkg = a->pkg;
    a->pkg = b->pkg;
    b->pkg = pkg;
    for (u32 i = 0; i < sizeof a->file; i++) {
        char c = a->file[i];
        a->file[i] = b->file[i];
        b->file[i] = c;
    }
    for (u32 i = 0; i < sizeof a->name; i++) {
        char c = a->name[i];
        a->name[i] = b->name[i];
        b->name[i] = c;
    }
}

/* Reads the packages of `which` that can be shown, by name: a running
 * extension under its name in the iPod's language, a theme, game or app
 * whose metadata reads. */
static void read_packages(u32 which)
{
    free_packages();
    kind = (uint8_t)which;
    kind_icon = kind_icons[which];
    struct scan s = {0};
    if (which == EXTENSIONS)
        for (Pkg *p = rvx_packages; p; p = p->next)
            s.count += p->state == 2 && p->manifest;
    else
        list_folder(which, &s);
    Pkg *classic = which == THEMES ? classic_owner() : NULL;
    s.count += classic != NULL;
    s.capacity = s.count;
    packages = s.capacity ? rvx_alloc(NULL, s.capacity * sizeof *packages) : NULL;
    if (!packages)
        return;
    if (which != EXTENSIONS)
        list_folder(which, &s);
    if (classic && package_count < s.capacity) {
        struct package *package = packages + package_count;
        struct meta m;
        package->pkg = classic;
        copy_field(package->file, sizeof package->file, "classic");
        if (theme_meta(package, &m)) {
            copy_field(package->name, sizeof package->name, m.name);
            package_count++;
        }
    }
    for (Pkg *p = rvx_packages; which == EXTENSIONS && p; p = p->next) {
        if (p->state != 2 || !p->manifest || package_count >= s.capacity)
            continue;
        struct package *package = packages + package_count++;
        package->pkg = p;
        package->file[0] = 0;
        copy_field(package->name, sizeof package->name, manifest_field(p, 1));
    }
    /* By name, ignoring case. */
    for (u32 i = 1; i < package_count; i++)
        for (u32 j = i; j > 0 && before(&packages[j], &packages[j - 1]); j--)
            swap(&packages[j], &packages[j - 1]);
}

/* How many packages of `which` the list shows. */
static u32 count_of(u32 which)
{
    read_packages(which);
    u32 n = package_count;
    free_packages();
    return n;
}

static void push(const char *id)
{
    rvx_push(NULL, id, NULL);
}

static int list_available(const struct context *ctx, u32 index)
{
    (void)ctx;
    if (!counted) {
        for (u32 k = 0; k < KINDS; k++)
            counts[k] = count_of(k);
        counted = 1;
    }
    return !index || counts[index - 1] != 0;
}

static void open_kind(u32 which)
{
    read_packages(which);
    push("info.packages");
}

/* RepriseOS's list and a package's: Notice, then Licence when the package
 * carries one */

static u32 pages_count(const struct context *ctx)
{
    (void)ctx;
    return 2;
}

static u32 package_pages_count(const struct context *ctx)
{
    (void)ctx;
    return 1u + has_licence;
}

/* Each package opens on Notice. */
static u32 first_page(const struct context *ctx)
{
    (void)ctx;
    return 0;
}

static const char *pages_row(const struct context *ctx, u32 index, const char **detail)
{
    (void)ctx;
    *detail = NULL;
    return text(index == 1 ? CORE_TEXT(packages, licence) : CORE_TEXT(packages, notice));
}

/* The Licence page with one paragraph per part of body. */
static void push_licence(void)
{
    static const char *const ids[] = {"info.licence",  "info.licence2", "info.licence3",
                                      "info.licence4", "info.licence5", "info.licence6", "info.licence7"};
    split_body();
    push(ids[part_count > 1 ? part_count - 1 : 0]);
}

static int os_select(const struct context *ctx, u32 index)
{
    (void)ctx;
    if (index == 0) {
        push("info.credits");
        return 0;
    }
    struct entry catalog[RVX_CORE_ASSETS_MAX];
    u32 count = 0, hash = rvx_hash("license");
    void *file = rvx_core_assets(catalog, &count);
    release(&body);
    for (u32 i = 0; file && i < count && !body; i++)
        if (catalog[i].name == hash)
            entry_text(file, catalog + i, &body);
    if (file)
        osos_file_close(file);
    push_licence();
    return 0;
}

/* The Notice page: the version and author, then the notice as the package
 * carries it (credits.py starts it with the copyright lines and the licence).
 * Without a notice: the name as listed, the version and author, the licence
 * and the repository, one line each. */
static void describe(const struct meta *m)
{
    const char *args[] = {m->version[0] ? m->version : text(CORE_TEXT(packages, unknown)),
                          m->author};
    char by[128];
    fill(by, by + sizeof by,
         m->author[0] ? CORE_TEXT(packages, version_by) : CORE_TEXT(packages, version), args,
         2);
    u32 bytes = sizeof *m + sizeof by + 2;
    for (const char *b = body; b && *b; b++)
        bytes++;
    paragraph = rvx_alloc(NULL, bytes);
    if (!paragraph)
        return;
    const char *lines[] = {packages[selected].name, by, m->license, m->repository};
    char *out = paragraph, *end = paragraph + bytes;
    if (body) {
        out = put(out, end, by);
        out = put(out, end, "\n\n");
        put(out, end, body);
        return;
    }
    for (u32 i = 0; i < sizeof lines / sizeof *lines; i++) {
        if (i)
            out = put(out, end, "\n");
        out = put(out, end, lines[i]);
    }
}

static int package_select(const struct context *ctx, u32 index)
{
    (void)ctx;
    if (selected >= package_count)
        return 0;
    release(&body);
    release(&paragraph);
    has_people = 0;
    text_of(packages + selected, index == 1);
    if (index == 1) {
        push_licence();
        return 0;
    }
    struct meta m;
    if (meta_of(packages + selected, &m))
        describe(&m);
    release(&body);
    has_people = paragraph && split_people();
    push(has_people ? "info.notice.people" : "info.notice");
    return 0;
}

/* A kind's list of packages */

static u32 packages_count(const struct context *ctx)
{
    (void)ctx;
    return package_count;
}

static const char *packages_row(const struct context *ctx, u32 index, const char **detail)
{
    (void)ctx;
    *detail = NULL;
    return index < package_count ? packages[index].name : "";
}

static int packages_select(const struct context *ctx, u32 index)
{
    (void)ctx;
    struct meta m;
    if (index < package_count) {
        selected = index;
        licence_id[0] = 0;
        if (meta_of(packages + index, &m))
            copy_field(licence_id, sizeof licence_id, m.license);
        has_licence = (uint8_t)licence_of(packages + index);
        push("info.package");
    }
    return 0;
}

/* Titles, captions and paragraphs */

static const char *licence_caption(const struct context *ctx)
{
    (void)ctx;
    return licence_id;
}

static const char *repriseos_title(const struct context *ctx)
{
    (void)ctx;
    return "RepriseOS";
}

static const char *kind_title(const struct context *ctx)
{
    (void)ctx;
    return text(kind_labels[kind]);
}

static const char *installed_count(u32 count)
{
    char number[12];
    const char *args[] = {number};
    rv_format_number(number, sizeof number, count);
    fill(line, line + sizeof line, CORE_TEXT(packages, installed), args, 1);
    return line;
}

static const char *installed_text(const struct context *ctx)
{
    (void)ctx;
    return installed_count(package_count);
}

static const char *package_title(const struct context *ctx)
{
    (void)ctx;
    return selected < package_count ? packages[selected].name : "";
}

static const char *credits_text(const struct context *ctx, u32 index)
{
    (void)ctx;
    return index == 0   ? "RepriseOS " CFW_VERSION_TEXT
           : index == 2 ? "Build: " CFW_REVISION
                        : NULL;
}

static const char *notice_text(const struct context *ctx, u32 index)
{
    (void)ctx;
    (void)index;
    return paragraph;
}

static const char *people_text(const struct context *ctx, u32 index)
{
    (void)ctx;
    return has_people && index < PEOPLE_PARTS ? people[index] : NULL;
}

/* Cuts paragraph at its "Contributors:" block (credits.py writes it after the
 * licence lines). Returns 0 when the notice has none. */
static int split_people(void)
{
    static const char marker[] = "\n\nContributors:\n";
    char *at = paragraph;
    for (; *at; at++) {
        u32 i = 0;
        while (marker[i] && at[i] == marker[i])
            i++;
        if (!marker[i])
            break;
    }
    if (!*at)
        return 0;
    char *names = at + sizeof marker - 1, *end = names;
    while (*end && !(end[0] == '\n' && end[1] == '\n'))
        end++;
    const char *after = *end ? end + 2 : end;
    *at = 0;
    *end = 0;
    people[0] = paragraph;
    people[1] = "Contributors:";
    people[2] = names;
    people[3] = after;
    return 1;
}

static const char *licence_text(const struct context *ctx, u32 index)
{
    (void)ctx;
    /* parts point into body and are invalid without it. */
    return body && index < LICENCE_PARTS ? parts[index] : NULL;
}

/* A page's texts stay until the next page loads its own or Info closes: the
 * page that closes may report it after the next one opened. */
static void list_closed(const struct context *ctx)
{
    (void)ctx;
    release(&body);
    release(&paragraph);
    has_people = 0;
    free_packages();
    counted = 0;
}

static const uint16_t paragraphs[LICENCE_PARTS];

#define KIND_CALLBACKS(name, index) \
    static void open_##name(const struct context *ctx) \
    { \
        (void)ctx; \
        open_kind(index); \
    } \
    static const char *count_##name(const struct context *ctx) \
    { \
        (void)ctx; \
        return installed_count(counts[index]); \
    }

KIND_CALLBACKS(extensions, EXTENSIONS)
KIND_CALLBACKS(themes, THEMES)
KIND_CALLBACKS(games, GAMES)
KIND_CALLBACKS(apps, APPS)
#undef KIND_CALLBACKS

static const struct bitmap firmware_icon = {"repriseos"};

static const struct row info_rows[] = {
    {.kind = RV_ROW_KIND_PUSH, .screen = "info.repriseos", .text = repriseos_title},
    {.label = CORE_TEXT(packages, extensions), .kind = RV_ROW_KIND_ACTION, .action = open_extensions},
    {.label = CORE_TEXT(packages, themes), .kind = RV_ROW_KIND_ACTION, .action = open_themes},
    {.label = (uint16_t)RV_TEXT_STOCK(games), .kind = RV_ROW_KIND_ACTION, .action = open_games},
    {.label = (uint16_t)RV_TEXT_STOCK(apps), .kind = RV_ROW_KIND_ACTION, .action = open_apps},
};

static const struct pane info_panes[] = {
    {.label = CORE_TEXT(packages, firmware_preview), .bitmap = &firmware_icon},
    {.text = count_extensions, .bitmap = &kind_icons[EXTENSIONS]},
    {.text = count_themes, .bitmap = &kind_icons[THEMES]},
    {.text = count_games, .bitmap = &kind_icons[GAMES]},
    {.text = count_apps, .bitmap = &kind_icons[APPS]},
};

static const struct screen screens[] = {
    {.id = "info", .title = CORE_TEXT(repriseos_info), .kind = RV_SCREEN_KIND_LIST,
     .list = {.rows = info_rows, .count = sizeof info_rows / sizeof info_rows[0],
              .panes = info_panes, .available = list_available},
     .closed = list_closed},
    {.id = "info.repriseos", .title_text = repriseos_title,
     .kind = RV_SCREEN_KIND_DYNAMIC_LIST,
     .dynamic = {.count = pages_count, .row = pages_row, .select = os_select},
     .caption = CORE_TEXT(packages, core_licence), .bitmap = &firmware_icon},
    {.id = "info.credits", .title = CORE_TEXT(packages, notice), .kind = RV_SCREEN_KIND_TEXT,
     .text = {credits, sizeof credits / sizeof credits[0], credits_text}},
    {.id = "info.packages", .title_text = kind_title, .kind = RV_SCREEN_KIND_DYNAMIC_LIST,
     .dynamic = {.count = packages_count, .row = packages_row, .select = packages_select},
     .caption_text = installed_text, .bitmap = &kind_icon},
    {.id = "info.package", .title_text = package_title, .kind = RV_SCREEN_KIND_DYNAMIC_LIST,
     .dynamic = {.count = package_pages_count, .row = pages_row, .select = package_select,
                 .initial = first_page},
     .caption_text = licence_caption, .bitmap = &kind_icon},
    {.id = "info.notice", .title = CORE_TEXT(packages, notice), .kind = RV_SCREEN_KIND_TEXT,
     .text = {paragraphs, 1, notice_text}},
    {.id = "info.notice.people", .title = CORE_TEXT(packages, notice),
     .kind = RV_SCREEN_KIND_TEXT, .text = {people_lines, PEOPLE_PARTS, people_text}},
    {.id = "info.licence", .title = CORE_TEXT(packages, licence), .kind = RV_SCREEN_KIND_TEXT,
     .text = {paragraphs, 1, licence_text}},
    {.id = "info.licence2", .title = CORE_TEXT(packages, licence),
     .kind = RV_SCREEN_KIND_TEXT, .text = {paragraphs, 2, licence_text}},
    {.id = "info.licence3", .title = CORE_TEXT(packages, licence),
     .kind = RV_SCREEN_KIND_TEXT, .text = {paragraphs, 3, licence_text}},
    {.id = "info.licence4", .title = CORE_TEXT(packages, licence),
     .kind = RV_SCREEN_KIND_TEXT, .text = {paragraphs, 4, licence_text}},
    {.id = "info.licence5", .title = CORE_TEXT(packages, licence),
     .kind = RV_SCREEN_KIND_TEXT, .text = {paragraphs, 5, licence_text}},
    {.id = "info.licence6", .title = CORE_TEXT(packages, licence),
     .kind = RV_SCREEN_KIND_TEXT, .text = {paragraphs, 6, licence_text}},
    {.id = "info.licence7", .title = CORE_TEXT(packages, licence),
     .kind = RV_SCREEN_KIND_TEXT, .text = {paragraphs, 7, licence_text}},
};

const struct rvx_overlay rvx_overlay __attribute__((used, section(".rvx.overlay"))) = {
    RVX_OVERLAY_MAGIC, screens, sizeof screens / sizeof screens[0]};
