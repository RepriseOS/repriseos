/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "../../../core/runtime/ui/bitmaps.h"

struct decoder {
    uint8_t fill;
    unsigned loads, releases;
};

enum { ICON_BYTES = 28 + 80 * 121 };
static const uint32_t header[] = {8, 0x00080050, 0, 0, 121, 78, ICON_BYTES - 28};

static void *load(void *arg, const char *name, uint32_t *bytes)
{
    struct decoder *d = arg;
    d->loads++;
    if (!strcmp(name, "gone"))
        return NULL;
    *bytes = !strcmp(name, "wide") ? ICON_BYTES + 4 : ICON_BYTES;
    uint8_t *data = malloc(*bytes);
    assert(data);
    memset(data, d->fill, *bytes);
    memcpy(data, header, sizeof header);
    if (!strcmp(name, "bad_stride"))
        ((uint32_t *)data)[1] = 0x00080060;
    return data;
}

static void release(void *arg, void *data)
{
    ((struct decoder *)arg)->releases++;
    free(data);
}

int main(void)
{
    uint8_t icon[ICON_BYTES] = {0}, unchanged[ICON_BYTES] = {0};
    memcpy(icon, header, sizeof header);
    memcpy(unchanged, header, sizeof header);
    struct decoder d = {9, 0, 0};
    struct cached_bitmap c = {NULL, 3, "gone", unchanged, ICON_BYTES, &d};
    struct cached_bitmap b = {&c, 2, "wide", unchanged, ICON_BYTES, &d};
    struct cached_bitmap bad = {&b, 4, "bad_stride", unchanged, ICON_BYTES, &d};
    struct cached_bitmap a = {&bad, 1, "icon", icon, ICON_BYTES, &d};

    bitmaps_renew(&a, load, release);
    assert(d.loads == 4 && d.releases == 3);
    assert(a.data == icon && a.size == ICON_BYTES);
    assert(!memcmp(icon, header, sizeof header));
    assert(!memcmp(unchanged, header, sizeof header));
    for (size_t i = sizeof header; i < ICON_BYTES; i++)
        assert(icon[i] == 9 && unchanged[i] == 0);

    bitmaps_renew(NULL, load, release);
    assert(d.loads == 4);
    return 0;
}
