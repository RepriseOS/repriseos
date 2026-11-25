/* SPDX-License-Identifier: GPL-3.0-only */
/* Stand-in for Rockbox's codeclib.h: the few services the decoders use. */
#ifndef CODECLIB_H
#define CODECLIB_H
#include <stddef.h>
#include <stdint.h>
#include "rbcodecconfig.h"
#include <string.h>
#include <stdlib.h>

struct codec_api {
    void *(*codec_get_buffer)(size_t *size);
};
extern struct codec_api *ci;

#define DEBUGF(...) do { } while (0)
#define LOGF(...) do { } while (0)
#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif
#ifndef MAX
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#endif
#endif
