/* SPDX-License-Identifier: GPL-3.0-only */
/* Apple's databases and the albums of the photo database. */
#pragma once
#include "runtime/internal.h"
#include "osos-2.0.5.h"
#include "rv_api.h"

/* Apple's databases, NULL while they load and in disk mode. */
static inline void *media_browser(void)
{
    const uint8_t *app = *(const uint8_t *const *)ADDR_App;
    void *browser = app && app[App_disk_mode_state] == DiskModeState_Idle
                        ? RV_FIELD(app, App_browser, void *)
                        : NULL;
    /* Library_LoadDatabases fills it last, behind the artwork and the photos. A library
     * without artwork has no ArtworkDB then. */
    return browser && RV_FIELD(browser, MediaBrowser_library, void *) ? browser : NULL;
}

/* Album 0 holds all photos. */
static inline uint8_t *photo_album(void *browser, u32 index)
{
    uint8_t *database = RV_FIELD(browser, MediaBrowser_photo_databases, uint8_t *);
    if (!database || index >= RV_FIELD(database, ArtworkDatabase_album_count, u32))
        return NULL;
    uint8_t *album = RV_FIELD(database, ArtworkDatabase_first_album, uint8_t *);
    while (album && index--)
        album = RV_FIELD(album, PhotoAlbum_next, uint8_t *);
    return album;
}
