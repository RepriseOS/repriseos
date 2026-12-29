/* SPDX-License-Identifier: GPL-3.0-only */

/* An item in an extension's own storage and its texts. */

#include "queue_test.h"
#include "rv_media.h"
#include <stdio.h>

int MediaItem_IsValid(struct MediaItem *item)
{
    return RV_FIELD(item, MediaItem_record, void *) != NULL;
}

int main(void)
{
    struct rv_media_item item, copy;
    char text[16];
    model = model_new(64, 1);
    memset(&item, 0xa5, sizeof item);
    MediaItem_InitFromRecord(rv_media_item(&item), model->records[42], 0);
    copy = item;
    REQUIRE(rv_media_item_same(&item, &copy));
    REQUIRE(rv_media_item_text(&copy, RV_MEDIA_TEXT_TITLE, text, sizeof text) == 7);
    REQUIRE(!strcmp(text, "song 42"));
    REQUIRE(rv_media_item_text(&item, RV_MEDIA_TEXT_ARTIST, text, 5) == 4);
    REQUIRE(!strcmp(text, "arti"));

    /* No room, no such text, no item. */
    text[0] = 'x';
    REQUIRE(!rv_media_item_text(&item, RV_MEDIA_TEXT_TITLE, text, 0) && text[0] == 'x');
    REQUIRE(!rv_media_item_text(&item, (enum rv_media_text)99, text, sizeof text));
    REQUIRE(!text[0]);
    MediaItem_InitFromRecord(rv_media_item(&item), NULL, 0);
    text[0] = 'x';
    REQUIRE(!rv_media_item_text(&item, RV_MEDIA_TEXT_TITLE, text, sizeof text));
    REQUIRE(!text[0]);
    model_free(model);
    puts("items: passed");
    return 0;
}
