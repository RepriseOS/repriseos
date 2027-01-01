/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

/* The library pager: window.c maps the window and loads its pages, moves.c
 * puts the library's data in it. */

#include "runtime/internal.h"
#include "runtime/memory/memory.h"
#include "rv_api.h"
#include "osos-2.0.5.h"

#define PAGE 4096u
#define PAGES (RVX_PAGER_WINDOW_BYTES / PAGE)
#define FRAMES 32u /* pages in memory */
/* A sort of an order takes up to BANKS heap blocks of BANK_FRAMES more. */
#define BANK_FRAMES 64u
#define BANKS 24u
/* The pages of one read while the pages in use follow each other. */
#define AHEAD_PAGES 8u
#define MAX_FRAMES (FRAMES + BANKS * BANK_FRAMES)

/* The ranges of the window's pages. The import writes the titles to one of the
 * first two. Their copy in list order goes to the other. The orders go to the
 * one without the titles. */
enum { AREA_FIRST, AREA_SECOND, AREA_THUMBS, AREA_DESCRIPTIONS, AREAS };

struct area {
    uint16_t first, pages;
};
extern const struct area pager_areas[AREAS];

struct pager {
    /* A fault's address, the instruction to run again and its CPSR, from the
     * abort handler to pager_resume, which reads them by offset. */
    uint32_t pending_address, pending_pc, pending_status, pending_busy;
    uint32_t *tables;    /* the second-level entry of every page */
    uint8_t *frames;     /* FRAMES pages, page aligned */
    int16_t *map;        /* page -> frame, -1 for none */
    uint32_t *checksums; /* page -> hash of its bytes in the file */
    uint32_t *in_file;   /* a bit per page: its bytes are in the file. A page
                          * without the bit reads as zeros. */
    void *file;
    uint32_t hand;
    /* Tasks between a fault and the end of its fill. */
    volatile uint32_t active_fills;
    uint32_t stale_address, stale_run;
    /* Counters, read with a debugger. */
    uint32_t faults, fills, reads, zero_fills, writes, written_pages, stored_pages;
    uint32_t dropped_pages, reinstalls, refused, stale, reopens;
    uint32_t most_frames;
    /* FRAMES, or more in a sort. */
    uint32_t frame_count;
    /* Sorts in progress. */
    uint32_t sorts;
    /* The heap is too full for one more bank. */
    uint8_t no_room;
    uint8_t *banks[BANKS];
    int16_t owner[MAX_FRAMES]; /* frame -> page, -1 for none */
    uint32_t sums[MAX_FRAMES]; /* frame -> hash of the bytes it took over */
};

/* The running pager, or NULL. */
extern struct pager *pager;

/* Makes the lock, once, and lets pager_start try again after a failure. The
 * first call of all. */
void pager_retry(void);
void pager_lock(void);
void pager_unlock(void);
/* With the lock held: */
/* Maps the window; 1 when it is there. A failure keeps it off until
 * pager_retry. */
int pager_start(void);
/* Unmaps the window and frees it, unless a task is inside a fill; 1 when the
 * pager is gone. Nothing may point into the window. */
int pager_stop(void);
/* Writes `bytes` of heap memory to the file as the pages from `first` on, the
 * last one padded with zeros; 1 when they are there. */
int pager_store(uint32_t first, const uint8_t *data, uint32_t bytes);
/* As pager_store, and leaves the file alone when it has these bytes from an
 * earlier start. `scratch` has room for `bytes`, rounded up to a page. */
int pager_store_changed(uint32_t first, const uint8_t *data, uint32_t bytes,
                        uint8_t *scratch);
/* Pages first..end-1 read as zeros again. */
void pager_drop(uint32_t first, uint32_t end);

static inline uint8_t *pager_address(uint32_t page)
{
    return (uint8_t *)(RVX_PAGER_WINDOW + page * PAGE);
}

static inline uint32_t pager_heap_free(void)
{
    return RV_FIELD(*(void **)ADDR_MainHeap, MainHeap_free_bytes, uint32_t);
}

static inline int pager_holds(const void *address)
{
    return (uintptr_t)address - RVX_PAGER_WINDOW < RVX_PAGER_WINDOW_BYTES;
}

/* Around a sort of an order. The pager takes more frames from the heap as the
 * sort needs them. The end of the last sort gives them back. */
void pager_sort_begin(void);
/* 1 when the heap has room for `pages` pages at once in a sort that takes
 * `bytes` itself. */
int pager_sort_fits(uint32_t pages, uint32_t bytes);
void pager_sort_end(void);

/* The filter on FileVolume_DrainAndFlush. */
u32 pager_drain(u32 volume, u32 ref, const void *next);

/* moves.c: the hooks that run while the window is mapped. */
int pager_moves_bind(void);
void pager_moves_unbind(void);
