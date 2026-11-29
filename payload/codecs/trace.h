/* SPDX-License-Identifier: GPL-3.0-only */

/*
 * Decoder diagnostics: timestamped lines kept in a RAM ring and appended to
 * /RepriseCodec.log only when File Info opens (trace_dump).
 * Compiled in only with CODEC_TRACE.
 */

#ifndef CFW_CODECS_TRACE_H
#define CFW_CODECS_TRACE_H

#include <stdint.h>

/* Decoder trace ring, /RepriseCodec.log and the Hold-triggered freeze dump:
 * set to 1 for decoder work (and build File Info with CFW_FILE_INFO_DIAGNOSTICS). */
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
void trace_flush(void); /* no-op: see trace_dump */
void trace_dump(void);
/* Freeze diagnostics: Hold flipped three times in four seconds appends task
 * state to /RepriseFreeze.log (trace.c). Started once at boot. */
void trace_watch_start(void);
#else
static inline void trace(const char *format, ...)
{
    (void)format;
}
static inline void trace_flush(void)
{
}
static inline void trace_dump(void)
{
}
static inline void trace_watch_start(void)
{
}
#endif

#endif
