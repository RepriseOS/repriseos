/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdint.h>
#include "../../../payload/native/bindings.h"

#define CFW_PATCH_H
#define PATCH_ARM
#undef OSOS_FAT_LOOKUP_FROM_SECTOR
#undef OSOS_FAT_RELEASE_DIRECTORY
#undef OSOS_FAT_INVALIDATE_VOLUME
#undef OSOS_MEDIA_DATABASE_RELOAD
#define OSOS_FAT_LOOKUP_FROM_SECTOR lookup_child
#define OSOS_FAT_RELEASE_DIRECTORY release_child
#define OSOS_FAT_INVALIDATE_VOLUME unmount
#define OSOS_MEDIA_DATABASE_RELOAD reload

struct directory_ref;
static struct directory_ref *lookup_child(void *, struct directory_ref *, const char *,
                                          void *, unsigned, uint32_t);
static void release_child(struct directory_ref *);
static void unmount(void *);
static int reload(void *);

#include "../../../payload/reprise_directory.c"

static struct fat_entry entry = {
    .attributes = 0x10, .long_slots = 1, .long_sector = 91};
static struct directory_ref child = {.entry = &entry, .sector = 127, .slot = 0};
static struct directory_ref parent = {.volume = &entry, .root = 1};
static unsigned full, seeded, released, locked;
static uint32_t seeded_from;
static int absent, change_during_search;

uint32_t cfw_rvx_lock(void)
{
    assert(!locked);
    locked = 1;
    return 0;
}

void cfw_rvx_unlock(uint32_t state)
{
    assert(locked && state == 0);
    locked = 0;
}

static struct directory_ref *lookup_child(void *cursor, struct directory_ref *directory,
                                          const char *name, void *work, unsigned mode,
                                          uint32_t start)
{
    assert(!locked && !cursor && directory && name && !work && !mode);
    if (start == UINT32_MAX)
        full++;
    else {
        seeded_from = start;
        seeded++;
    }
    if (change_during_search) {
        begin_change();
        end_change();
        change_during_search = 0;
    }
    return absent ? NULL : &child;
}

static struct directory_ref *find_name(const char *name)
{
    return cfw_reprise_lookup(NULL, &parent, name, NULL, 0);
}

static void release_child(struct directory_ref *ref)
{
    assert(!locked && ref == &child);
    released++;
}

static void unmount(void *volume)
{
    assert(volume == parent.volume && changes_in_progress && !reprise.volume);
    assert(find_name("Reprise") == &child && !reprise.volume);
}

static int reload(void *database)
{
    unmount(database);
    return 7;
}

int main(void)
{
    assert(find_name("Reprise") == &child);
    assert(find_name("REPRISE") == &child && seeded == 1 && full == 1);
    find_name("RepriseBackup");
    parent.root = 0;
    find_name("Reprise");
    parent.root = 1;
    assert(seeded == 1 && full == 3);

    child.slot++;
    assert(find_name("reprise") == &child && released == 1 && full == 4);
    change_during_search = 1;
    assert(find_name("reprise") == &child && released == 2 && !reprise.volume);
    find_name("Reprise");
    assert(reprise.volume == parent.volume && reprise.start == 91);

    /* A moved entry fails the check after the seeded scan; a full scan finds it again. */
    entry.long_sector = 401;
    child.sector = 402;
    seeded_from = 0;
    find_name("Reprise");
    assert(seeded_from == 91 && released == 3 && reprise.start == 401);
    cfw_reprise_invalidate_volume(parent.volume);
    assert(!reprise.volume);
    find_name("Reprise");
    assert(cfw_reprise_reload_database(parent.volume) == 7 && !reprise.volume);

    absent = 1;
    assert(!find_name("Reprise") && !reprise.volume);
    absent = 0;
    entry.attributes = 0;
    assert(find_name("Reprise") && !reprise.volume);
    return 0;
}
