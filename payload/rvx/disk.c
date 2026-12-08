/* SPDX-License-Identifier: GPL-3.0-only */

/* Disk wake. Each power-up of the ATA block boots a flash adapter's bridge, and
 * for a while its status can read 0xff (BSY with ERR) or lack DRDY. ATA_WaitNotBusy
 * tests ERR before BSY, so a floating bus fails ATA_Open at once. Disk_InitAndOpen
 * runs once per power-up. A failed open leaves the drive closed, every read returns
 * an error and playback skips track after track until the next power cycle.
 *
 * Based on Rockbox firmware/target/arm/s5l8702/ipod6g/storage_ata-6g.c
 * (ata_wait_for_rdy, ata_reset) by Dave Chapman. Rockbox is GPL-2.0-or-later;
 * this version is GPL-3.0-only. */

#include "internal.h"
#include "../../rvx-sdk/rv_api.h"
#include "../../rvx-sdk/rv_sites.h"
#include "../../rvx-sdk/osos-2.0.5.h"

enum {
    ATA_STATUS_BSY = 0x80,
    ATA_STATUS_DRDY = 0x40,
    WAIT_TIMEOUT = 1, /* ATA_WaitNotBusy's result when the time runs out */
    POLL_MS = 10,
};

/* The ready wait of each attempt of a wake, 15 s in all. The first waits longest
 * for a slow bridge; the later ones reset a hung bridge sooner. */
static const uint16_t attempt_ms[] = {6000, 5000, 4000};

/* The current attempt's wait while init_and_open runs, 0 outside a wake. */
static u32 wake_limit_ms;

/* 1 once BSY is clear and DRDY set within `ms`. While BSY is set the other status
 * bits carry no meaning. Reads the status register, as ATA_WaitNotBusy does. */
static int wait_drive_ready(void *drive, u32 ms)
{
    const volatile uint8_t *registers =
        RV_FIELD(drive, ATADrive_registers, const volatile uint8_t *);
    u32 start = NATIVE_CALL(Clock_GetMicroseconds)();
    for (;;) {
        u32 status;
        NATIVE_CALL(ATA_ReadRegister)(registers + ATARegisters_status, &status);
        if ((status & (ATA_STATUS_BSY | ATA_STATUS_DRDY)) == ATA_STATUS_DRDY)
            return 1;
        if (NATIVE_CALL(Clock_GetMicroseconds)() - start >= ms * 1000u)
            return 0;
        NATIVE_CALL(Scheduler_YieldOrDelay)(POLL_MS);
    }
}

/* ATA_Open's wait after the reset: (drive, milliseconds). During a wake the wait
 * takes the attempt's time. Apple's wait then reads the settled status. */
static u32 open_wait(void *drive, u32 ms, const void *next)
{
    if (!wait_drive_ready(drive, wake_limit_ms ? wake_limit_ms : ms))
        return WAIT_TIMEOUT;
    return rvx_next(next, (u32)drive, ms, 0, 0, 0, 0);
}

/* 1 while the ATA driver has no open drive. ATA_Open writes Disk_Handle only on
 * success, so it holds the last drive opened or NULL. */
static int ata_drive_closed(void)
{
    if (*(void *const *const volatile *)ADDR_Disk_Driver !=
        (void *const *)ADDR_ATA_DriverTable)
        return 0;
    uint8_t *handle = *(uint8_t *volatile *)ADDR_Disk_Handle;
    return !handle || !*(volatile u32 *)(handle + ATADrive_open);
}

/* Disk_InitAndOpen: (init_a, init_b), 0 on success. Each attempt resets the drive
 * in ATA_Init before ATA_Open. Attempts repeat while the drive stays closed:
 * ATA_Open refuses a drive that is open. */
static u32 init_and_open(u32 init_a, u32 init_b, const void *next)
{
    u32 result = 0;
    for (u32 attempt = 0; attempt < sizeof attempt_ms / sizeof attempt_ms[0];
         attempt++) {
        wake_limit_ms = attempt_ms[attempt];
        result = rvx_next(next, init_a, init_b, 0, 0, 0, 0);
        if (!result || !ata_drive_closed())
            break;
    }
    wake_limit_ms = 0;
    return result;
}

static const struct rvx_hook wait_hook = {RV_SITE_ATA_Open_WaitNotBusy_call,
                                          (u32)open_wait, 0, RV_HOOK_MODE_FILTER, 0};
static const struct rvx_hook open_hook = {
    RV_SITE_ScsiDiskMedia_HandlePowerEvent_InitAndOpen_branch, (u32)init_and_open, 0,
    RV_HOOK_MODE_FILTER, 0};

void rvx_disk_bind(void)
{
    rvx_bind_core(&wait_hook);
    rvx_bind_core(&open_hook);
}
