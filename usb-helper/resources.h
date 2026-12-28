/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef REPRISE_RESOURCES_H
#define REPRISE_RESOURCES_H
#include <stdint.h>

/* Apple's OS loads its fonts from the resource image on the firmware partition
 * and crashes at every start without it. */
enum resources_state {
    RESOURCES_FOUND,
    RESOURCES_MISSING,
    /* A read failed, so the disk may still hold the image. */
    RESOURCES_UNREADABLE,
};

/* Reads one 512-byte sector. Returns 0 on success. */
typedef int (*resources_read)(uint32_t lba, uint8_t *out);

/* `sector` is a 512-byte work buffer the disk driver can read into. */
enum resources_state resources_find(resources_read read, uint64_t sectors,
                                    uint8_t *sector);
#endif
