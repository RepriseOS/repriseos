/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdint.h>
#include <string.h>
/* Native layout assertions assume 32-bit pointers; this fixture runs on the host. */
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#undef _Static_assert
#define REPRISE_PATCH_H
#define PATCH_ARM
#include "fake_files.h"

#define STORE_FILE "iPod_Control\\Device\\CFWPreferences"
#define BACKUP_FILE STORE_FILE ".bak"

#include "../../../core/resident/settings/preferences.c"
#include "../../../core/resident/settings/store.c"

static void boot(void)
{
    dirty = migrating = 0;
    reprise_store_load();
}

static struct fake_file *store_file(void)
{
    return fake_find(STORE_FILE, 0);
}

static void empty_disk(void)
{
    memset(fake_files, 0, sizeof(fake_files));
    fake_fail_write = 0;
    fake_partial_write = -1;
    fake_fail_read_size = 0;
    fake_fail_open_read = fake_fail_read = fake_write_fault_name = NULL;
    fake_writes = fake_deletes = 0;
}

static void check_records(void)
{
    uint32_t value = 0, pair[4];
    empty_disk();
    boot();
    assert(migrating && dirty && !reprise_store_get(1, &value, 4));
    assert(reprise_store_flush());
    assert(!migrating && !dirty && fake_writes == 1);
    assert(store_file()->size == 16);
    assert(reprise_store_flush());
    assert(fake_writes == 1);

    value = 7;
    reprise_store_set(1, &value, 4);
    reprise_store_set(2, "abcde", 5);
    reprise_store_flush();
    reprise_store_set(1, &value, 4);
    assert(!dirty);
    boot();
    assert(!migrating && !dirty);
    char text[8] = {0};
    assert(reprise_store_get(2, text, sizeof(text)) == 5 && !strcmp(text, "abcde"));
    memset(text, 0, sizeof(text));
    assert(reprise_store_get(2, text, 4) == 4 && !strcmp(text, "abcd"));
    assert(reprise_store_get(1, &value, 4) == 4 && value == 7);

    pair[0] = 1;
    pair[1] = 2;
    reprise_store_set(1, pair, 8);
    reprise_store_set(3, "x", 1);
    reprise_store_flush();
    boot();
    assert(reprise_store_get(2, text, sizeof(text)) == 5 && !strcmp(text, "abcde"));
    assert(reprise_store_get(1, pair, sizeof(pair)) == 8 && pair[1] == 2);
    assert(reprise_store_get(3, text, 1) == 1 && text[0] == 'x');

    reprise_store_set(1, &value, 4);
    uint32_t old_size = store_file()->size;
    reprise_store_flush();
    assert(store_file()->size == old_size && store[2] < old_size);
    boot();
    assert(!migrating && reprise_store_get(1, &value, 4) == 4);

    value = 9;
    reprise_store_set(1, &value, 4);
    fake_fail_write = 1;
    reprise_store_flush();
    assert(dirty);
    fake_fail_write = 0;
    reprise_store_flush();
    assert(!dirty);
    boot();
    assert(reprise_store_get(1, &value, 4) == 4 && value == 9);

    reprise_store_clear();
    assert(dirty && store[2] == HEADER * 4);
    assert(!reprise_store_get(1, &value, 4) &&
           !reprise_store_get(2, text, sizeof(text)));
    reprise_store_flush();
    boot();
    assert(!migrating && !reprise_store_get(1, &value, 4) && store[2] == HEADER * 4);
    reprise_store_clear();
    assert(!dirty);
    value = 9;
    reprise_store_set(1, &value, 4);

    static uint32_t big[CAPACITY];
    reprise_store_set(4, big, sizeof(big));
    reprise_store_set(4, big, UINT32_MAX);
    assert(!reprise_store_get(4, big, sizeof(big)) &&
           reprise_store_get(1, &value, 4) == 4);
}

