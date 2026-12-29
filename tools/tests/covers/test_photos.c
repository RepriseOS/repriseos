/* SPDX-License-Identifier: GPL-3.0-only */
/* The albums of the photo database: positions, counts and names. */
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
#define osos_ui_string(id) ((id) == RES_Photos_All_Photos_Menu_String ? all_photos : NULL)

static const char *all_photos = "Alle Fotos";
static _Alignas(8) uint8_t browser[0x2000], database[128], albums[3][128], images[4][64];
static const char *const names[] = {"Photo Library", "Caf\xc3\xa9", ""};
static const char *name = "";
static int steps, awaits, open_gate = 1;
volatile u32 rvx_artwork_loads;

static void native_NativeString_Destroy(struct NativeString *string)
{
    assert(string);
    name = "";
}

static void native_PhotoAlbum_GetName(struct NativeString *out, void *const *album)
{
    assert(out && !*name); /* it writes over what the string has */
    name = names[((uint8_t *)*album - albums[0]) / (int)sizeof albums[0]];
}

static const char *native_NativeString_GetUtf8(const struct NativeString *string)
{
    assert(string);
    return name;
}

static void *native_PhotoAlbum_GetImageAt(void *album, uint32_t index)
{
    steps++;
    return index < RV_FIELD(album, PhotoAlbum_photo_count, u32) ? images[index] : NULL;
}

void *cover_browser(void)
{
    return open_gate ? browser : NULL;
}

void cover_await(void)
{
    awaits++;
}

#include "../../../core/runtime/libraries/covers/photos.c"

int main(void)
{
    struct rv_photo_album info = {.size = sizeof info};
    uint32_t count = 9;
    assert(rv_photo_album_count(NULL) == RV_BAD_ARGUMENT);
    assert(rv_photo_album_get(0, NULL) == RV_BAD_ARGUMENT);
    info.size--;
    assert(rv_photo_album_get(0, &info) == RV_BAD_ARGUMENT);
    info.size++;

    /* While the library loads the database can be there already. */
    RV_FIELD(browser, MediaBrowser_photo_databases, void *) = database;
    RV_FIELD(database, ArtworkDatabase_album_count, u32) = 3;
    open_gate = 0;
    assert(rv_photo_album_count(&count) == RV_NOT_READY && !count && awaits == 1);
    assert(rv_photo_album_get(0, &info) == RV_NOT_READY && awaits == 2);
    open_gate = 1;

    /* No photos: no database, or one without an album. */
    RV_FIELD(browser, MediaBrowser_photo_databases, void *) = NULL;
    count = 9;
    assert(rv_photo_album_count(&count) == RV_OK && !count);
    assert(rv_photo_album_get(0, &info) == RV_NOT_FOUND);
    assert(!cover_photo_id(browser, 0, 0));
    RV_FIELD(browser, MediaBrowser_photo_databases, void *) = database;
    RV_FIELD(database, ArtworkDatabase_album_count, u32) = 0;
    assert(rv_photo_album_count(&count) == RV_OK && !count);
    assert(rv_photo_album_get(0, &info) == RV_NOT_FOUND);

    RV_FIELD(database, ArtworkDatabase_album_count, u32) = 3;
    RV_FIELD(database, ArtworkDatabase_first_album, void *) = albums[0];
    RV_FIELD(albums[0], PhotoAlbum_next, void *) = albums[1];
    RV_FIELD(albums[1], PhotoAlbum_next, void *) = albums[2];
    RV_FIELD(albums[0], PhotoAlbum_photo_count, u32) = 4;
    RV_FIELD(albums[1], PhotoAlbum_photo_count, u32) = 2;
    for (u32 i = 0; i < 4; i++)
        RV_FIELD(images[i], ArtworkImage_id, u32) = 100 + i;
    assert(rv_photo_album_count(&count) == RV_OK && count == 3);
    assert(rv_photo_album_get(0, &info) == RV_OK && info.photos == 4);
    assert(!strcmp(info.name, "Alle Fotos"));
    assert(rv_photo_album_get(1, &info) == RV_OK && info.photos == 2);
    assert(!strcmp(info.name, "Caf\xc3\xa9"));
    assert(rv_photo_album_get(2, &info) == RV_OK && !info.photos && !*info.name);
    assert(rv_photo_album_get(3, &info) == RV_NOT_FOUND);
    all_photos = NULL;
    assert(rv_photo_album_get(0, &info) == RV_OK && !*info.name);

    assert(cover_photo_id(browser, 0, 3) == 103 && cover_photo_id(browser, 1, 1) == 101);
    assert(!cover_photo_id(browser, 1, 2) && !cover_photo_id(browser, 2, 0));
    assert(!cover_photo_id(browser, 3, 0));

    /* Another library: the album from before is not used again. */
    assert(cover_photo_id(browser, 1, 0) == 100);
    RV_FIELD(albums[0], PhotoAlbum_next, void *) = albums[2];
    rvx_artwork_loads++;
    assert(!cover_photo_id(browser, 1, 0));
    /* A count above the albums there are. */
    assert(!cover_photo_id(browser, 2, 0));
    return 0;
}
