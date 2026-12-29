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

#include "runtime/ui/screen.h"
#include "runtime/services/dark.h"
#include "rv_api.h"
#include "rv_sites.h"
#include "osos-2.0.5.h"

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

/* 1 while the ATA driver has no open drive, 0 with the CE-ATA driver. ATA_Open
 * writes Disk_Handle only on success, so it holds the last drive opened or NULL. */
static int ata_drive_closed(void)
{
    if (*(void *const *const volatile *)ADDR_Disk_Driver !=
        (void *const *)ADDR_ATA_DriverTable)
        return 0;
    uint8_t *handle = *(uint8_t *volatile *)ADDR_Disk_Handle;
    return !handle || !*(volatile u32 *)(handle + ATADrive_open);
}

/* The CPU clock while the disk has power. Apple requests full speed from power-up to
 * power-off. ATA_Open picks the drive's timing for the bus clock it finds, so the open
 * and the transfers get full speed. A command without data may run slower. update_clock
 * drops the request while flash waits, and each transfer makes it again. */
enum { WAITING_US = 500 * 1000 };
static volatile uint8_t disk_busy;
static volatile u32 busy_until;

static void request_full_speed(void)
{
    NATIVE_CALL(CpuSpeed_SetRequest)(1, CpuSpeedRequest_Disk);
    NATIVE_CALL(CpuSpeed_Apply)();
}

static void begin_work(void)
{
    disk_busy = 1;
    request_full_speed();
}

static void end_work(void)
{
    busy_until = NATIVE_CALL(Clock_GetMicroseconds)();
    disk_busy = 0;
}

/* A transfer has ended since the drive last powered up. */
static volatile uint8_t transferred;

/* Disk_InitAndOpen: (init_a, init_b), 0 on success. Each attempt resets the drive
 * in ATA_Init before ATA_Open. Attempts repeat while the drive stays closed:
 * ATA_Open refuses a drive that is open. */
static u32 init_and_open(u32 init_a, u32 init_b, const void *next)
{
    u32 result = 0;
    /* The drive spins up now. The next transfer ends once it runs. */
    transferred = 0;
    begin_work();
    for (u32 attempt = 0; attempt < sizeof attempt_ms / sizeof attempt_ms[0];
         attempt++) {
        wake_limit_ms = attempt_ms[attempt];
        result = rvx_next(next, init_a, init_b, 0, 0, 0, 0);
        if (!result || !ata_drive_closed())
            break;
    }
    wake_limit_ms = 0;
    end_work();
    return result;
}

/* Legacy file I/O can power up the drive with no disk client to release it.
 * The disk manager publishes its pending client and any-active flag together
 * (OSOS 2.0.5, ADDR_DiskHoldTask_Run). Leave managed transfers to its own deadlines. */
static int managed(void)
{
    const volatile u32 *clients = (const volatile u32 *)ADDR_DiskHoldTask_status;
    return clients[0] || clients[1];
}

/* The driver serializes transfers. A new one cancels the previous countdown,
 * even when a slow transfer spans several UI ticks. */
static volatile u32 idle_ticks;

/* The end of the last transfer. */
enum { RUNNING_US = 1000 * 1000 };
static volatile u32 transferred_at;
/* No client had the disk when the last transfer began or ended. */
static volatile uint8_t unmanaged;

/* The disk clock stays on while the drive goes to standby. The disk manager orders
 * standby when its last hold ends. After a transfer without a client that order
 * waits for the countdown. A pending client is no hold. */
int rvx_disk_running(void)
{
    uint32_t powered = 0;
    void *app = *(void **)ADDR_App;
    if (!transferred)
        return 0;
    if (NATIVE_CALL(Clock_GetMicroseconds)() - transferred_at >= RUNNING_US) {
        transferred = 0;
        return 0;
    }
    if (!app || RV_FIELD(app, App_disk_mode_state, uint8_t) != DiskModeState_Idle ||
        (!((const volatile u32 *)ADDR_DiskHoldTask_status)[1] &&
         !(unmanaged && idle_ticks)))
        return 0;
    NATIVE_CALL(Disk_GetPowerState)(&powered);
    return powered != 0;
}

static u32 transfer(u32 drive, u32 lba, u32 count, u32 buffer, const void *next)
{
    int began = managed();
    idle_ticks = 0;
    begin_work();
    /* CpuSpeed_Apply changes the level under this lock. A task that worked out a lower
     * level before the request may have set it by now, or waits for the transfer to end.
     * With the request made and the clock up, the others return without the lock. */
    NATIVE_CALL(Kernel_LockResource)(KernelResource_CpuSpeed);
    request_full_speed();
    u32 result = rvx_next(next, drive, lba, count, buffer, 0, 0);
    end_work();
    NATIVE_CALL(Kernel_UnlockResource)(KernelResource_CpuSpeed);
    transferred_at = NATIVE_CALL(Clock_GetMicroseconds)();
    transferred = 1;
    int ended = managed();
    unmanaged = !began && !ended;
    if (!ended)
        idle_ticks = 2;
    rvx_boot_progress_disk();
    return result;
}

/* Flash storage stays powered while the backlight is on, for up to 30 s after the
 * backlight timer last started: a read of flash that sleeps takes about half a second.
 * Input restarts that timer whatever the Backlight setting, except in a game. A screen
 * that keeps the backlight on restarts it too. */
enum {
    AWAKE_US = 30 * 1000 * 1000,
    END_NOW = -1, /* TaskMessage_PostEndAfter adds 1, and 0 ends the hold at once */
};
static volatile uint8_t awake_held;

