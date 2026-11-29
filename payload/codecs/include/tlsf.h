/* SPDX-License-Identifier: GPL-3.0-only */
/* Rockbox's codec heap, mapped onto the payload's codec allocator. */
#ifndef CODEC_TLSF_H
#define CODEC_TLSF_H
#include <stdlib.h>
#define init_memory_pool(size, buf) ((void)(size), (void)(buf))
#define destroy_memory_pool(buf) ((void)(buf))
#define tlsf_malloc codec_malloc
#define tlsf_calloc codec_calloc
#define tlsf_realloc codec_realloc
#define tlsf_free codec_free
#endif
