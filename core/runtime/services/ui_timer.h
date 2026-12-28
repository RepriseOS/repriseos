/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include <stdint.h>
#include "osos.h"

/* A timer of the core on the UI task. `fired` runs once per start. The struct
 * stays allocated for as long as an event it posted may be in the queue. */
struct rvx_ui_timer {
    const void *vtable; /* the recipient's: only the event slot, NULL before init */
    uint32_t native[EventTimer_bytes / 4];
    struct rvx_ui_timer *next;
    void (*fired)(struct rvx_ui_timer *);
    uint32_t part_ms; /* the period that runs now */
    uint32_t left_ms; /* after it */
    volatile uint8_t armed;
    uint8_t held; /* stopped for a sleep */
};

/* Binds the timer to the calling task's event queue, the UI task's. A start
 * does it for a timer that has none. */
void rvx_ui_timer_init(struct rvx_ui_timer *);
/* Fires once after `ms`; a running timer starts over. */
void rvx_ui_timer_start(struct rvx_ui_timer *, uint32_t ms);
/* The same, and leaves a running timer as it is. */
void rvx_ui_timer_arm(struct rvx_ui_timer *, uint32_t ms);
/* An event already in the queue is dropped when it arrives. */
void rvx_ui_timer_stop(struct rvx_ui_timer *);
/* Before the timer's memory goes. */
void rvx_ui_timer_forget(struct rvx_ui_timer *);
/* Around Apple's sleep, on the UI task. */
void rvx_ui_timers_sleep(void);
void rvx_ui_timers_wake(void);
/* The local time of the clock, in seconds since 1970. It runs on in a sleep. */
uint32_t rvx_rtc_seconds(void);
