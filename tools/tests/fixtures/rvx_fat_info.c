/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <string.h>
#define _Static_assert(...)
#include "../../../core/runtime/internal.h"
#include "../../../rvx-sdk/rv_api.h"
#undef _Static_assert
/* The hook holds its handler in 32 bits, too few for a host address. */
struct test_hook {
    uintptr_t site, value;
    int priority, mode, reserved;
};
#define rvx_hook test_hook
#define u32 uintptr_t
#define rvx_bind_core(hook) ((void)(hook))
#include "../../../core/runtime/services/fat_info.c"
#undef u32

static uint32_t sector[128], drive_record[127];
static u32 looked_up;

u32 rvx_next(const void *next, u32 drive, u32 at, u32 buffer, u32 count, u32 flags, u32 f)
{
    if (next == drive_record) {
        assert(drive == (u32)(uintptr_t)drive_record && buffer == (u32)(uintptr_t)sector);
        assert(!count && !flags && !f);
        looked_up = at;
        return 1;
    }
    assert(next == sector && drive == 1 && at == 7 && buffer == (u32)(uintptr_t)sector);
    assert(count == 1 && flags == 3 && !f);
    return 1;
}

static uint32_t saved(uint32_t mark, uint32_t free_clusters)
{
    sector[121] = mark;
    sector[122] = free_clusters;
    sector[123] = 9;
    assert(write_info(1, 7, sector, 1, sector, 3) == 1);
    assert(sector[121] == mark && sector[123] == 9);
    return sector[122];
}

int main(void)
{
    assert(saved(0x61417272, 0) == 0xffffffff);
    assert(saved(0x61417272, 77375) == 77375);
    /* Another sector stays as it is. */
    assert(saved(0, 0) == 0);
    /* The highest cluster of the volume is still looked up, the next one not. */
    uint8_t *drive = (uint8_t *)drive_record;
    drive_record[FatDrive_cluster_count / 4] = 81757;
    assert(next_cluster(drive, 81757, sector, drive_record) == 1 && looked_up == 81757);
    assert(!next_cluster(drive, 81758, sector, drive_record) && looked_up == 81757);
    return 0;
}
