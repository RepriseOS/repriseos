/* SPDX-License-Identifier: GPL-3.0-only */

/* The photos of the iPod, for an album list, a grid and a picture on the whole screen: the
 * library `covers` (API 3.0).
 *
 * Albums and photos have positions from 0. Album 0 has all photos, the others follow in
 * the order of Apple's list. The positions change with the event `library`. The calls run
 * on the UI task.
 *
 * RV_NOT_READY while the library loads and while a computer uses the disk. A canvas that
 * gets it in its draw callback draws again when the photos are there. */

#ifndef RV_PHOTOS_H
#define RV_PHOTOS_H
#include "rv_api.h"

/* How many albums the iPod has, the one with all photos included. 0 for an iPod without
 * a photo library. */
int (rv_photo_album_count)(uint32_t *count);

struct rv_photo_album {
    uint32_t size;    /* sizeof(struct rv_photo_album), set it before the call */
    uint32_t photos;  /* how many it has, 0 for an empty one */
    const char *name; /* until the next rv_photo_album_get. "All Photos" in the iPod's
                       * language for album 0 */
};

/* One album. Read from 0 up to RV_NOT_FOUND. */
int (rv_photo_album_get)(uint32_t album, struct rv_photo_album *info);

/* The largest square of rv_photo_picture_get, in pixels. */
#define RV_PHOTO_SIDE_MAX 240
/* As `size`: the whole photo, 320 by 240 pixels with black beside or above it. */
#define RV_PHOTO_FULL 0

/* Photo `photo` of album `album` for rv_gfx_bitmap: the square in its middle as `size` by
 * `size` pixels, 1 to RV_PHOTO_SIDE_MAX, or RV_PHOTO_FULL. It works like rv_cover_get:
 * call it in the draw callback for each photo on screen. It never waits for the disk, and
 * the picture stays until the draw callback returns. Photos and covers share 384 KB.
 *
 * RV_OK: *bitmap is the photo. It is NULL with every other result.
 * RV_NOT_READY: it loads. The canvas draws again when that changes.
 * RV_NOT_FOUND: there is no such photo, or its picture cannot be read.
 * RV_NO_MEMORY: no room beside the other pictures of this draw, or on the heap. The canvas
 * does not draw again for it.
 * RV_BAD_CONTEXT: outside a draw callback of the extension.
 * RV_BAD_ARGUMENT: a wrong size. */
int (rv_photo_picture_get)(rv_extension_handle self, uint32_t album, uint32_t photo,
                           int size, const void **bitmap);

/* Opens Apple's slideshow of `album` above your canvas, which is on top, and starts it at
 * `photo`. With Shuffle on in the settings of Photos Apple starts at another one. The
 * settings of Photos also choose the time, the music, the transitions and TV Out.
 *
 * Menu goes back to the canvas. The slideshow stays on its last photo with Repeat off.
 * This call is part of the library `pages`.
 *
 * RV_NOT_FOUND: there is no such album or photo.
 * RV_NOT_READY: the library loads, a computer uses the disk, or the iPod is locked.
 * RV_CONFLICT: Apple's Photos is open below the canvas.
 * RV_BAD_CONTEXT: in a draw, `covered` or `uncovered` callback, or your canvas is not on
 * top.
 * RV_NO_MEMORY: Apple's screen did not open. */
int (rv_photo_slideshow_open)(rv_extension_handle self, uint32_t album, uint32_t photo);

#endif
