/* SPDX-License-Identifier: GPL-3.0-only */

/* Reads the names, authors and texts of extensions, themes, games and apps for
 * RepriseOS Info. */

#include "info.h"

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

static const char *const folders[KINDS] = {NULL, "/Reprise/Themes", "/Reprise/Games",
                                           "/Reprise/Apps"};
/* Where the installer keeps the licence, notice and licence text of a PodBox
 * Arcade game, in a folder named after its id and with the file names of an eApp
 * package. */
#define CART_LICENCES "/Reprise/Data/Extensions/homebrew/licences/"

struct package *info_packages;
u32 info_package_count;
uint8_t info_kind;
char *info_body;

void info_release(char **memory)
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

void info_copy_field(char *out, u32 size, const void *from)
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

char *info_put(char *out, const char *end, const char *s)
{
    while (s && *s && out + 1 < end)
        *out++ = *s++;
    if (out < end)
        *out = 0;
    return out;
}

/* "/Reprise/<folder>/<name><suffix>" into `path`. */
static void path_of(struct osos_path *path, u32 which, const char *name,
                    const char *suffix)
{
    char text_path[160], *out = text_path, *end = text_path + sizeof text_path;
    out = info_put(out, end, folders[which]);
    out = info_put(out, end, "/");
    out = info_put(out, end, name);
    info_put(out, end, suffix);
    osos_path_init(path, text_path);
}

