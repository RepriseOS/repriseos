/* SPDX-License-Identifier: GPL-3.0-only */
/* Stand-in for Rockbox's rbcodecconfig.h: build the codecs for the ARM926EJ-S. */
#ifndef RBCODECCONFIG_H
#define RBCODECCONFIG_H
#if defined(__arm__)
#define CPU_ARM 1
#define ARM_ARCH 5
#endif
#define ROCKBOX_LITTLE_ENDIAN 1
#define ICODE_ATTR
#define ICONST_ATTR
#define IDATA_ATTR
#define IBSS_ATTR
#define ICODE_ATTR_FLAC
#define IBSS_ATTR_FLAC_LARGE_IRAM
#define IBSS_ATTR_FLAC_HUGE_IRAM
#define IBSS_ATTR_FLAC_XLARGE_IRAM
#define MEM_ALIGN_ATTR __attribute__((aligned(32)))
#define CACHEALIGN_ATTR __attribute__((aligned(32)))
#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)
#endif
