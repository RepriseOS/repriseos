/* SPDX-License-Identifier: GPL-3.0-only */
/* Generated: Tremor carries its own Ogg framing with the same function names as
 * the copy inside libopus. Force-included into Tremor's units (and the Vorbis
 * glue) so both can link into one payload. */
#ifndef CODEC_TREMOR_RENAME_H
#define CODEC_TREMOR_RENAME_H
#define ogg_calloc tremor_ogg_calloc
#define ogg_free tremor_ogg_free
#define ogg_malloc tremor_ogg_malloc
#define ogg_malloc_destroy tremor_ogg_malloc_destroy
#define ogg_malloc_init tremor_ogg_malloc_init
#define oggpack_read tremor_oggpack_read
#define oggpack_readinit tremor_oggpack_readinit
#define ogg_page_bos tremor_ogg_page_bos
#define ogg_page_continued tremor_ogg_page_continued
#define ogg_page_eos tremor_ogg_page_eos
#define ogg_page_granulepos tremor_ogg_page_granulepos
#define ogg_page_serialno tremor_ogg_page_serialno
#define ogg_realloc tremor_ogg_realloc
#define ogg_stream_clear tremor_ogg_stream_clear
#define ogg_stream_init tremor_ogg_stream_init
#define ogg_stream_packetout tremor_ogg_stream_packetout
#define ogg_stream_packetpeek tremor_ogg_stream_packetpeek
#define ogg_stream_pagein tremor_ogg_stream_pagein
#define ogg_stream_reset tremor_ogg_stream_reset
#define ogg_stream_reset_serialno tremor_ogg_stream_reset_serialno
#define ogg_sync_buffer tremor_ogg_sync_buffer
#define ogg_sync_clear tremor_ogg_sync_clear
#define ogg_sync_init tremor_ogg_sync_init
#define ogg_sync_pageseek tremor_ogg_sync_pageseek
#define ogg_sync_reset tremor_ogg_sync_reset
#define ogg_sync_wrote tremor_ogg_sync_wrote
#endif
