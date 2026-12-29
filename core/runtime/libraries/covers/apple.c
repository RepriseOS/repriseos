/* SPDX-License-Identifier: GPL-3.0-only */

/* Where a picture comes from: Apple's ArtworkDB and photo database, their thumbnail
 * files and the picture of an empty cover. All but cover_load run on the UI task. */

#include "covers.h"
#include "albums.h"
#include "osos.h"
#include "osos-2.0.5.h"
#include "rv_api.h"

/* The thumbnails iTunes writes for this iPod, the smallest first. */
static const struct cover_source sources[] = {
    {ArtworkFormatId_1061, 55, 55, 112},
    {ArtworkFormatId_1055, 128, 128, 256},
    {ArtworkFormatId_1068, 128, 128, 256},
    {ArtworkFormatId_1060, 320, 320, 640},
};

static const struct cover_source photo_sources[] = {
    {ArtworkFormatId_1066, 64, 64, 128},
    {ArtworkFormatId_1024, PHOTO_WIDTH, PHOTO_HEIGHT, 2 * PHOTO_WIDTH},
};

enum {
    SOURCES = sizeof sources / sizeof *sources,
    PHOTO_SOURCES = sizeof photo_sources / sizeof *photo_sources,
};

void *cover_browser(void)
{
    return media_browser();
}

/* The word is 0 or -1 for the picture of the whole item. The pictures of chapters are
 * in the same chain with another value. Apple takes one of the two for the cover. */
static int whole_item(const uint8_t *thumb)
{
    return RV_FIELD(thumb, ArtworkThumb_time, u32) + 1 <= 1;
}

/* Whether a thumbnail of `side` pixels serves `size` better than one of `other`: the
 * smallest that is large enough, else the largest. */
static int closer(u32 side, u32 other, u32 size)
{
    return other < size ? side > other : side >= size && side < other;
}

static void *database_of(void *browser, struct cover_key key)
{
    return key.kind == COVER_PHOTO
               ? RV_FIELD(browser, MediaBrowser_photo_databases, void *)
               : RV_FIELD(browser, MediaBrowser_artwork_database, void *);
}

static const uint8_t *thumbnail(void *database, struct cover_key key,
                                const struct cover_source **source)
{
    int photo = key.kind == COVER_PHOTO;
    const struct cover_source *first = photo ? photo_sources : sources,
                              *end = first + (photo ? PHOTO_SOURCES : SOURCES);
    const uint8_t *image =
        database ? NATIVE_CALL(ArtworkDatabase_FindById)(database, key.id) : NULL;
    const uint8_t *found = NULL;
    if (!key.size)
        first = end - 1; /* the others are too small for the screen */
    if (!image)
        return NULL;
    for (const uint8_t *t = RV_FIELD(image, ArtworkImage_thumbs, const uint8_t *); t;
         t = RV_FIELD(t, ArtworkThumb_next, const uint8_t *))
        for (const struct cover_source *s = first; s < end; s++) {
            if (RV_FIELD(t, ArtworkThumb_format, u32) != s->format ||
                RV_FIELD(t, ArtworkThumb_size, u32) < (u32)s->height * s->row_bytes)
                continue;
            int rank = found ? whole_item(t) - whole_item(found) : 1;
            if (rank > 0 || (!rank && closer(s->height, (*source)->height, key.size))) {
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

/* A part of a side from `from` up to `to`, all of it when that is no part. The scaler
 * needs two pixels. */
static void range(int from, int to, u32 side, u32 *start, u32 *length)
{
    if (from < 0)
        from = 0;
    if (to > (int)side)
        to = (int)side;
    int part = to - from > 1;
    *start = part ? (u32)from : 0;
    *length = part ? (u32)(to - from) : side;
}

int cover_find(void *browser, struct cover_key key, struct cover_job *job)
{
    if (key.kind == COVER_CONTACT) {
        if (job)
            job->size = key.size;
        return cover_contact_find(key.id, job);
    }
    void *database = database_of(browser, key);
    const struct cover_source *source = NULL;
    const uint8_t *thumb = thumbnail(database, key, &source);
    if (!thumb || !job)
        return thumb != NULL;
    u32 left = 0, top = 0, width = source->width, rows = source->height;
    if (key.kind == COVER_PHOTO) { /* without the bars beside or above it */
        range(RV_FIELD(thumb, ArtworkThumb_left, int16_t),
              RV_FIELD(thumb, ArtworkThumb_right, int16_t), source->width, &left, &width);
        range(RV_FIELD(thumb, ArtworkThumb_top, int16_t),
              RV_FIELD(thumb, ArtworkThumb_bottom, int16_t), source->height, &top, &rows);
    }
    if (key.size) { /* the square in the middle */
        u32 side = width < rows ? width : rows;
        left += (width - side) / 2;
        top += (rows - side) / 2;
        width = rows = side;
    }
    job->size = key.size;
    job->row_bytes = source->row_bytes;
    job->left = (uint16_t)left;
    job->width = (uint16_t)width;
    job->rows = (uint16_t)rows;
    job->offset = RV_FIELD(thumb, ArtworkThumb_offset, u32) + top * source->row_bytes;
    return file_path(thumb, database, &job->path);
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

/* A row of a whole photo, in the middle of black. */
static void copy_row(const struct cover_job *job, u32 y, const uint16_t *pixels)
{
    uint16_t *out = job->out + (y + (PHOTO_HEIGHT - job->rows) / 2u) * PHOTO_WIDTH +
                    (PHOTO_WIDTH - job->width) / 2u;
    for (u32 x = 0; x < job->width; x++)
        out[x] = pixels[x];
}

/* On the file task. */
int cover_load(void *arg)
{
    struct cover_job *job = arg;
    void *file;
    if (job->text)
        return cover_contact_load(job);
    if (osos_file_open_status(&job->path, 0, &file))
        return NOT_FOUND;
    if (job->size)
        area_init(&job->area, job->out, (job->size + 1) & ~1u, job->width, job->size);
    int e = osos_file_seek(file, job->offset, 0);
    for (u32 y = 0; !e && y < job->rows;) {
        u32 rows = COVER_STRIP_BYTES / job->row_bytes, got = 0;
        if (rows > job->rows - y)
            rows = job->rows - y;
        e = osos_file_read(file, job->strip, rows * job->row_bytes, &got) ||
            got != rows * job->row_bytes;
        for (u32 i = 0; !e && i < rows; i++) {
            const uint16_t *pixels =
                (const uint16_t *)(job->strip + i * job->row_bytes) + job->left;
            if (job->size)
                area_row(&job->area, pixels);
            else
                copy_row(job, y + i, pixels);
        }
        y += rows;
    }
    osos_file_close(file);
    return e ? NOT_FOUND : OK;
}