static void check_recovery(void)
{
    /* Interrupt either write at every byte; reboot must retain all saved records. */
    for (unsigned target = 0; target < 2; target++) {
        for (unsigned prefix = 0; prefix < 48; prefix++) {
            empty_disk();
            boot();
            uint32_t first = 7, unrelated = 13;
            reprise_store_set(1, &first, 4);
            reprise_store_set(2, &unrelated, 4);
            reprise_store_flush();
            uint32_t saved[CAPACITY];
            memcpy(saved, store, sizeof(store));
            first = 9;
            reprise_store_set(1, &first, 4);
            fake_write_fault_name = target ? STORE_FILE : BACKUP_FILE;
            fake_partial_write = prefix;
            reprise_store_flush();
            int complete = !dirty;
            fake_partial_write = -1;
            fake_write_fault_name = NULL;
            boot();
            assert(!blocked && !migrating);
            assert(reprise_store_get(1, &first, 4) == 4 && (first == 7 || first == 9));
            assert(!complete || first == 9);
            assert(reprise_store_get(2, &unrelated, 4) == 4 && unrelated == 13);
            if (first == 7)
                assert(!memcmp(store, saved, saved[2]));
            reprise_store_flush();
            boot();
            assert(!dirty && reprise_store_get(2, &unrelated, 4) == 4 &&
                   unrelated == 13);
        }
    }

    empty_disk();
    boot();
    uint32_t value = 7;
    reprise_store_set(1, &value, 4);
    reprise_store_flush();
    value = 9;
    reprise_store_set(1, &value, 4);
    reprise_store_flush();
    store_file()->data[16] ^= 1;
    boot();
    assert(dirty && !migrating && reprise_store_get(1, &value, 4) == 4 && value == 7);
    reprise_store_flush();
    boot();
    assert(!dirty && reprise_store_get(1, &value, 4) == 4 && value == 7);

    store_file()->exists = 0;
    boot();
    assert(dirty && !migrating && reprise_store_get(1, &value, 4) == 4 && value == 7);
    reprise_store_flush();
    assert(store_file());
}

static void check_read_failures(void)
{
    for (unsigned open_failure = 0; open_failure < 2; open_failure++) {
        empty_disk();
        boot();
        uint32_t value = 7;
        reprise_store_set(1, &value, 4);
        reprise_store_flush();
        unsigned char before[1024];
        memcpy(before, store_file()->data, sizeof(before));
        if (open_failure)
            fake_fail_open_read = STORE_FILE;
        else
            fake_fail_read = STORE_FILE;
        boot();
        assert(blocked);
        value = 99;
        reprise_store_set(1, &value, 4);
        unsigned writes = fake_writes, deletions = fake_deletes;
        reprise_store_flush();
        assert(dirty && fake_writes == writes && fake_deletes == deletions);
        assert(!memcmp(before, store_file()->data, sizeof(before)));
        fake_fail_open_read = fake_fail_read = NULL;
        boot();
        assert(!blocked && !dirty && reprise_store_get(1, &value, 4) == 4 &&
               value == 7);
    }

    /* An unreadable backup must not be replaced with defaults after a torn primary. */
    uint32_t value = 9;
    reprise_store_set(1, &value, 4);
    reprise_store_flush();
    store_file()->data[16] ^= 1;
    fake_fail_read = BACKUP_FILE;
    boot();
    assert(blocked);
    unsigned writes = fake_writes;
    assert(!reprise_store_flush());
    assert(fake_writes == writes);
    fake_fail_read = NULL;
    boot();
    assert(!blocked && reprise_store_get(1, &value, 4) == 4 && value == 7);
    reprise_store_flush();

    /* A flush-time read failure leaves the valid primary untouched and retries. */
    value = 11;
    reprise_store_set(1, &value, 4);
    fake_fail_read = STORE_FILE;
    writes = fake_writes;
    assert(!reprise_store_flush());
    assert(dirty && fake_writes == writes);
    fake_fail_read = NULL;
    reprise_store_flush();
    boot();
    assert(reprise_store_get(1, &value, 4) == 4 && value == 11);

    empty_disk();
    uint32_t bad[8] = {MAGIC, VERSION, 32, 0, 1, 0x7fffffff, 0, 0};
    bad[3] = checksum(bad);
    fake_put(STORE_FILE, bad, sizeof(bad));
    boot();
    assert(migrating && !blocked);
    bad[2] = 64;
    fake_put(STORE_FILE, bad, sizeof(bad));
    boot();
    assert(migrating && !blocked);
}

#include <stdlib.h>
#define _Static_assert(...)
#include "../../../core/runtime/internal.h"
#include "../../../rvx-sdk/osos-2.0.5.h"
#undef _Static_assert

static Pkg *moved; /* a switch the listener moves during the next write */

static int make_dir(const char *path, u32 volume)
{
    if (moved)
        moved->disabled = !moved->disabled;
    moved = NULL;
    assert(!strcmp(path, "/Reprise/Data/Core") && !volume);
    return 0;
}