static int wants_awake(void)
{
    void *app = *(void **)ADDR_App;
    uint8_t *power = *(uint8_t **)ADDR_PowerController_Instance;
    if (*(const volatile uint8_t *)ADDR_Backlight_state != BacklightState_On || !app ||
        RV_FIELD(app, App_disk_mode_state, uint8_t) != DiskModeState_Idle || !power ||
        RV_FIELD(power, PowerController_awake, uint8_t) != 1)
        return 0;
    const uint8_t *timer = power + PowerController_backlight_timer;
    u32 start = RV_FIELD(timer, EventTimer_deadline_us, u32) -
                RV_FIELD(timer, EventTimer_period_ms, u32) * 1000;
    return NATIVE_CALL(Clock_GetMicroseconds)() - start < AWAKE_US;
}

static void end_awake(void)
{
    awake_held = 0;
    request_full_speed();
    NATIVE_CALL(TaskMessage_PostEndAfter)(TaskMessageClient_Unused, END_NOW);
}

/* UI task, at least once per pass of its loop. TaskMessage_PostBegin waits until the
 * iPod is awake, so the backlight hook cannot call it. The backlight may go off on
 * another task before the hold begins. */
static void update_awake(void)
{
    if (!rvx_flash_disk() || wants_awake() == awake_held)
        return;
    if (!awake_held) {
        NATIVE_CALL(TaskMessage_PostBegin)(TaskMessageClient_Unused, 0);
        awake_held = 1;
        if (wants_awake())
            return;
    }
    end_awake();
}

/* UI task. The governor lowers the clock in its next passes. */
static void update_clock(void)
{
    u32 irq = rvx_lock();
    if (awake_held && !disk_busy &&
        NATIVE_CALL(Clock_GetMicroseconds)() - busy_until >= WAITING_US)
        NATIVE_CALL(CpuSpeed_SetRequest)(0, CpuSpeedRequest_Disk);
    rvx_unlock(irq);
}

/* Backlight_SetState: (state). PowerController_HandleEnteringSleep turns the
 * backlight off and then looks for holds. */
static u32 set_backlight(u32 state, const void *next)
{
    const volatile uint8_t *shown = (const volatile uint8_t *)ADDR_Backlight_state;
    uint8_t before = *shown;
    u32 result = rvx_next(next, state, 0, 0, 0, 0, 0);
    if (*shown != before)
        rvx_backlight_moved();
    if (state == BacklightState_Off && awake_held)
        end_awake();
    return result;
}

/* Only the UI task touches the grace timer. Never send a synchronous disk
 * message from inside the storage lock. */
static u32 process_message(u32 wait, u32 quit, const void *next)
{
    rvx_boot_end();
    u32 result = rvx_next(next, wait, quit, 0, 0, 0, 0);
    rvx_trim_bitmaps(0);
    rvx_cache_tick();
    rvx_canvas_drawn();
    rvx_files_tick();
    rvx_memory_tick();
    update_awake();
    update_clock();
    if (idle_ticks)
        rvx_retire_later();
    return result;
}

int rvx_disk_idle_tick(void)
{
    u32 irq = rvx_lock();
    u32 ticks = idle_ticks;
    if (ticks)
        idle_ticks = ticks - 1;
    rvx_unlock(irq);
    if (ticks != 1)
        return ticks != 0;

    uint32_t powered = 0;
    void *app = *(void **)ADDR_App;
    void *power = *(void **)ADDR_PowerController_Instance;
    NATIVE_CALL(Disk_GetPowerState)(&powered);
    if (managed() || !powered || !app ||
        RV_FIELD(app, App_disk_mode_state, uint8_t) != DiskModeState_Idle || !power ||
        RV_FIELD(power, PowerController_awake, uint8_t) != 1)
        return 0;
    /* Kind 3 with the empty client leaves the client list intact and
     * asks the manager to re-evaluate it. Only it can order standby. */
    NATIVE_CALL(TaskMessage_PostKind3)(0);
    return 0;
}

RVX_BOOT_DATA static const struct rvx_hook wait_hook = {RV_SITE_ATA_Open_WaitNotBusy_call,
                                          (u32)open_wait, 0, RV_HOOK_MODE_FILTER, 0};
RVX_BOOT_DATA static const struct rvx_hook open_hook = {
    RV_SITE_ScsiDiskMedia_HandlePowerEvent_InitAndOpen_branch, (u32)init_and_open, 0,
    RV_HOOK_MODE_FILTER, 0};

RVX_BOOT void rvx_disk_bind(void)
{
    RVX_BOOT_DATA static const struct rvx_hook hooks[] = {
        {RV_SITE_UI_ProcessMessage_call, (u32)process_message, 0,
         RV_HOOK_MODE_FILTER, 0},
        {RV_SITE_Backlight_SetState_entry, (u32)set_backlight, 0,
         RV_HOOK_MODE_FILTER, 0},
        {RV_SITE_ATA_DriverTable_ReadSectors_slot, (u32)transfer, 0,
         RV_HOOK_MODE_FILTER, 0},
        {RV_SITE_ATA_DriverTable_WriteSectors_slot, (u32)transfer, 0,
         RV_HOOK_MODE_FILTER, 0},
        /* Disk_Driver is this table on the 2007 iPods with a CE-ATA drive. */
        {RV_SITE_CEATA_DriverTable_ReadSectors_slot, (u32)transfer, 0,
         RV_HOOK_MODE_FILTER, 0},
        {RV_SITE_CEATA_DriverTable_WriteSectors_slot, (u32)transfer, 0,
         RV_HOOK_MODE_FILTER, 0},
    };
    rvx_bind_core(&wait_hook);
    rvx_bind_core(&open_hook);
    for (unsigned i = 0; i < sizeof hooks / sizeof hooks[0]; i++)
        rvx_bind_core(hooks + i);
}
