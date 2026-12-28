/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include <stdint.h>

/* The lists a manifest holds beside its 56-byte header, sites, modules and
 * texts. Bit n of the header's flags says that list n is present. The lists
 * present lie in the order of their bits at the start of the string area, one
 * after the other. The texts follow. Numbers are little-endian. An empty list
 * is left out with its bit. manifest_lists.py writes them.
 *
 *   capabilities  u32, bit n for enum rvx_capability n
 *   events        u32 for each module, bit n for enum rv_event n
 *   memory        u16, KiB
 *   raw sites     u8 for each raw site: enum rvx_raw_bits
 *   open_at_start one text
 *   reads, writes u8 count, then as many texts
 *   site_request  one text
 *
 * A text ends in a 0 and is not empty. */
enum rvx_list_flags {
    RVX_LIST_CAPABILITIES = 1 << 3,
    RVX_LIST_EVENTS = 1 << 4,
    RVX_LIST_MEMORY = 1 << 5,
    RVX_LIST_RAW_SITES = 1 << 6,
    RVX_LIST_OPEN_AT_START = 1 << 7,
    RVX_LIST_READS = 1 << 8,
    RVX_LIST_WRITES = 1 << 9,
    RVX_LIST_SITE_REQUEST = 1 << 10,
    /* Bits 0-1 hold the stability, bit 2 is RVX_MANIFEST_LIBRARY. */
    RVX_FLAGS_KNOWN = (1 << 11) - 1,
};

/* Values are never reused or reordered. New ones go at the end. */
enum rvx_capability {
    RVX_CAPABILITY_INTERFACE,
    RVX_CAPABILITY_PLAYER,
    RVX_CAPABILITY_STOCK_SETTINGS,
    RVX_CAPABILITY_ALARMS,
    RVX_CAPABILITY_USB,
    RVX_CAPABILITY_ACCESSORY,
    RVX_CAPABILITY_PCM,
    RVX_CAPABILITY_COLORS,
    RVX_CAPABILITY_MANAGE_EXTENSIONS,
    RVX_CAPABILITY_RAW_SITES,
    RVX_CAPABILITY_FILES_WRITE,
    RVX_CAPABILITY_BACKGROUND,
    RVX_CAPABILITY_SMOOTH_MOTION,
    RVX_CAPABILITY_COUNT,
};

/* enum rv_event numbers the events. */
enum {
    RVX_EVENT_NONE = 0,   /* RV_EVENT_NONE */
    RVX_EVENT_COUNT = 20, /* RV_EVENT_COUNT */
};

enum rvx_raw_bits {
    RVX_RAW_STACK = 3,            /* mask: Apple's stack arguments, 0 to 3 */
    RVX_RAW_CONDITIONAL = 1 << 2, /* the call is a BL with a condition */
};

enum {
    RVX_LIST_TEXTS_MAX = 8, /* entries of reads, and of writes */
};

/* What the caller has checked: `strings` holds `bytes` bytes, `sites` holds
 * `site_count` records of struct rvx_site (12 bytes). */
struct rvx_lists_source {
    uint32_t flags, module_count, site_count, bytes;
    const void *sites;
    const char *strings;
};

/* The pointers lead into the source. NULL for an absent list. */
struct rvx_lists {
    uint32_t capabilities;
    uint32_t memory;       /* bytes, 0 without a limit */
    const uint8_t *events; /* read with rvx_lists_events */
    const uint8_t *raw;    /* read with rvx_lists_raw */
    const char *open_at_start;
    const char *reads, *writes; /* read with rvx_lists_text */
    const char *site_request;
    uint8_t read_count, write_count;
};

enum rvx_lists_result {
    RVX_LISTS_OK,
    /* A flag, capability, event or raw site bit this core does not know. */
    RVX_LISTS_TOO_NEW,
    RVX_LISTS_UNREADABLE,
};

/* Checks and decodes the lists. `out` holds nothing useful unless the result
 * is RVX_LISTS_OK. It allocates nothing, so a caller can decode again instead
 * of keeping `out`. */
enum rvx_lists_result rvx_lists_read(const struct rvx_lists_source *source,
                                     struct rvx_lists *out);

/* The events of module `module`, below the source's module_count. */
uint32_t rvx_lists_events(const struct rvx_lists *lists, uint32_t module);

/* enum rvx_raw_bits of raw site `site`, below the source's site_count. */
static inline uint32_t rvx_lists_raw(const struct rvx_lists *lists, uint32_t site)
{
    return lists->raw ? lists->raw[site] : 0;
}

/* Text `index` of `first`, which is `reads` or `writes`. NULL at `count`. */
const char *rvx_lists_text(const char *first, uint32_t count, uint32_t index);

static inline int rvx_lists_can(const struct rvx_lists *lists,
                                enum rvx_capability capability)
{
    return lists->capabilities >> capability & 1;
}
