/* SPDX-License-Identifier: GPL-3.0-only */
/* ASCII-only ctype for Tremor (comment-tag matching). */
#ifndef CODEC_CTYPE_H
#define CODEC_CTYPE_H
static inline int toupper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
static inline int tolower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static inline int isdigit(int c) { return c >= '0' && c <= '9'; }
static inline int isspace(int c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
#endif
