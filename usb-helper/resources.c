/* SPDX-License-Identifier: GPL-3.0-only */
/* Looks for the resource image where Apple's OS looks for it: in the image
 * directory of the first partition of type 0 or 0x3f. Without one, it is the
 * Apple_MDFW partition of an Apple Partition Map. */
#include <stdbool.h>
#include <string.h>
#include "resources.h"
#include "layout.h"

#define SECTOR 512u
/* Partition tables count in blocks of 1 to 8 sectors. */
#define MAX_BLOCK_SECTORS 8u
#define MAP_ENTRIES 64u

/* The volume header, 0x100 bytes into the partition. The directory is one block
 * after the offset it holds. */
#define VOLUME_HEADER 0x100u
#define DIRECTORY_OFFSET (VOLUME_HEADER + 4)
#define DIRECTORY_ENTRIES 12u
#define ENTRY_BYTES 40u

struct search {
    resources_read read;
    uint64_t sectors;
    uint8_t *sector;
    bool failed;
};

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static bool load(struct search *s, uint64_t lba)
{
    if (lba >= s->sectors || lba > UINT32_MAX)
        return false;
    if (s->read((uint32_t)lba, s->sector)) {
        s->failed = true;
        return false;
    }
    return true;
}

static bool directory_has_resources(struct search *s, uint64_t start, unsigned block)
{
    const uint8_t *p = s->sector;
    if (!load(s, start) || memcmp(p + VOLUME_HEADER, "]ih[", 4))
        return false;
    uint32_t offset = le32(p + DIRECTORY_OFFSET);
    if (offset % (block * SECTOR) || !load(s, start + offset / SECTOR + block))
        return false;
    for (unsigned i = 0; i < DIRECTORY_ENTRIES; ++i, p += ENTRY_BYTES) {
        if (memcmp(p, "!ATA", 4) && memcmp(p, "DNAN", 4))
            return false;
        /* Names are stored reversed. The half-word after it is 0 for "rsrc". */
        if (!memcmp(p + 4, "crsr\0\0", 6))
            return le32(p + 16) != 0;
    }
    return false;
}

static bool is_firmware_name(const uint8_t *name)
{
    static const char wanted[] = "apple_mdfw";
    for (unsigned i = 0; i < sizeof(wanted); ++i) {
        uint8_t c = name[i];
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
        if (c != (uint8_t)wanted[i])
            return false;
    }
    return true;
}

static bool map_has_resources(struct search *s, unsigned block)
{
    const uint8_t *p = s->sector;
    uint32_t entries = 1;
    for (uint32_t i = 1; i <= entries && i <= MAP_ENTRIES; ++i) {
        if (!load(s, (uint64_t)i * block) || p[0] != 'P' || p[1] != 'M')
            return false;
        if (i == 1)
            entries = be32(p + 4);
        if (is_firmware_name(p + 48))
            return directory_has_resources(s, (uint64_t)be32(p + 8) * block, block);
    }
    return false;
}

enum resources_state resources_find(resources_read read, uint64_t sectors,
                                    uint8_t *sector)
{
    struct search s = {read, sectors, sector, false};
    if (!load(&s, 0))
        return RESOURCES_UNREADABLE;
    bool partition = false, map = sector[0] == 'E' && sector[1] == 'R';
    uint32_t start = 0;
    if (sector[510] == 0x55 && sector[511] == 0xaa)
        for (unsigned i = 0; i < 4 && !partition; ++i) {
            const uint8_t *entry = sector + 446 + i * 16;
            /* Apple's OS takes an empty entry too, and then finds no header. */
            if (entry[4] == 0 || entry[4] == 0x3f) {
                partition = true;
                start = le32(entry + 8);
            }
        }
    for (unsigned block = 1; block <= MAX_BLOCK_SECTORS; block *= 2)
        if (partition ? directory_has_resources(&s, (uint64_t)start * block, block) :
                        map && map_has_resources(&s, block))
            return RESOURCES_FOUND;
    return s.failed ? RESOURCES_UNREADABLE : RESOURCES_MISSING;
}
