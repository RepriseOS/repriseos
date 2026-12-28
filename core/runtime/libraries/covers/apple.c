/* SPDX-License-Identifier: GPL-3.0-only */

/* Where a cover comes from: Apple's ArtworkDB, its thumbnail files and the picture of
 * an empty cover. All but cover_load run on the UI task. */

#include "covers.h"
#include "osos.h"
#include "osos-2.0.5.h"
#include "rv_api.h"

/* The thumbnails iTunes writes for this iPod, the smallest first. */
static const struct cover_source sources[] = {
    {ArtworkFormatId_1061, 55, 112},
    {ArtworkFormatId_1055, 128, 256},
    {ArtworkFormatId_1068, 128, 256},
    {ArtworkFormatId_1060, 320, 640},
};

enum { SOURCES = sizeof sources / sizeof *sources };

void *cover_browser(void)
{
    const uint8_t *app = *(const uint8_t *const *)ADDR_App;
    void *browser = app && app[App_disk_mode_state] == DiskModeState_Idle
                        ? RV_FIELD(app, App_browser, void *)
                        : NULL;
    /* Library_LoadDatabases fills it last, behind the artwork. A library without
     * artwork has no ArtworkDB then. */
    return browser && RV_FIELD(browser, MediaBrowser_library, void *) ? browser : NULL;
}

/* The word is 0 or -1 for the picture of the whole item. The pictures of chapters are
 * in the same chain with another value. Apple takes one of the two for the cover. */
static int whole_item(const uint8_t *thumb)
{
    return RV_FIELD(thumb, ArtworkThumb_dimensions, u32) + 1 <= 1;
}

/* Whether a thumbnail of `side` pixels serves `size` better than one of `other`: the
 * smallest that is large enough, else the largest. */
static int closer(u32 side, u32 other, u32 size)
{
    return other < size ? side > other : side >= size && side < other;
}

static const uint8_t *thumbnail(void *browser, u32 artwork, u32 size,
                                const struct cover_source **source)
{
    void *database = RV_FIELD(browser, MediaBrowser_artwork_database, void *);
    const uint8_t *image =
        database ? NATIVE_CALL(ArtworkDatabase_FindById)(database, artwork) : NULL;
    const uint8_t *found = NULL;
    if (!image)
        return NULL;
    for (const uint8_t *t = RV_FIELD(image, ArtworkImage_thumbs, const uint8_t *); t;
         t = RV_FIELD(t, ArtworkThumb_next, const uint8_t *))
        for (const struct cover_source *s = sources; s < sources + SOURCES; s++) {
            if (RV_FIELD(t, ArtworkThumb_format, u32) != s->format ||
                RV_FIELD(t, ArtworkThumb_size, u32) < (u32)s->side * s->row_bytes)
                continue;
            int rank = found ? whole_item(t) - whole_item(found) : 1;
            if (rank > 0 || (!rank && closer(s->side, (*source)->side, size))) {
                found = t;
                *source = s;
            }
        }
    return found;
}

/* The path ArtworkThumb_ResolveFilePath builds, without its two looks at the disk. */
static int file_path(const uint8_t *thumb, const uint8_t *database,
                     struct osos_path *path)
{
    void *names = NATIVE_CALL(ArtworkThumb_GetNameCache)((void *)thumb);
    void *data = NULL;
    u32 bytes = 0, n = 0, token = RV_FIELD(thumb, ArtworkThumb_file, u32);
    if (!token || !names || NATIVE_CALL(StringCache_AcquireReadAccess)(names))
        return 0;
    int e = NATIVE_CALL(StringCache_GetTokenView)(names, token, &data, &bytes);
    const uint16_t *name = data;
    int whole_name = !e && name && bytes >= 2;
    path->volume = 0;
    if (whole_name && *name == ':') {
        *path = *(const struct osos_path *)(database + ArtworkDatabase_base_path);
        while (n < sizeof path->text && path->text[n])
            n++;
    }
    for (u32 i = 0; whole_name && i < bytes / 2; i++) {
        whole_name = n < sizeof path->text - 1 && name[i] && name[i] < 0x80;
        if (whole_name)
            path->text[n++] = (char)(name[i] == ':' ? '\\' : name[i]);
    }
    NATIVE_CALL(StringCache_ReleaseReadAccess)(names);
    if (whole_name)
        path->text[n] = 0;
    return whole_name;
}

int cover_find(void *browser, u32 artwork, u32 size, struct cover_job *job)
{
    const struct cover_source *source = NULL;
    const uint8_t *thumb = thumbnail(browser, artwork, size, &source);
    if (!thumb || !job)
        return thumb != NULL;
    job->source = source;
    job->size = size;
    job->offset = RV_FIELD(thumb, ArtworkThumb_offset, u32);
    return file_path(thumb, RV_FIELD(browser, MediaBrowser_artwork_database, void *),
                     &job->path);
}

u32 cover_clock(void)
{
    return NATIVE_CALL(Clock_GetMicroseconds)();
}

const uint16_t *cover_proxy(u32 *side, u32 *pitch)
{
    const uint8_t *b = (const uint8_t *)osos_ui_bitmap(RES_CoverFlow_Proxy_Image);
    const int32_t *bounds = (const int32_t *)(const void *)(b + BMap_bounds);
    if (!b || !rvx_bmap_whole(b) ||
        RV_FIELD(b, BMap_format, uint16_t) != BMapFormat_RGB565 ||
        bounds[2] - bounds[0] != bounds[3] - bounds[1] ||
        bounds[2] - bounds[0] > AREA_SIDE_MAX)
        return NULL;
    *side = (u32)(bounds[2] - bounds[0]);
    *pitch = RV_FIELD(b, BMap_stride, uint16_t) / 2;
    return (const uint16_t *)(b + BMap_payload);
}

/* On the file task. */
int cover_load(void *arg)
{
    struct cover_job *job = arg;
    const struct cover_source *s = job->source;
    void *file;
    if (osos_file_open_status(&job->path, 0, &file))
        return NOT_FOUND;
    area_init(&job->area, job->out, (job->size + 1) & ~1u, s->side, job->size);
    int e = osos_file_seek(file, job->offset, 0);
    for (u32 y = 0; !e && y < s->side;) {
        u32 rows = COVER_STRIP_BYTES / s->row_bytes, got = 0;
        if (rows > s->side - y)
            rows = s->side - y;
        e = osos_file_read(file, job->strip, rows * s->row_bytes, &got) ||
            got != rows * s->row_bytes;
        for (u32 i = 0; !e && i < rows; i++)
            area_row(&job->area, (const uint16_t *)(job->strip + i * s->row_bytes));
        y += rows;
    }
    osos_file_close(file);
    return e ? NOT_FOUND : OK;
}
