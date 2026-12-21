/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "../../../payload/rvx/bitmaps.h"

struct decoder {
    uint8_t fill;
    unsigned loads, releases;
};

/* "icon" decodes again at its size, "wide" at another size, "gone" fails. */
static void *load(void *arg, const char *name, uint32_t *bytes)
{
    struct decoder *d = arg;
    d->loads++;
    if (!strcmp(name, "gone"))
        return NULL;
    *bytes = !strcmp(name, "wide") ? 8 : 4;
    uint8_t *data = malloc(*bytes);
    assert(data);
    memset(data, d->fill, *bytes);
    return data;
}

static void release(void *arg, void *data)
{
    ((struct decoder *)arg)->releases++;
    free(data);
}

int main(void)
{
    uint8_t icon[4] = {1, 1, 1, 1}, wide[4] = {2, 2, 2, 2}, gone[4] = {3, 3, 3, 3};
    struct cached_bitmap c = {NULL, 3, "gone", gone, 4};
    struct cached_bitmap b = {&c, 2, "wide", wide, 4};
    struct cached_bitmap a = {&b, 1, "icon", icon, 4};
    struct decoder d = {9, 0, 0};

    bitmaps_renew(&a, load, release, &d);
    assert(d.loads == 3 && d.releases == 2);
    /* The buffer a view holds keeps its address and takes the new pixels. */
    assert(a.data == icon && a.size == 4);
    for (int i = 0; i < 4; i++)
        assert(icon[i] == 9 && wide[i] == 2 && gone[i] == 3);

    bitmaps_renew(NULL, load, release, &d);
    assert(d.loads == 3);
    return 0;
}