/* The file `leaf` that comes with a game or app of `info_kind`. */
static void path_beside(struct osos_path *path, const struct package *package,
                        const char *leaf)
{
    char text_path[96], *out = text_path, *end = text_path + sizeof text_path;
    if (!package->cart[0]) {
        path_of(path, info_kind, package->file, leaf);
        return;
    }
    out = info_put(out, end, CART_LICENCES);
    out = info_put(out, end, package->cart);
    info_put(out, end, leaf);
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

int info_entry_text(void *file, const struct entry *e, char **out)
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

/* The file `leaf` that comes with a game or app of `info_kind`, as text. */
static int text_beside(const struct package *package, const char *leaf, char **out)
{
    struct osos_path path;
    void *file;
    u32 size = 0;
    if (!package->eapp[0]) {
        path_beside(&path, package, leaf);
        return file_text(&path, out);
    }
    path_of(&path, info_kind, package->file, "");
    if (osos_file_open(&path, 1, &file))
        return 0;
    int ok = info_eapp_find(file, leaf + 1, &size) && read_text(file, size, 0, 0, out);
    osos_file_close(file);
    return ok;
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
    info_copy_field(m->name, sizeof m->name, manifest_field(p, 1));
    info_copy_field(m->version, sizeof m->version, manifest_field(p, 3));
    info_copy_field(m->author, sizeof m->author, manifest_field(p, 4));
    info_copy_field(m->license, sizeof m->license, manifest_field(p, 5));
    info_copy_field(m->repository, sizeof m->repository, manifest_field(p, 6));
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
    int ok = info_entry_text(file, e, out);
    osos_file_close(file);
    return ok;
}

/* Themes */

/* The extension that carries Classic as its data entry "classic", NULL
 * without one. The entry holds a whole .rvt, stored as is. */
static Pkg *classic_owner(void)
{
    for (Pkg *p = rvx_packages; p; p = p->next) {
        const struct entry *e =
            p->state == 2 && p->manifest ? extension_entry(p, "classic") : NULL;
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
        t->count <= RVT_SECTIONS_MAX &&
        (package->pkg || theme_named(t->id, package->file))) {
        u32 crc = t->crc;
        t->crc = 0;
        if (crc32((const uint8_t *)t, offsetof(struct theme, sections) +
                                          t->count * sizeof *t->sections) == crc)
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
    info_copy_field(m->name, sizeof m->name, t.name);
    info_copy_field(m->version, sizeof m->version, t.version_text);
    info_copy_field(m->author, sizeof m->author, t.author);
    info_copy_field(m->license, sizeof m->license, t.license);
    info_copy_field(m->repository, sizeof m->repository, t.repository);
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
        ok = info_entry_text(handle, &e, out);
        if (ok && crc32((const uint8_t *)*out, e.size) != section->crc) {
            info_release(out);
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
    static const char *const entities[] = {"&amp;&", "&lt;<", "&gt;>", "&quot;\"",
                                           "&apos;'"};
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

/* Whether `plist` has `key`. */
static int plist_has(const char *plist, const char *key)
{
    for (; *plist; plist++) {
        u32 i = 0;
        while (key[i] && plist[i] == key[i])
            i++;
        if (!key[i])
            return 1;
    }
    return 0;
}

static int app_meta(const struct package *package, struct meta *m)
{
    char *plist;
    if (package->cart[0]) {
        struct osos_path cart;
        void *file;
        char id[INFO_CART_ID];
        path_of(&cart, info_kind, package->file, "");
        if (osos_file_open(&cart, 1, &file))
            return 0;
        int ok = info_cart_meta(file, m, id);
        osos_file_close(file);
        if (!ok)
            return 0;
        if (!m->name[0]) { /* the file name without its extension */
            info_copy_field(m->name, sizeof m->name, package->file);
            u32 n = 0;
            while (package->file[n])
                n++;
            if (n - 4 < sizeof m->name)
                m->name[n - 4] = 0;
        }
        /* A file the user copied has no licence beside it. */
        if (!text_beside(package, "/Manifest.plist", &plist))
            return 1;
    } else {
        if (!text_beside(package, "/Manifest.plist", &plist))
            return 0;
        plist_value(plist, "<key>Name</key>", m->name, sizeof m->name);
        plist_value(plist, "<key>Version</key>", m->version, sizeof m->version);
        plist_value(plist, "<key>Author</key>", m->author, sizeof m->author);
        m->reprise_only = (uint8_t)plist_has(plist, "<key>RequiresRepriseOS</key>");
    }
    plist_value(plist, "<key>License</key>", m->license, sizeof m->license);
    plist_value(plist, "<key>Repository</key>", m->repository, sizeof m->repository);
    rvx_free(NULL, plist);
    return m->name[0] != 0;
}

/* One package of `info_kind` */

int info_meta_of(const struct package *package, struct meta *m)
{
    m->name[0] = m->version[0] = m->author[0] = m->license[0] = m->repository[0] = 0;
    m->reprise_only = 0;
    if (info_kind == EXTENSIONS) {
        extension_meta(package->pkg, m);
        return 1;
    }
    if (info_kind == THEMES)
        return theme_meta(package, m);
    return app_meta(package, m);
}

int info_licence_of(const struct package *package)
{
    if (info_kind == EXTENSIONS) {
        const struct entry *e = extension_entry(package->pkg, "license");
        return e && e->size;
    }
    void *handle;
    int ok;
    if (info_kind == THEMES) {
        struct theme t;
        u32 base;
        handle = theme_open(package, &t, &base);
        if (!handle)
            return 0;
        ok = theme_section(&t, "license") != NULL;
    } else {
        struct osos_path path;
        u32 size = 0;
        if (package->eapp[0])
            path_of(&path, info_kind, package->file, "");
        else
            path_beside(&path, package, "/COPYING");
        if (osos_file_open(&path, 1, &handle))
            return 0;
        ok = (package->eapp[0] ? info_eapp_find(handle, "COPYING", &size)
                               : !osos_file_size(handle, &size)) &&
             size;
    }
    osos_file_close(handle);
    return ok;
}

int info_text_of(const struct package *package, int licence)
{
    if (info_kind == EXTENSIONS)
        return extension_text(package->pkg, licence ? "license" : "notice", &info_body);
    if (info_kind == THEMES)
        return theme_text(package, licence ? "license" : "notice", &info_body);
    if (text_beside(package, licence ? "/COPYING" : "/NOTICE", &info_body) && !licence) {
        u32 n = 0;
        while (info_body[n])
            n++;
        if (n > RVT_NOTICE_MAX)
            info_release(&info_body); /* a notice past the formats' cap */
    }
    return info_body != NULL;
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
    if (n < 5 || n - 4 >= size || name[n - 4] != '.' ||
        lower((uint8_t)name[n - 3]) != 'r' || lower((uint8_t)name[n - 2]) != 'v' ||
        lower((uint8_t)name[n - 1]) != 't')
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

/* Whether `name` ends in the lower-case `extension`, in any case. */
static int ends_in(const char *name, const char *extension)
{
    u32 n = 0, k = 0;
    while (name[n])
        n++;
    while (extension[k])
        k++;
    if (n <= k)
        return 0;
    for (u32 i = 0; i < k; i++)
        if (lower((uint8_t)name[n - k + i]) != extension[i])
            return 0;
    return 1;
}

static int file_before(const char *a, const char *b)
{
    while (*a && lower((uint8_t)*a) == lower((uint8_t)*b))
        a++, b++;
    return lower((uint8_t)*a) < lower((uint8_t)*b);
}

static int same_text(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

/* The id of the .pbg file package->file; 0 for a file that is none and for a
 * second copy of a game that is there already. */
static int find_cart(struct package *package)
{
    struct osos_path path;
    struct meta m;
    void *file;
    path_of(&path, info_kind, package->file, "");
    if (osos_file_open(&path, 1, &file))
        return 0;
    int ok = info_cart_meta(file, &m, package->cart);
    osos_file_close(file);
    for (u32 i = 0; ok && i < info_package_count; i++) {
        u32 k = 0;
        while (k < INFO_CART_ID - 1 && info_packages[i].cart[k] == package->cart[k])
            k++;
        ok = k < INFO_CART_ID - 1;
    }
    return ok;
}

/* Whether Homebrew takes `id` from an .eapp file. */
static int is_eapp_id(const char *id)
{
    if (!*id || *id == '.')
        return 0;
    for (; *id; id++)
        if (*id == '/' || *id == '\\' || *id == ':' || *id == '&')
            return 0;
    return 1;
}

/* The id of the .eapp file package->file; 0 for a file that is none and for one
 * whose folder is a package itself. Of two files with one id the first by name
 * counts, as in Homebrew's list: it takes over the other's place. */
static int find_eapp(struct package *package)
{
    struct osos_path path;
    char *plist;
    void *file;
    package->eapp[0] = '?'; /* text_beside looks in the file */
    package->eapp[1] = 0;
    if (!text_beside(package, "/Manifest.plist", &plist))
        return 0;
    plist_value(plist, "<key>GUID</key>", package->eapp, sizeof package->eapp);
    rvx_free(NULL, plist);
    if (!is_eapp_id(package->eapp))
        return 0;
    for (u32 i = 0; i < info_package_count; i++)
        if (same_text(info_packages[i].eapp, package->eapp)) {
            struct package *other = info_packages + i;
            struct meta m;
            if (file_before(package->file, other->file) && info_meta_of(package, &m)) {
                info_copy_field(other->file, sizeof other->file, package->file);
                info_copy_field(other->name, sizeof other->name, m.name);
            }
            return 0;
        }
    path_of(&path, info_kind, package->eapp, "/Manifest.plist");
    if (osos_file_open(&path, 1, &file))
        return 1;
    osos_file_close(file);
    return 0;
}

/* A theme file, or a folder, .eapp or .pbg file of games or apps: counted while
 * info_packages is NULL, else added with its name when its metadata reads. A
 * name past the file field drops out. */
static void scanned(const char *name, int is_folder, struct scan *s)
{
    char stem[33];
    u32 n = 0;
    const int file = info_kind != THEMES && !is_folder;
    const int cart = file && ends_in(name, ".pbg"), eapp = file && ends_in(name, ".eapp");
    while (name[n])
        n++;
    if (info_kind == THEMES ? is_folder || !theme_stem(name, stem, sizeof stem)
                            : name[0] == '.' ||
                                  n >= sizeof ((struct package *)0)->file ||
                                  (file && !cart && !eapp))
        return;
    if (!info_packages) {
        s->count++;
        return;
    }
    if (info_package_count >= s->capacity)
        return;
    struct package *package = info_packages + info_package_count;
    struct meta m;
    package->pkg = NULL;
    package->cart[0] = package->eapp[0] = 0;
    info_copy_field(package->file, sizeof package->file,
                    info_kind == THEMES ? stem : name);
    if ((cart && !find_cart(package)) || (eapp && !find_eapp(package)))
        return;
    if (info_meta_of(package, &m)) {
        info_copy_field(package->name, sizeof package->name, m.name);
        info_package_count++;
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

void info_free_packages(void)
{
    rvx_free(NULL, info_packages);
    info_packages = NULL;
    info_package_count = 0;
}

static int before(const struct package *a, const struct package *b)
{
    for (u32 i = 0;; i++) {
        int x = lower((uint8_t)a->name[i]), y = lower((uint8_t)b->name[i]);
        if (x != y || !x)
            return x < y;
    }
}

static void swap(struct package *a, struct package *b)
{
    char *x = (char *)a, *y = (char *)b;
    for (u32 i = 0; i < sizeof *a; i++) {
        char c = x[i];
        x[i] = y[i];
        y[i] = c;
    }
}

void info_read_packages(u32 which)
{
    info_free_packages();
    info_kind = (uint8_t)which;
    struct scan s = {0};
    if (which == EXTENSIONS)
        for (Pkg *p = rvx_packages; p; p = p->next)
            s.count += p->state == 2 && p->manifest;
    else
        list_folder(which, &s);
    Pkg *classic = which == THEMES ? classic_owner() : NULL;
    s.count += classic != NULL;
    s.capacity = s.count;
    info_packages =
        s.capacity ? rvx_alloc(NULL, s.capacity * sizeof *info_packages) : NULL;
    if (!info_packages)
        return;
    if (which != EXTENSIONS)
        list_folder(which, &s);
    if (classic && info_package_count < s.capacity) {
        struct package *package = info_packages + info_package_count;
        struct meta m;
        package->pkg = classic;
        package->cart[0] = package->eapp[0] = 0;
        info_copy_field(package->file, sizeof package->file, "classic");
        if (theme_meta(package, &m)) {
            info_copy_field(package->name, sizeof package->name, m.name);
            info_package_count++;
        }
    }
    for (Pkg *p = rvx_packages; which == EXTENSIONS && p; p = p->next) {
        if (p->state != 2 || !p->manifest || info_package_count >= s.capacity)
            continue;
        struct package *package = info_packages + info_package_count++;
        package->pkg = p;
        package->file[0] = package->cart[0] = package->eapp[0] = 0;
        info_copy_field(package->name, sizeof package->name, manifest_field(p, 1));
    }
    /* By name, ignoring case. */
    for (u32 i = 1; i < info_package_count; i++)
        for (u32 j = i; j > 0 && before(&info_packages[j], &info_packages[j - 1]); j--)
            swap(&info_packages[j], &info_packages[j - 1]);
}

u32 info_count_of(u32 which)
{
    info_read_packages(which);
    u32 n = info_package_count;
    info_free_packages();
    return n;
}
