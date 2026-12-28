/* SPDX-License-Identifier: GPL-3.0-only */
/* Which thumbnail of a cover is read, the path of its file and the read. */
#include <assert.h>
#include <string.h>
#define _Static_assert(...)
#include "../../../core/runtime/libraries/covers/covers.h"
#include "../../../rvx-sdk/osos-2.0.5.h"
#include "../../../rvx-sdk/rv_api.h"
#undef _Static_assert

/* Apple's structs hold 32-bit pointers. Here each word takes twice its room. */
#undef RV_FIELD
#define RV_FIELD(base, offset, type)                                                   \
    (*(type *)(void *)((uint8_t *)(uintptr_t)(base) + 2 * (offset)))
#undef NATIVE_CALL
#define NATIVE_CALL(name) native_##name
static void *app_pointer;
#undef ADDR_App
#define ADDR_App ((uintptr_t)&app_pointer)

enum { ROOM = 0x2000 };

static _Alignas(8) uint8_t app_data[ROOM], browser[ROOM], database[ROOM], image[128],
    thumbs[8][128];
static int readers, names_there = 1;
static uint16_t name[64];
static u32 name_bytes;

static void *native_ArtworkDatabase_FindById(void *db, uint32_t id)
{
    assert(db == database);
    return id == 77 ? image : NULL;
}

static void *native_ArtworkThumb_GetNameCache(void *thumb)
{
    (void)thumb;
    return names_there ? name : NULL;
}

static int native_StringCache_AcquireReadAccess(void *cache)
{
    readers++;
    return cache != name;
}

static int native_StringCache_ReleaseReadAccess(void *cache)
{
    readers--;
    return cache != name;
}

static int native_StringCache_GetTokenView(void *cache, uint32_t token, void **data,
                                           uint32_t *bytes)
{
    assert(cache == name && readers == 1);
    *data = name;
    *bytes = name_bytes;
    return token == 5 ? 0 : -50;
}

static uint32_t native_Clock_GetMicroseconds(void)
{
    return 0;
}

int rvx_bmap_whole(const void *bmap)
{
    return bmap != NULL;
}

/* The file: each pixel is its place in the thumbnail. */
static int opened, exists = 1;
static u32 at, start, end = 1u << 30;

static int file_open(const struct osos_path *path, int write, void **file)
{
    assert(!write && path->text[0] == '\\');
    if (!exists)
        return -43;
    opened++;
    *file = &at;
    return 0;
}

static int file_seek(void *file, uint64_t offset, int origin)
{
    assert(file == &at && !origin);
    at = start = (u32)offset;
    return 0;
}

static int file_read(void *file, void *data, uint32_t bytes, uint32_t *got)
{
    assert(file == &at && bytes <= COVER_STRIP_BYTES);
    *got = at + bytes <= end ? bytes : end - at;
    for (u32 i = 0; i < *got / 2; i++)
        ((uint16_t *)data)[i] = (uint16_t)((at - start) / 2 + i);
    at += *got;
    return 0;
}

static void file_close(void *file)
{
    assert(file == &at);
    opened--;
}

#define osos_file_open_status file_open
#define osos_file_seek file_seek
#define osos_file_read file_read
#define osos_file_close file_close
#define osos_ui_bitmap(id) ((uintptr_t)0 * (id))
#include "../../../core/runtime/libraries/covers/apple.c"

static struct cover_job job;
static uint16_t out[240 * 240];

static void thumb(int i, u32 format, u32 bytes, u32 time)
{
    RV_FIELD(thumbs[i], ArtworkThumb_format, u32) = format;
    RV_FIELD(thumbs[i], ArtworkThumb_size, u32) = bytes;
    RV_FIELD(thumbs[i], ArtworkThumb_offset, u32) = 1000u * (u32)(i + 1);
    RV_FIELD(thumbs[i], ArtworkThumb_file, u32) = 5;
    RV_FIELD(thumbs[i], ArtworkThumb_dimensions, u32) = time;
    RV_FIELD(thumbs[i], ArtworkThumb_next, void *) = NULL;
    if (i)
        RV_FIELD(thumbs[i - 1], ArtworkThumb_next, void *) = thumbs[i];
    else
        RV_FIELD(image, ArtworkImage_thumbs, void *) = thumbs[0];
}

static void named(const char *text)
{
    name_bytes = 0;
    for (; *text; text++, name_bytes += 2)
        name[name_bytes / 2] = (uint8_t)*text;
}

/* The side of the thumbnail for `size`, 0 for none. */
static u32 side_for(u32 size)
{
    job.source = NULL;
    return cover_find(browser, 77, size, &job) ? job.source->side : 0;
}