#undef ADDR_Directory_CreateWithParents
#define ADDR_Directory_CreateWithParents make_dir
#define osos_import_alloc malloc
#define osos_import_free free
#include "../../../core/runtime/loader/startup.c"

Pkg *rvx_packages;

Pkg *rvx_extension_at(u32 index)
{
    Pkg *p = rvx_packages;
    while (p && index--)
        p = p->next;
    return p;
}

static unsigned restarts, answers;
int reprise_restart_device(void)
{
    assert(answers == restarts + 1);
    restarts++;
    return 0;
}

static void answered(void)
{
    answers++;
}

const struct rvx_trial_calls *rvx_trial_library(int load)
{
    static const struct rvx_trial_calls calls = {.restart = answered};
    assert(!load);
    return &calls;
}

/* The file task: a request waits while `reader_busy`, and with `stuck` the wait
 * for it gives up. */
static int reader_busy, asked, stuck, held;

int rvx_files_held(void)
{
    return held;
}

int rvx_finish_saves(void)
{
    if (stuck)
        return !asked;
    if (asked)
        rvx_startup_save();
    asked = 0;
    return 1;
}

void rvx_save_soon(void)
{
    asked = 1;
    if (!reader_busy)
        rvx_finish_saves();
}

static void check_startup(void)
{
    empty_disk();
    struct rvx_manifest manifest = {.category = 1};
    struct rvx_manifest library = {.flags = RVX_MANIFEST_LIBRARY};
    Pkg manager = {.manifest = &manifest, .id = RVX_MANAGER_ID};
    Pkg dsp = {.manifest = &library, .id = "dsp", .next = &manager};
    Pkg second = {.manifest = &manifest, .id = "second", .next = &dsp};
    Pkg first = {.manifest = &manifest, .id = "balance", .next = &second};
    rvx_packages = &first;
    rvx_refresh_startup();
    reprise_restart();
    assert(!restarts && !answers);
    assert(!fake_writes && !reprise_restart_pending() &&
           reprise_extension_startup(0) == REPRISE_SWITCH_ON);
    for (unsigned i = 2; i < 5; i++) {
        assert(reprise_extension_startup(i) == REPRISE_SWITCH_NONE);
        assert(reprise_extension_startup_set(i, REPRISE_SWITCH_OFF) == BAD_ARGUMENT);
    }
    /* The setter takes OFF or ON only. */
    assert(reprise_extension_startup_set(0, REPRISE_SWITCH_NONE) == BAD_ARGUMENT &&
           reprise_extension_startup_set(0, REPRISE_SWITCH_ON + 1) == BAD_ARGUMENT &&
           !first.disabled && !fake_writes);
    assert(reprise_extension_startup_set(0, REPRISE_SWITCH_OFF) == OK &&
           first.disabled);
    assert(reprise_extension_pending(0) && reprise_restart_pending());
    /* The interface on trial hears of the restart before it. */
    reprise_restart();
    assert(restarts == 1 && answers == 1);
    assert(!store_file());
    fake_fail_write = 1;
    /* A failed write puts the switch back. */
    assert(reprise_extension_startup_set(0, REPRISE_SWITCH_ON) == OK && first.disabled);
    fake_fail_write = 0;
    assert(reprise_extension_startup_set(0, REPRISE_SWITCH_ON) == OK &&
           !reprise_restart_pending());
    assert(reprise_extension_startup_set(0, REPRISE_SWITCH_OFF) == OK);
    assert(reprise_extension_startup_set(1, REPRISE_SWITCH_OFF) == OK);
    assert(reprise_extension_startup_set(0, REPRISE_SWITCH_ON) == OK);
    second.disabled = 0;
    rvx_refresh_startup();
    assert(!first.disabled && second.disabled);
    fake_find(PRIMARY, 0)->data[12] ^= 1;
    rvx_refresh_startup();
    assert(first.disabled && second.disabled);
    second.state = 3;
    second.failure = RVX_FAIL_CRASHED;
    assert(!reprise_extension_pending(1) && reprise_restart_pending());
    second.state = 0;
    /* A read error on the primary still applies the backup and blocks saving. */
    first.disabled = second.disabled = 0;
    fake_fail_read = PRIMARY;
    rvx_refresh_startup();
    assert(first.disabled && second.disabled);
    assert(reprise_extension_startup_set(0, REPRISE_SWITCH_ON) == OK && first.disabled);
    fake_fail_read = NULL;
    /* A valid envelope around an invalid list: a toggle and a reset repair it. */
    uint32_t bad[8] = {MAGIC, VERSION, 32, 0, OFF1, 8};
    memcpy(bad + 6, "Balance", 8);
    bad[3] = checksum(bad);
    fake_put(PRIMARY, bad, sizeof bad);
    fake_put(BACKUP, bad, sizeof bad);
    second.disabled = second.saved_disabled = 0;
    assert(reprise_extension_startup_set(1, REPRISE_SWITCH_OFF) == OK &&
           second.disabled && fake_find(PRIMARY, 0)->data[8] == 32);
    fake_put(PRIMARY, bad, sizeof bad);
    rvx_reset_startup();
    assert(!reprise_restart_pending() && fake_find(PRIMARY, 0)->data[8] == 24);
    /* The switch moves before the write. Two changes share one, and a change
     * taken back needs none. */
    reader_busy = 1;
    fake_writes = 0;
    assert(reprise_extension_startup_set(0, REPRISE_SWITCH_OFF) == OK);
    assert(reprise_extension_startup_set(1, REPRISE_SWITCH_OFF) == OK);
    assert(first.disabled && second.disabled && reprise_restart_pending() &&
           !fake_writes);
    rvx_finish_saves();
    unsigned once = fake_writes;
    assert(once && first.saved_disabled && second.saved_disabled);
    assert(reprise_extension_startup_set(0, REPRISE_SWITCH_ON) == OK);
    assert(reprise_extension_startup_set(0, REPRISE_SWITCH_OFF) == OK);
    rvx_finish_saves();
    assert(fake_writes == once);
    /* Disk mode's reread and a restart wait for the write. */
    assert(reprise_extension_startup_set(0, REPRISE_SWITCH_ON) == OK);
    rvx_refresh_startup();
    assert(!first.disabled && second.disabled);
    /* Neither drops a choice whose save has yet to run. */
    stuck = 1;
    assert(reprise_extension_startup_set(0, REPRISE_SWITCH_OFF) == OK);
    rvx_refresh_startup();
    assert(first.disabled && !first.saved_disabled && second.disabled);
    assert(reprise_restart() == RV_NOT_READY && restarts == 1 && answers == 1);
    /* After disk mode the reread saves it: the computer may ask for a restart. */
    held = 1;
    rvx_refresh_startup();
    assert(first.disabled && first.saved_disabled && second.disabled);
    held = 0;
    first.disabled = first.saved_disabled = 0;
    rvx_refresh_startup();
    assert(!first.disabled);
    held = 1;
    rvx_refresh_startup();
    assert(first.disabled);
    held = stuck = 0;
    assert(reprise_extension_startup_set(0, REPRISE_SWITCH_ON) == OK);
    rvx_finish_saves();
    assert(!first.saved_disabled);
    /* A failed save keeps an older pending change from restarting. */
    assert(reprise_extension_startup_set(0, REPRISE_SWITCH_OFF) == OK);
    fake_fail_write = 1;
    assert(reprise_restart_pending() && reprise_restart() == RV_DISK_ERROR);
    assert(restarts == 1 && !first.disabled && second.disabled);
    fake_fail_write = 0;
    assert(reprise_extension_startup_set(0, REPRISE_SWITCH_OFF) == OK);
    reprise_restart();
    assert(restarts == 2 && first.saved_disabled);
    /* A failed write leaves a switch moved during it to its own request. */
    assert(reprise_extension_startup_set(0, REPRISE_SWITCH_ON) == OK);
    fake_fail_write = 1;
    moved = &second;
    int before = second.disabled;
    rvx_finish_saves();
    assert(first.disabled && second.disabled == !before && save_failed);
    fake_fail_write = 0;
    asked = 1;
    rvx_finish_saves();
    assert(second.saved_disabled == !before && save_failed);
    /* One taken back during its failed write leaves nothing to report. */
    assert(reprise_extension_startup_set(0, REPRISE_SWITCH_ON) == OK);
    fake_fail_write = 1;
    moved = &first;
    rvx_finish_saves();
    fake_fail_write = 0;
    assert(first.disabled && !save_failed);
    reader_busy = 0;
    rvx_packages = NULL;
}

int main(void)
{
    check_startup();
    check_records();
    check_recovery();
    check_read_failures();
    return 0;
}
