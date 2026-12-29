/* SPDX-License-Identifier: GPL-3.0-only */
#include "osos.h"
#include "resident/patch.h"
#include "runtime/runtime.h"

int reprise_reload_database(void *database);

/* Flush the mounted filesystem as a writable file close does. Unmount waits
 * for every other volume user, including handles held by the reloaded library. */
static int flush_volume(unsigned volume)
{
    uint32_t access[4];
    ((void (*)(void *, unsigned))ADDR_VolumeAccess_Init)(access, volume);
    void *fs = ((void *(*)(void *, int))ADDR_FileVolumeRef_GetFileSystem)(access, 1);
    int status = ((int (*)(void *))osos_method(fs, FatVolume_flush_method))(fs);
    ((void (*)(void *))ADDR_VolumeAccess_Destroy)(access);
    return status;
}

void reprise_settings_save(void);

/* Flushes the volume and the drive's write cache, powers the drive down and
 * resets. Returns when the volume cannot be flushed. The volume's flush sends the
 * drive no flush command, and DiskDevice_FlushCache reports no drive error. */
static void restart(unsigned volume)
{
    if (flush_volume(volume))
        return;
    void *disk = ((void *(*)(unsigned))ADDR_DiskDevice_Get)(FileVolume_Disk);
    if (disk)
        ((int (*)(void *))ADDR_DiskDevice_FlushCache)(disk);
    ((void (*)(void))ADDR_TaskMessage_PostKind4)();
    ((void (*)(void))ADDR_ResetSocAndWait)();
}

/* The disk hold client of Apple's callers of System_SaveAll. */
enum { SAVE_CLIENT = 3 };

/* Apple's full save before the reset: play counts, the On-The-Go list, the
 * preferences with the core's stores (reprise_settings_flush, through the patched
 * call), alarms, world clock, games and the event log. MediaPlayer_Stop adds the
 * position of an item that remembers it, such as an audiobook, to the play
 * counts. System_SaveAll and the routines it tail-calls return with pop {pc}. */
int reprise_restart_device(void)
{
    void *app = *(void **)ADDR_App;
    void *browser = app ? *(void **)((uint8_t *)app + App_browser) : NULL;
    ((void (*)(unsigned))ADDR_TaskMessage_PostBeginFlagged)(SAVE_CLIENT);
    void *player = ((void *(*)(void))ADDR_MediaPlayer_GetInstance)();
    if (player)
        ((void (*)(void *))ADDR_MediaPlayer_Stop)(player);
    if (browser)
        ((void (*)(void *))ADDR_System_SaveAll)(browser);
    else
        reprise_settings_save();
    restart(FileVolume_Disk);
    ((void (*)(unsigned, int))ADDR_TaskMessage_PostEndAfter)(SAVE_CLIENT, 0);
    return 0;
}

/* System_PrepareDiskMode saved the player and browser before freeing the
 * databases. Once the disk is mounted again we can flush and restart without
 * rebuilding them. If deletion or flushing fails, let Apple load normally. */
static int restart_if_requested(void *arg)
{
    struct osos_path *path = arg;
    void *file;
    if (osos_file_open(path, 1, &file))
        return 0;

    uint32_t size, value, read;
    int requested = !osos_file_size(file, &size) && size == sizeof(value) &&
                    !osos_file_read(file, &value, sizeof(value), &read) &&
                    read == sizeof(value) && value == 0x31524252; /* RBR1 */
    osos_file_close(file);
    if (requested && !osos_file_delete(path)) {
        rvx_refresh_startup();
        restart(path->volume);
    }
    return requested;
}

/* Only the disk-mode return caller is patched. Startup calls the same reload
 * routine directly and must never consume a reboot request. */
PATCH_ARM int reprise_disk_mode_reload(void *database)
{
    struct osos_path path;
    osos_path_init(&path, "iPod_Control\\Device\\RepriseReboot1.req");
    rvx_library_steps(restart_if_requested, &path);
    int result = reprise_reload_database(database);
    rvx_refresh_startup();
    /* Without the runtime there was no early mount or request check. */
    restart_if_requested(&path);
    return result;
}
