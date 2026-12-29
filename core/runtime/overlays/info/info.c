/* SPDX-License-Identifier: GPL-3.0-only */

/* The screens of Settings > RepriseOS Info, a core overlay (overlay.c). The
 * row and its pane are ui/info.c. The Info list shows RepriseOS first, then
 * Extensions, Themes, Games and Apps while one of the kind is installed.
 * RepriseOS opens its Notice, the credits page with the version, the build and
 * the runtime's texts, and its Licence, the text of the license entry in
 * reprise.bin's asset trailer. A kind opens the list of its packages by name.
 * A package opens its Notice, its version and author with the notice it
 * carries, and its Licence, the licence text it carries. A package without a
 * notice shows its name, version, author, licence and repository. They come
 * from:
 * - an extension: its manifest and the rvx entries notice and license;
 * - a theme: the header of /Reprise/Themes/<id>.rvt and its sections notice
 *   and license, each matching its CRC-32;
 * - a game or app: the Manifest.plist of /Reprise/Games/<id>/ or
 *   /Reprise/Apps/<id>/ and its files NOTICE and COPYING;
 * - a game or app in one .eapp file: the same three files in it (eapp.c);
 * - a PodBox Arcade game: the .pbg file in /Reprise/Games/ or /Reprise/Apps/,
 *   and the same three files where the installer keeps them (packages.c).
 * A list is read when it opens and a text when its page opens. Each stays
 * until the next one of its kind replaces it or Info closes. The runtime
 * installs the row and the screens with no package as their owner, so their
 * texts come from the runtime's pool. */

#include "info.h"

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

static const uint16_t kind_labels[KINDS] = {
    CORE_TEXT(packages, extensions), CORE_TEXT(packages, themes),
    (uint16_t)RV_TEXT_STOCK(games), (uint16_t)RV_TEXT_STOCK(apps)};
/* The pane icon of a kind's lists: core/runtime/assets/<name>.png. */
static const struct bitmap kind_icons[KINDS] = {
    {"extensions"}, {"themes"}, {"games"}, {"apps"}};
static struct bitmap kind_icon; /* the icon of info_kind */

static u32 counts[KINDS];
static uint8_t counted;
static u32 selected;    /* the package whose pages open */
static char *paragraph; /* the metadata paragraph of the open Notice page */
/* The Licence page's paragraphs: info_body cut into parts of at most
 * PART_BYTES, as a text view draws nothing of a text near 32 KB. A page
 * declares as many paragraphs as the text has parts: an empty one adds its gap
 * at the bottom. */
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

/* Template `id` with each %s replaced by the next of `args`. */
static void fill(char *out, const char *end, uint16_t id, const char *const *args,
                 u32 n)
{
    const char *t = text(id);
    u32 used = 0;
    while (*t && out + 1 < end) {
        if (t[0] == '%' && t[1] == 's') {
            out = info_put(out, end, used < n ? args[used] : "");
            used++;
            t += 2;
        } else {
            *out++ = *t++;
        }
    }
    *out = 0;
}

/* Keep the packer's form feeds when they fit. For unpaginated files, leave
 * enough room in the remaining views even if the only newline is near the
 * beginning. read_text (packages.c) reserves one byte per view for the
 * terminators. */
