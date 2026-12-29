/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef REPRISE_RECOVERY_H
#define REPRISE_RECOVERY_H
#include "osos-2.0.5.h"
#include "panic.h"

/* Only the top 512 bytes of IRAM0 are known to survive a warm reset.
 * Keep optional return addresses in the two cache lines immediately below. */
#define REPRISE_RECOVERY_BYTES 512u
#define REPRISE_TRACE_BYTES 64u
#define REPRISE_RECOVERY_ADDRESS (IRAM0_END - REPRISE_RECOVERY_BYTES)
#define REPRISE_TRACE_ADDRESS (REPRISE_RECOVERY_ADDRESS - REPRISE_TRACE_BYTES)
#define REPRISE_CRASH_TRACE ((volatile struct panic_trace *)REPRISE_TRACE_ADDRESS)
#define REPRISE_FIRMWARE_ID 0x660eb6ffu

/* The extension a crash is attributed to: the hash of its id, its file's size
 * and body hash, and its texts. The runtime fills it; hash 0 blames the core. `content`
 * is then the file of the interface that was on screen, 0 for none. */
struct reprise_crash_owner {
    uint32_t hash, size, content;
    char id[33], name[64], file[36];
    char repository[168]; /* an https:// URL, as long as the packer allows */
};

/* written: the report was saved and read back once. */
struct reprise_crash_record {
    uint32_t commit, checksum, firmware, report_id, written;
    struct reprise_crash_owner owner;
    struct panic_frame frame;
    uint32_t backlight[4];
    uint32_t trace_checksum;
};

#define REPRISE_CRASH_RECORD                                                           \
    ((volatile struct reprise_crash_record *)REPRISE_RECOVERY_ADDRESS)

uint32_t reprise_wheel_poll(void);
void reprise_recovery_prepare(void);
void reprise_recovery_capture(const struct panic_frame *frame,
                              const struct panic_trace *trace,
                              const struct reprise_crash_owner *owner);
/* The id hash the valid record blames, 0 for the core or without a record. */
uint32_t reprise_recovery_owner(void);
/* That file's hash, once per crash: 0 for no such crash and from the second call. */
uint32_t reprise_recovery_interface(void);
/* Drops the crash mark naming `hash` and the record it came from once its report
 * is saved. The runtime calls it when the marked package is missing or changed. */
void reprise_recovery_release(uint32_t hash);
void reprise_recovery_backlight(const uint32_t result[4]);
int reprise_recovery_valid(void);
void reprise_recovery_path(char *out, uint32_t id);
void reprise_recovery_wait(void) __attribute__((noreturn));
#endif
