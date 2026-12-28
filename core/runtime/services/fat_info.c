/* SPDX-License-Identifier: GPL-3.0-only */
#include "runtime/internal.h"
#include "runtime/hooks/core_sites.h"
#include "osos-2.0.5.h"
#include "rv_api.h"

/* The words of the FAT32 FSInfo sector, from Microsoft's FAT specification. */
enum { FS_INFO_SIGNATURE = 121, FS_INFO_FREE = 122 };
#define FS_INFO_MARK 0x61417272u
#define FS_INFO_UNKNOWN 0xffffffffu

/* OSOS counts the free clusters of a disk when something asks for them. Until
 * then its count is 0, and each flush saves that as the free space. A computer
 * may trust the field and take the disk for full. Save "unknown": the computer
 * then counts for itself, and OSOS never uses the field. */
static u32 write_info(u32 drive, u32 sector, uint32_t *buffer, u32 count,
                      const void *next, u32 flags)
{
    if (buffer[FS_INFO_SIGNATURE] == FS_INFO_MARK && !buffer[FS_INFO_FREE])
        buffer[FS_INFO_FREE] = FS_INFO_UNKNOWN;
    return rvx_next(next, drive, sector, (uintptr_t)buffer, count, flags, 0);
}

/* A file that grows from a part-filled cluster first takes the clusters right
 * after it. OSOS tests only that they are free, so at the end of the disk it
 * goes on into the unused end of the FAT and saves data past the volume. Fail
 * the lookup there: OSOS then searches the volume for free clusters. */
static u32 next_cluster(uint8_t *drive, u32 cluster, uint32_t *entry, const void *next)
{
    if (cluster > *(const uint32_t *)(drive + FatDrive_cluster_count))
        return 0;
    return rvx_next(next, (uintptr_t)drive, cluster, (uintptr_t)entry, 0, 0, 0);
}

RVX_BOOT void rvx_fat_info_bind(void)
{
    RVX_BOOT_DATA static const struct rvx_hook hooks[] = {
        {RV_CORE_SITE_Fat_WriteFsInfo_WriteSectors_call, (u32)write_info, 0, RV_HOOK_MODE_FILTER,
         0},
        {RV_CORE_SITE_Fat_GrowFile_GetFatEntry_call, (u32)next_cluster, 0, RV_HOOK_MODE_FILTER, 0},
    };
    for (u32 i = 0; i < sizeof(hooks) / sizeof(*hooks); i++)
        rvx_bind_core(&hooks[i]);
}