int main(void)
{
    assert(!cover_browser());
    app_pointer = app_data;
    app_data[App_disk_mode_state] = DiskModeState_Idle;
    assert(!cover_browser());
    RV_FIELD(app_data, App_browser, void *) = browser;
    assert(!cover_browser());
    RV_FIELD(browser, MediaBrowser_library, void *) = database;
    assert(cover_browser() == browser);
    app_data[App_disk_mode_state] = DiskModeState_Reloading;
    assert(!cover_browser());

    assert(!cover_find(browser, 77, 55, NULL)); /* a library without artwork */
    RV_FIELD(browser, MediaBrowser_artwork_database, void *) = database;
    struct osos_path *base = (void *)(database + ArtworkDatabase_base_path);
    base->volume = 0;
    strcpy(base->text, "\\iPod_Control\\Artwork");
    named(":F1055_1.ithmb");
    assert(!cover_find(browser, 77, 55, NULL)); /* no thumbnail */
    assert(!cover_find(browser, 78, 55, NULL));

    /* The smallest that is large enough, else the largest. */
    thumb(0, ArtworkFormatId_1060, 204800, 0);
    thumb(1, ArtworkFormatId_1055, 32768, 0);
    thumb(2, ArtworkFormatId_1061, 6160, 0);
    thumb(3, ArtworkFormatId_1016, 99999, 0);
    assert(side_for(1) == 55 && side_for(55) == 55 && job.offset == 3000);
    assert(!strcmp(job.path.text, "\\iPod_Control\\Artwork\\F1055_1.ithmb"));
    assert(side_for(56) == 128 && side_for(128) == 128 && job.offset == 2000);
    assert(side_for(129) == 320 && side_for(240) == 320 && job.offset == 1000);
    thumb(0, ArtworkFormatId_1061, 6160, 0);
    thumb(1, ArtworkFormatId_1068, 32768, 0xffffffff);
    assert(side_for(240) == 128 && side_for(20) == 55);
    thumb(1, ArtworkFormatId_1068, 32766, 0); /* too short */
    assert(side_for(240) == 55);

    /* The picture of the whole item before those of chapters, and the first of two. */
    thumb(0, ArtworkFormatId_1055, 32768, 5000);
    thumb(1, ArtworkFormatId_1055, 32768, 0);
    thumb(2, ArtworkFormatId_1055, 32768, 0);
    thumb(3, ArtworkFormatId_1060, 204800, 5000);
    assert(side_for(240) == 128 && job.offset == 2000);
    thumb(0, ArtworkFormatId_1055, 32768, 5000);
    thumb(1, ArtworkFormatId_1060, 204800, 9000);
    assert(side_for(240) == 320 && side_for(100) == 128);

    /* Names without a path. */
    RV_FIELD(thumbs[0], ArtworkThumb_file, u32) = 0;
    assert(cover_find(browser, 77, 100, NULL) && !side_for(100));
    RV_FIELD(thumbs[0], ArtworkThumb_file, u32) = 6;
    assert(!side_for(100));
    RV_FIELD(thumbs[0], ArtworkThumb_file, u32) = 5;
    names_there = 0;
    assert(!side_for(100));
    names_there = 1;
    named(":F\x80.ithmb");
    assert(!side_for(100));
    named(":dir:F1055_1.ithmb");
    memset(base->text, 'x', sizeof base->text);
    assert(!side_for(100));
    base->text[240] = 0;
    assert(!side_for(100));
    strcpy(base->text, "\\Photos");
    assert(side_for(100) && !strcmp(job.path.text, "\\Photos\\dir\\F1055_1.ithmb"));
    assert(!readers);

    /* Read at its own size: the pixels of the file without the padding of a row. */
    thumb(0, ArtworkFormatId_1061, 6160, 0);
    assert(side_for(55) == 55);
    job.out = out;
    assert(cover_load(&job) == OK && !opened);
    assert(at == 1000 + 55 * 112);
    for (u32 y = 0; y < 55; y++)
        for (u32 x = 0; x < 55; x++)
            assert(out[y * 56 + x] == y * 56 + x);
    thumb(0, ArtworkFormatId_1060, 204800, 0);
    assert(side_for(240) == 320 && cover_load(&job) == OK);
    assert(at == 1000 + 204800);
    end = 100000;
    assert(cover_load(&job) == NOT_FOUND && !opened);
    exists = 0;
    assert(cover_load(&job) == NOT_FOUND && !opened);
    return 0;
}
