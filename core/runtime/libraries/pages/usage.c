/* SPDX-License-Identifier: GPL-3.0-only */

/* What fills the disk (rv_disk_usage_get). Apple adds the sizes up as it loads the
 * library. */

#include "page.h"

int rv_disk_usage_get(struct rv_disk_usage *usage)
{
    if (!usage || usage->size < sizeof *usage)
        return RV_BAD_ARGUMENT;
    void *browser = rvx_ready() && !pages_busy()
                        ? RV_FIELD(*(void **)ADDR_App, App_browser, void *)
                        : NULL;
    if (!browser || !RV_FIELD(browser, MediaBrowser_preferences, void *))
        return RV_NOT_READY;
    struct rv_disk_usage u = {
        .size = usage->size,
        .total = NATIVE_CALL(Disk_GetTotalBytes)(),
        .free = NATIVE_CALL(Disk_GetCachedFreeBytes)(),
        .audio = NATIVE_CALL(Library_GetAudioBytes)(browser),
        .video = NATIVE_CALL(Library_GetVideoBytes)(browser),
        .photos = NATIVE_CALL(Library_GetPhotoBytes)(browser),
    };
    uint64_t named = u.free + u.audio + u.video + u.photos;
    u.other = u.total > named ? u.total - named : 0;
    *usage = u;
    return RV_OK;
}
