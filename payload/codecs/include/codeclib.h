/* SPDX-License-Identifier: GPL-3.0-only */
/* Stand-in for Rockbox's codeclib.h: the few services the decoders use. */
#ifndef CODECLIB_H
#define CODECLIB_H
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "rbcodecconfig.h"
#include <string.h>
#include <stdlib.h>

struct codec_api {
    void *(*codec_get_buffer)(size_t *size);
};
extern struct codec_api *ci;

/* floor(log2(v)), 0 for 0 (Rockbox's bs_generic(v, BS_0_0)). */
static inline int av_log2(unsigned v)
{
    return v ? 31 - __builtin_clz(v) : 0;
}

#ifndef LIKELY
#define LIKELY(x) __builtin_expect(!!(x), 1)
#define UNLIKELY(x) __builtin_expect(!!(x), 0)
#endif

/* Rockbox's shared MDCT (codecs/lib/mdct.c), used by Tremor. */
void ff_imdct_half(unsigned int nbits, int32_t *output, const int32_t *input);

#define DEBUGF(...) do { } while (0)
#define LOGF(...) do { } while (0)
#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif
#ifndef MAX
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#endif
#endif
