/* SPDX-License-Identifier: GPL-3.0-only */

#include "layout.h"
#define SERVICE ((volatile uint32_t *)SERVICES)

void probe_finish(uint32_t status) __attribute__((noreturn));

void probe_finish(uint32_t status)
{
    ((void (*)(uint32_t))SERVICE[SERVICES_finish / 4])(status);
    for (;;) {
    }
}

void probe_flush(void)
{
    ((void (*)(void))SERVICE[SERVICES_flush / 4])();
}
