/* SPDX-License-Identifier: GPL-3.0-only */
#include "glyph_lock.h"
#include "patch.h"
#include "../rvx-sdk/osos-2.0.5.h"

static uint32_t font_mutex[Mutex_bytes / sizeof(uint32_t)];
static int initialized;

extern void task_begin_native(uint32_t client, uint32_t flag);
extern void task_end_native(uint32_t client, uint32_t delay);

void cfw_glyph_lock_init(void)
{
    if (initialized)
        return;
    /* The native initializer creates a recursive mutex. Pool builds can run
     * inside the preload, so both acquire the same mutex on the UI task. */
    ((void *(*)(void *))ADDR_Mutex_Init)(font_mutex);
    initialized = 1;
}

void cfw_glyph_lock(void)
{
    if (initialized)
        ((int (*)(void *))ADDR_Mutex_Lock)(font_mutex);
}

void cfw_glyph_unlock(void)
{
    if (initialized)
        ((int (*)(void *))ADDR_Mutex_Unlock)(font_mutex);
}

/* The stock preloader, background screen builders and transient builders
 * bracket the collection and consumption of their glyph sets with this client. */
PATCH_ARM void cfw_task_begin(uint32_t client, uint32_t flag)
{
    if (client == TaskMessageClient_GlyphBuild)
        cfw_glyph_lock();
    task_begin_native(client, flag);
}

PATCH_ARM void cfw_task_end(uint32_t client, uint32_t delay)
{
    task_end_native(client, delay);
    if (client == TaskMessageClient_GlyphBuild)
        cfw_glyph_unlock();
}

PATCH_JUMP(ADDR_TaskMessage_PostBegin, 0xe92d4030, 0xe24dd024, cfw_task_begin);
PATCH_JUMP(ADDR_TaskMessage_PostEndAfter, 0xe92d4010, 0xe24dd028, cfw_task_end);
