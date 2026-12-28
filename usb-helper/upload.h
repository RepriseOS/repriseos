/* SPDX-License-Identifier: GPL-3.0-only */

#ifndef REPRISE_UPLOAD_H
#define REPRISE_UPLOAD_H

#include <stdint.h>
#include "memory.h"

#define UPLOAD_CHUNK 65536u
#define UPLOAD_LIMIT 0x7fffffffu

/* Mode bit of an upload: further files of the same batch follow. HFS+
   publishes a batch with its last file; FAT32 ignores the bit. */
#define UPLOAD_MORE 4u

/* Mode that inspects the storage before an install. */
#define UPLOAD_INSPECT 2u

/* Mode that removes the file at path, a package in /Reprise/Extensions. */
#define UPLOAD_REMOVE_EXTENSION 8u

struct upload_config {
    uint8_t tag[16];
    /* overwrite: 0 create, 1 replace, 2 inspect storage, 3 remove the installation,
       UPLOAD_REMOVE_EXTENSION; uploads may add UPLOAD_MORE. */
    uint32_t size, overwrite;
    uint8_t sha256[32];
    char path[192];
};

struct upload_result {
    uint32_t magic, version;
    uint8_t nonce[16];
    uint32_t state;
    int32_t rc;
    uint32_t size, received, written, verified, endpoint, high_speed, error_no,
        rejected;
    uint8_t source_sha256[32];

    union {
        uint8_t disk_sha256[32];

        /* No disk digest exists on -308. Keep the v2 status size and path offset. */
        struct {
            uint32_t tag;
            int32_t mounts;
            uint32_t elapsed_us;
            int32_t ata_rc;
            uint32_t lba_low, lba_high;
        } remount;
    };

    char path[192];
};

_Static_assert(sizeof(struct upload_config) == 248, "upload config");
/* NEXT carries the config in one control transfer; Rockbox buffers 256 bytes. */
_Static_assert(sizeof(struct upload_config) <= 256,
               "upload config fits a control transfer");
_Static_assert(sizeof(struct upload_result) == 320, "upload result");

extern UPLOAD_CONFIG_QUALIFIER struct upload_config upload_config;

/* Indexed read-only extension inventory. Folders 1 and 2 are
 * Reprise/Revola. The last entry has the folder 3 after a first setup, else 0. Its sdk
 * is the generation of default extensions the installer has offered this iPod. */
struct extension_entry {
    uint32_t folder, sdk, minimum, target;
    char id[33], name[192];
    uint8_t padding[15];
    /* Older installers request only the first 256 bytes. */
    char version[32];
    uint8_t sha256[32];
};

_Static_assert(sizeof(struct extension_entry) == 320, "extension inventory wire size");
const struct extension_entry *upload_extension_entry(unsigned index);

struct storage_result {
    uint64_t start, end, free_bytes;
    uint32_t sector_bytes, existing_files;
};

#ifndef UPLOAD_TEST_MEMORY
_Static_assert(STORAGE_RESULT_ADDRESS + sizeof(struct storage_result) <=
                   CRASH_TRACE_ADDRESS,
               "storage result overlaps the crash record");
#endif

void upload_prepare(uint64_t start, uint64_t end, unsigned bytes);
/* block: CE-ATA block size in bytes, 0 for ATA. */
bool upload_prepare_hfs(uint64_t sectors, unsigned block);
void upload_next(const struct upload_config *next);
void upload_start(void);
void upload_write(unsigned bytes);
void upload_verify_step(void);
void upload_fail(int rc);
void upload_close(void);
int upload_usb(void);

#endif
