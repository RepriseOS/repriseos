# Photos

`rv_photos.h` reads the photo library a computer synced to the iPod: the albums of Photos and their pictures. It is the core library `covers`: import a call and the core loads the library with your extension. The calls run on the UI task.

| Call | |
|---|---|
| `rv_photo_album_count(&count)` | how many albums the iPod has |
| `rv_photo_album_get(album, &info)` | the name of an album and how many photos it has |
| `rv_photo_picture_get(self, album, photo, size, &bitmap)` | a photo as a picture for `rv_gfx_bitmap` |
| `rv_photo_slideshow_open(self, album, photo)` | Apple's slideshow above your canvas |

## Albums

Album 0 has all photos. The others follow in the order of Apple's list. An iPod without a photo library has 0 albums.

```c
#include "rv_photos.h"

/* in the draw callback */
struct rv_photo_album info = {.size = sizeof info};
for (uint32_t i = 0; rv_photo_album_get(i, &info) == RV_OK; i++)
    draw_row(i, info.name, info.photos);
```

- `name` stays until the next `rv_photo_album_get`. Album 0 is "All Photos" in the iPod's language.
- An album can have no photo.
- Albums and photos have positions from 0. The positions can change with the event [`library`](events.md). Count again then.
- The two calls read no disk.

`RV_NOT_READY` means that the library loads or a computer uses the disk. The event `library` does not come for the load at the start. A canvas that gets `RV_NOT_READY` in its draw callback draws again when the photos are there.

## Pictures

`rv_photo_picture_get` works like [`rv_cover_get`](media.md#covers). Call it in the draw callback for each photo on screen. The call never waits for the disk.

```c
const void *picture;
if (rv_photo_picture_get(self, album, photo, 64, &picture) == RV_OK)
    rv_gfx_bitmap(x, y, picture);
else
    draw_placeholder(x, y);
```

| `size` | Picture | Read from the disk |
|---|---|---|
| 1 to 64 | the square in the middle of the photo | 8 KB |
| 65 to 240 | the same | up to 154 KB |
| `RV_PHOTO_FULL` | the whole photo, 320 by 240 pixels, with black beside or above it | up to 154 KB |

- A grid of 64 pixel squares loads fastest.
- The core loads the photos of the latest draw first. It does not load a photo that has left the screen.
- The pictures of one draw have 384 KB together, with the covers. A square of 64 pixels takes 8 KB, a whole photo 150 KB.
- Two whole photos fit. Ask for the photo on screen first, then for the next one.
- Ask for the same photo with 64 pixels before the whole one. It loads first. Draw it until the whole one is there.
- The picture stays until the draw callback returns. Do not keep the pointer.
- The core frees photos when it frees [covers](media.md#covers).

| Returns | When |
|---|---|
| `RV_OK` | `bitmap` is the photo |
| `RV_NOT_READY` | it loads, or the library is not there. The canvas draws again |
| `RV_NOT_FOUND` | there is no such photo, or its picture cannot be read |
| `RV_NO_MEMORY` | no room beside the other pictures of this draw, or on the heap. The canvas does not draw again for it |
| `RV_BAD_CONTEXT` | outside a draw callback of the extension |
| `RV_BAD_ARGUMENT` | a wrong size |

`bitmap` is NULL with every result other than `RV_OK`.

A library can lack the large picture of a photo. `RV_PHOTO_FULL` then returns `RV_NOT_FOUND`.

## Slideshow

`rv_photo_slideshow_open` starts Apple's slideshow of an album at one of its photos. Call it from the `input` callback of your canvas.

```c
if (input->kind == RV_INPUT_KIND_RELEASE && input->button == RV_BUTTON_PLAY)
    rv_photo_slideshow_open(self, album, photo);
```

- Menu goes back to your canvas.
- From the page that asks for a video cable, Menu can show the TV question first.
- The settings of Photos choose the time per slide, the music, the transitions and TV Out. `rv_stock_screen_open(self, RV_PHOTOS_SETTINGS)` opens them.
- With TV Out set to Ask, Apple's question comes first.
- With Shuffle Photos on, Apple picks the first photo.
- With Repeat off, the last photo stays until Menu.
- `rv_media_library_reload` returns `RV_NOT_READY` during the slideshow.

| Returns | When |
|---|---|
| `RV_OK` | the slideshow or its question is open |
| `RV_NOT_FOUND` | there is no such album or photo |
| `RV_NOT_READY` | the library loads, a computer uses the disk, or the iPod is locked |
| `RV_CONFLICT` | Apple's Photos is open below your canvas |
| `RV_BAD_CONTEXT` | in a draw, `covered` or `uncovered` callback, or your canvas is not on top |
| `RV_NO_MEMORY` | Apple's screen did not open |

The call is part of the core library `pages`. [`RV_STOCK_SCREEN_PHOTOS`](interface.md#replacing-apples-screens) puts your list of albums in place of Apple's.
