/* SPDX-License-Identifier: GPL-3.0-only */
#include <stddef.h>
#include <stdint.h>

#include "../rvx-sdk/osos-2.0.5.h"
#include "patch.h"

struct fat_entry {
    uint8_t short_name[11];
    uint8_t attributes;
    uint8_t unused[52];
    uint32_t long_slots, last_slot, checksum, long_sector;
};

struct directory_ref {
    void *volume;
    struct fat_entry *entry;
    uint32_t first_sector, sector, slot, root;
};

struct position {
    void *volume;
    uint32_t start, sector, slot;
};

static const char *const root_names[] = {
    "reprise", "music", "tv shows", "playlists", "ipod_control",
};
#define ROOT_COUNT (sizeof root_names / sizeof root_names[0])
static struct position roots[ROOT_COUNT];
static uint32_t generation, changes_in_progress;
extern uint32_t cfw_rvx_lock(void);
extern void cfw_rvx_unlock(uint32_t);

_Static_assert(offsetof(struct fat_entry, long_slots) == 64,
               "FAT LFN descriptor offset");
_Static_assert(offsetof(struct fat_entry, long_sector) == 76, "FAT LFN sector offset");

typedef struct directory_ref *(*lookup_fn)(void *, struct directory_ref *, const char *,
                                           void *, unsigned, uint32_t);
typedef void (*release_fn)(struct directory_ref *);

static struct position *root_slot(const char *name)
{
    if (!name)
        return NULL;
    for (unsigned i = 0; i < ROOT_COUNT; i++) {
        const char *wanted = root_names[i];
        unsigned j = 0;
        while (wanted[j]) {
            unsigned c = (unsigned char)name[j];
            if (c >= 'A' && c <= 'Z')
                c += 'a' - 'A';
            if (c != (unsigned)wanted[j])
                break;
            j++;
        }
        if (!wanted[j] && !name[j])
            return &roots[i];
    }
    return NULL;
}

static int is_directory(const struct directory_ref *ref)
{
    return ref && ref->entry && (ref->entry->attributes & 0x10);
}

/* The native matcher builds a fresh reference, including its long-name slots.
 * Each cached name fits in one LFN slot, possibly in the preceding sector. */
PATCH_ARM struct directory_ref *cfw_reprise_lookup(void *cursor,
                                                   struct directory_ref *parent,
                                                   const char *name, void *work,
                                                   unsigned mode)
{
    lookup_fn lookup = (lookup_fn)ADDR_Fat_LookupName;
    struct position *slot = NULL;
    if (!cursor && parent && parent->root)
        slot = root_slot(name);
    if (!slot)
        return lookup(cursor, parent, name, work, mode, UINT32_MAX);

    uint32_t irq = cfw_rvx_lock();
    struct position saved = *slot;
    uint32_t epoch = generation;
    cfw_rvx_unlock(irq);

    if (saved.start && saved.volume == parent->volume) {
        struct directory_ref *ref = lookup(NULL, parent, name, work, mode, saved.start);
        irq = cfw_rvx_lock();
        int valid = epoch == generation && is_directory(ref) &&
                    ref->sector == saved.sector && ref->slot == saved.slot;
        if (!valid && epoch == generation)
            slot->volume = NULL;
        cfw_rvx_unlock(irq);
        if (valid)
            return ref;
        if (ref)
            ((release_fn)ADDR_Fat_ReleaseIterator)(ref);
    }

    struct directory_ref *ref = lookup(NULL, parent, name, work, mode, UINT32_MAX);
    if (is_directory(ref) && ref->entry->long_slots <= 1) {
        uint32_t start = ref->entry->long_slots ? ref->entry->long_sector : ref->sector;
        irq = cfw_rvx_lock();
        if (epoch == generation && !changes_in_progress && start)
            *slot = (struct position){parent->volume, start, ref->sector, ref->slot};
        cfw_rvx_unlock(irq);
    }
    return ref;
}

/* A lookup that overlaps an unmount or a media reload must never republish an old
 * sector. */
static void begin_change(void)
{
    uint32_t irq = cfw_rvx_lock();
    for (unsigned i = 0; i < ROOT_COUNT; i++)
        roots[i].volume = NULL;
    generation++;
    changes_in_progress++;
    cfw_rvx_unlock(irq);
}

static void end_change(void)
{
    uint32_t irq = cfw_rvx_lock();
    changes_in_progress--;
    generation++;
    cfw_rvx_unlock(irq);
}

PATCH_ARM void cfw_reprise_invalidate_volume(void *volume)
{
    begin_change();
    ((void (*)(void *))ADDR_Fat_InvalidateDriveBuffers)(volume);
    end_change();
}

int cfw_reprise_reload_database(void *database)
{
    begin_change();
    int result = ((int (*)(void *))ADDR_Library_LoadDatabases)(database);
    end_change();
    return result;
}
