/* SPDX-License-Identifier: GPL-3.0-only */
/* Stand-in for Rockbox's platform.h, for libffmpegFLAC. */
#ifndef CODEC_FLAC_PLATFORM_H
#define CODEC_FLAC_PLATFORM_H
#include "codeclib.h"
static inline uint16_t swap16(uint16_t v) { return (uint16_t)(v << 8 | v >> 8); }
static inline uint32_t swap32(uint32_t v)
{
    return v << 24 | (v & 0xff00) << 8 | (v >> 8 & 0xff00) | v >> 24;
}
#define letoh32(x) (x) /* little-endian target */
#define letoh16(x) (x)
#ifndef LIKELY
#define LIKELY(x) __builtin_expect(!!(x), 1)
#define UNLIKELY(x) __builtin_expect(!!(x), 0)
#endif
#endif