static void split_body(void)
{
    part_count = 0;
    for (u32 i = 0; i < LICENCE_PARTS; i++)
        parts[i] = NULL;
    if (!info_body)
        return;

    u32 size = 0, start = 0, breaks = 0;
    int packed = 1;
    for (; info_body[size]; size++) {
        if (info_body[size] == '\f') {
            breaks++;
            start = size + 1;
        } else if (size - start >= PART_BYTES) {
            packed = 0;
        }
    }
    if (!packed || breaks >= LICENCE_PARTS)
        for (u32 i = 0; i < size; i++)
            if (info_body[i] == '\f')
                info_body[i] = '\n';

    /* Each fallback split consumes at least 22,977 bytes. Seven views
     * therefore cover MAX_TEXT even when every split uses a newline. */
    char *at = info_body;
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

static void push(const char *id)
{
    rvx_push(NULL, id, NULL);
}

static int list_available(const struct context *ctx, u32 index)
{
    (void)ctx;
    if (!counted) {
        for (u32 k = 0; k < KINDS; k++)
            counts[k] = info_count_of(k);
        counted = 1;
    }
    return !index || counts[index - 1] != 0;
}

static void open_kind(u32 which)
{
    info_read_packages(which);
    kind_icon = kind_icons[which];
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
    return text(index == 1 ? CORE_TEXT(packages, licence)
                           : CORE_TEXT(packages, notice));
}

/* The Licence page with one paragraph per part of info_body. */
static void push_licence(void)
{
    static const char *const ids[] = {"info.licence",  "info.licence2", "info.licence3",
                                      "info.licence4", "info.licence5", "info.licence6",
                                      "info.licence7"};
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
    struct core_assets a;
    u32 hash = rvx_hash("license");
    rvx_core_assets_open(&a);
    info_release(&info_body);
    for (u32 i = 0; i < a.count && !info_body; i++)
        if (a.catalog[i].name == hash)
            info_entry_text(a.file, a.catalog + i, &info_body);
    rvx_core_assets_close(&a);
    push_licence();
    return 0;
}

/* The Notice page: the version and author, whether an app needs RepriseOS, then
 * the notice as the package carries it (credits.py starts it with the copyright
 * lines and the licence).
 * Without a notice: the name as listed, the version and author, the licence
 * and the repository, one line each. */
static void describe(const struct meta *m)
{
    const char *args[] = {
        m->version[0] ? m->version : text(CORE_TEXT(packages, unknown)), m->author};
    char by[128];
    fill(by, by + sizeof by,
         m->author[0] ? CORE_TEXT(packages, version_by) : CORE_TEXT(packages, version),
         args, 2);
    const char *only = m->reprise_only ? text(CORE_TEXT(packages, reprise_only)) : "";
    u32 bytes = sizeof *m + sizeof by + 3;
    for (const char *b = only; *b; b++)
        bytes++;
    for (const char *b = info_body; b && *b; b++)
        bytes++;
    paragraph = rvx_alloc(NULL, bytes);
    if (!paragraph)
        return;
    const char *lines[] = {info_packages[selected].name, by, m->license, m->repository};
    char *out = paragraph, *end = paragraph + bytes;
    if (info_body) {
        out = info_put(out, end, by);
        if (only[0]) {
            out = info_put(out, end, "\n");
            out = info_put(out, end, only);
        }
        out = info_put(out, end, "\n\n");
        info_put(out, end, info_body);
        return;
    }
    for (u32 i = 0; i < sizeof lines / sizeof *lines; i++) {
        if (i)
            out = info_put(out, end, "\n");
        out = info_put(out, end, lines[i]);
    }
}

static int package_select(const struct context *ctx, u32 index)
{
    (void)ctx;
    if (selected >= info_package_count)
        return 0;
    info_release(&info_body);
    info_release(&paragraph);
    has_people = 0;
    info_text_of(info_packages + selected, index == 1);
    if (index == 1) {
        push_licence();
        return 0;
    }
    struct meta m;
    if (info_meta_of(info_packages + selected, &m))
        describe(&m);
    info_release(&info_body);
    has_people = paragraph && split_people();
    push(has_people ? "info.notice.people" : "info.notice");
    return 0;
}

/* A kind's list of packages */

static u32 packages_count(const struct context *ctx)
{
    (void)ctx;
    return info_package_count;
}

static const char *packages_row(const struct context *ctx, u32 index,
                                const char **detail)
{
    (void)ctx;
    *detail = NULL;
    return index < info_package_count ? info_packages[index].name : "";
}

static int packages_select(const struct context *ctx, u32 index)
{
    (void)ctx;
    struct meta m;
    if (index < info_package_count) {
        selected = index;
        licence_id[0] = 0;
        if (info_meta_of(info_packages + index, &m))
            info_copy_field(licence_id, sizeof licence_id, m.license);
        has_licence = (uint8_t)info_licence_of(info_packages + index);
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
    return text(kind_labels[info_kind]);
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
    return installed_count(info_package_count);
}

static const char *package_title(const struct context *ctx)
{
    (void)ctx;
    return selected < info_package_count ? info_packages[selected].name : "";
}

static const char *credits_text(const struct context *ctx, u32 index)
{
    (void)ctx;
    return index == 0   ? "RepriseOS " REPRISE_VERSION_TEXT
           : index == 2 ? "Build: " REPRISE_REVISION "\n\n" REPRISE_COPYRIGHT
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
    /* parts point into info_body and are invalid without it. */
    return info_body && index < LICENCE_PARTS ? parts[index] : NULL;
}

/* A page's texts stay until the next page loads its own or Info closes: the
 * page that closes may report it after the next one opened. */
static void list_closed(const struct context *ctx)
{
    (void)ctx;
    info_release(&info_body);
    info_release(&paragraph);
    has_people = 0;
    info_free_packages();
    counted = 0;
}

static const uint16_t paragraphs[LICENCE_PARTS];

#define KIND_CALLBACKS(name, index)                                                    \
    static void open_##name(const struct context *ctx)                                 \
    {                                                                                  \
        (void)ctx;                                                                     \
        open_kind(index);                                                              \
    }                                                                                  \
    static const char *count_##name(const struct context *ctx)                         \
    {                                                                                  \
        (void)ctx;                                                                     \
        return installed_count(counts[index]);                                         \
    }

KIND_CALLBACKS(extensions, EXTENSIONS)
KIND_CALLBACKS(themes, THEMES)
KIND_CALLBACKS(games, GAMES)
KIND_CALLBACKS(apps, APPS)
#undef KIND_CALLBACKS

static const struct bitmap firmware_icon = {"repriseos"};

static const struct row info_rows[] = {
    {.kind = RV_ROW_KIND_PUSH, .screen = "info.repriseos", .text = repriseos_title},
    {.label = CORE_TEXT(packages, extensions),
     .kind = RV_ROW_KIND_ACTION,
     .action = open_extensions},
    {.label = CORE_TEXT(packages, themes),
     .kind = RV_ROW_KIND_ACTION,
     .action = open_themes},
    {.label = (uint16_t)RV_TEXT_STOCK(games),
     .kind = RV_ROW_KIND_ACTION,
     .action = open_games},
    {.label = (uint16_t)RV_TEXT_STOCK(apps),
     .kind = RV_ROW_KIND_ACTION,
     .action = open_apps},
};

static const struct pane info_panes[] = {
    {.label = CORE_TEXT(packages, firmware_preview), .bitmap = &firmware_icon},
    {.text = count_extensions, .bitmap = &kind_icons[EXTENSIONS]},
    {.text = count_themes, .bitmap = &kind_icons[THEMES]},
    {.text = count_games, .bitmap = &kind_icons[GAMES]},
    {.text = count_apps, .bitmap = &kind_icons[APPS]},
};

static const struct screen screens[] = {
    {.id = "info",
     .title = CORE_TEXT(repriseos_info),
     .kind = RV_SCREEN_KIND_LIST,
     .list = {.rows = info_rows,
              .count = sizeof info_rows / sizeof info_rows[0],
              .panes = info_panes,
              .available = list_available},
     .closed = list_closed},
    {.id = "info.repriseos",
     .title_text = repriseos_title,
     .kind = RV_SCREEN_KIND_DYNAMIC_LIST,
     .dynamic = {.count = pages_count, .row = pages_row, .select = os_select},
     .caption = CORE_TEXT(packages, core_licence),
     .bitmap = &firmware_icon},
    {.id = "info.credits",
     .title = CORE_TEXT(packages, notice),
     .kind = RV_SCREEN_KIND_TEXT,
     .text = {credits, sizeof credits / sizeof credits[0], credits_text}},
    {.id = "info.packages",
     .title_text = kind_title,
     .kind = RV_SCREEN_KIND_DYNAMIC_LIST,
     .dynamic = {.count = packages_count,
                 .row = packages_row,
                 .select = packages_select},
     .caption_text = installed_text,
     .bitmap = &kind_icon},
    {.id = "info.package",
     .title_text = package_title,
     .kind = RV_SCREEN_KIND_DYNAMIC_LIST,
     .dynamic = {.count = package_pages_count,
                 .row = pages_row,
                 .select = package_select,
                 .initial = first_page},
     .caption_text = licence_caption,
     .bitmap = &kind_icon},
    {.id = "info.notice",
     .title = CORE_TEXT(packages, notice),
     .kind = RV_SCREEN_KIND_TEXT,
     .text = {paragraphs, 1, notice_text}},
    {.id = "info.notice.people",
     .title = CORE_TEXT(packages, notice),
     .kind = RV_SCREEN_KIND_TEXT,
     .text = {people_lines, PEOPLE_PARTS, people_text}},
    {.id = "info.licence",
     .title = CORE_TEXT(packages, licence),
     .kind = RV_SCREEN_KIND_TEXT,
     .text = {paragraphs, 1, licence_text}},
    {.id = "info.licence2",
     .title = CORE_TEXT(packages, licence),
     .kind = RV_SCREEN_KIND_TEXT,
     .text = {paragraphs, 2, licence_text}},
    {.id = "info.licence3",
     .title = CORE_TEXT(packages, licence),
     .kind = RV_SCREEN_KIND_TEXT,
     .text = {paragraphs, 3, licence_text}},
    {.id = "info.licence4",
     .title = CORE_TEXT(packages, licence),
     .kind = RV_SCREEN_KIND_TEXT,
     .text = {paragraphs, 4, licence_text}},
    {.id = "info.licence5",
     .title = CORE_TEXT(packages, licence),
     .kind = RV_SCREEN_KIND_TEXT,
     .text = {paragraphs, 5, licence_text}},
    {.id = "info.licence6",
     .title = CORE_TEXT(packages, licence),
     .kind = RV_SCREEN_KIND_TEXT,
     .text = {paragraphs, 6, licence_text}},
    {.id = "info.licence7",
     .title = CORE_TEXT(packages, licence),
     .kind = RV_SCREEN_KIND_TEXT,
     .text = {paragraphs, 7, licence_text}},
};

const struct rvx_overlay rvx_overlay __attribute__((used, section(".rvx.overlay"))) = {
    RVX_OVERLAY_MAGIC, screens, sizeof screens / sizeof screens[0]};
