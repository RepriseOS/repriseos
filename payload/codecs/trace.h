/* SPDX-License-Identifier: GPL-3.0-only */

/*
 * Decoder diagnostics: timestamped lines kept in RAM and appended to
 * /RepriseCodec.log when a stream closes (or right away on a failure).
 * Compiled in only with CODEC_TRACE.
 */

#ifndef CFW_CODECS_TRACE_H
#define CFW_CODECS_TRACE_H

#include <stdint.h>

#define CODEC_TRACE 0

#if defined(CODEC_HOST_TEST)
uint32_t trace_now(void); /* supplied by the host test harness */
#else
/* 1 MHz counter: Apple configures timer E this way (Platform_InitMicrosecondCounter).
 * The decode worker times itself with it, so it stays with tracing off. */
static inline uint32_t trace_now(void)
{
    return *(volatile uint32_t *)0x3c7000b4;
}
#endif

#if defined(CODEC_HOST_TEST) || CODEC_TRACE
/* printf subset: %s %u %d %x, with an optional width before u/d/x. */
void trace(const char *format, ...);
void trace_flush(void);
#else
static inline void trace(const char *format, ...)
{
    (void)format;
}
static inline void trace_flush(void)
{
}
#endif

#endif
