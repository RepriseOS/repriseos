/* SPDX-License-Identifier: GPL-3.0-only */

/* The albums of the iPod's photo database (rv_photo_album_*). Its first album holds all
 * photos. Library_LoadPhotoDatabase stores the database before it reads the file, so only
 * cover_browser tells whether the albums are there. */

#include "covers.h"
#include "albums.h"
#include "osos-2.0.5.h"
#include "rv_api.h"
#include "rv_photos.h"

/* The name of the last album. Destroy leaves a string empty and takes one of zeros too. */
static u32 text[NativeString_bytes / 4];

#define NAME ((struct NativeString *)text)

/* The albums are a list. A grid asks for the same one for each of its pictures. */
static struct {
    uint8_t *album;
    u32 index, loads;
} last;

static uint8_t *album_at(void *browser, u32 index)
{
    if (last.album && last.index == index && last.loads == rvx_artwork_loads)
        return last.album;
    last.album = photo_album(browser, index);
    last.index = index;
    last.loads = rvx_artwork_loads;
    return last.album;
}

u32 cover_photo_id(void *browser, u32 album, u32 photo)
{
    uint8_t *a = album_at(browser, album);
    const uint8_t *image = a ? NATIVE_CALL(PhotoAlbum_GetImageAt)(a, photo) : NULL;
    return image ? RV_FIELD(image, ArtworkImage_id, u32) : 0;
}

/* The core's exports (rvx-sdk/core.toml). */

int rv_photo_album_count(uint32_t *count)
{
    if (!count)
        return RV_BAD_ARGUMENT;
    *count = 0;
    void *browser = cover_browser();
    if (!browser) {
        cover_await();
        return RV_NOT_READY;
    }
    const uint8_t *database =
        RV_FIELD(browser, MediaBrowser_photo_databases, const uint8_t *);
    if (database)
        *count = RV_FIELD(database, ArtworkDatabase_album_count, u32);
    return RV_OK;
}

int rv_photo_album_get(uint32_t album, struct rv_photo_album *info)
{
    if (!info || info->size < sizeof *info)
        return RV_BAD_ARGUMENT;
    void *browser = cover_browser();
    if (!browser) {
        cover_await();
        return RV_NOT_READY;
    }
    uint8_t *a = album_at(browser, album);
    if (!a)
        return RV_NOT_FOUND;
    info->photos = RV_FIELD(a, PhotoAlbum_photo_count, u32);
    if (!album) {
        const char *all = (const char *)osos_ui_string(RES_Photos_All_Photos_Menu_String);
        info->name = all ? all : "";
        return RV_OK;
    }
    void *handle = a;
    NATIVE_CALL(NativeString_Destroy)(NAME);
    NATIVE_CALL(PhotoAlbum_GetName)(NAME, &handle);
    info->name = NATIVE_CALL(NativeString_GetUtf8)(NAME);
    return RV_OK;
}
