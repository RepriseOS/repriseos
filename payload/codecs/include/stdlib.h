/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CODEC_STDLIB_H
#define CODEC_STDLIB_H
#include <stddef.h>
void *codec_malloc(size_t size);
void *codec_calloc(size_t count, size_t size);
void *codec_realloc(void *ptr, size_t size);
void codec_free(void *ptr);
#define malloc codec_malloc
#define calloc codec_calloc
#define realloc codec_realloc
#define free codec_free
void qsort(void *base, size_t count, size_t size, int (*compare)(const void *, const void *));
#define alloca __builtin_alloca
static inline int abs(int x) { return x < 0 ? -x : x; }
static inline long labs(long x) { return x < 0 ? -x : x; }
#endif
