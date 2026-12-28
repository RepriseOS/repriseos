/* SPDX-License-Identifier: GPL-3.0-only */
/* Names on their way into rvx-sdk/osos-2.0.5.h. A name goes when the header has it. */
#pragma once

/* What File_OpenLegacyPath passes to FileHandle_Open for the handle's buffer. */
#ifndef FileHandle_DefaultBufferBytes
#define FileHandle_DefaultBufferBytes 0x400
#endif
#ifndef FileHandle_DefaultBufferCount
#define FileHandle_DefaultBufferCount 1
#endif
/* SPDX-License-Identifier: GPL-3.0-only */
/* Names on their way into rvx-sdk/osos-2.0.5.h. A name goes when the header has it. */
#pragma once

/* Adds the way of a window's origin to a point to an animation: (manager,
 * animation, window, point, 0). */
#ifndef ADDR_UI_AddWindowMove
#define ADDR_UI_AddWindowMove 0x08178b5c
#endif
#ifndef ADDR_AnimationScheduler_Add
#define ADDR_AnimationScheduler_Add 0x0816390c
#endif
/* Sets the function that runs with an animation's id when it ends. */
#ifndef ADDR_AnimationScheduler_SetEndFunction
#define ADDR_AnimationScheduler_SetEndFunction 0x08163b0c
#endif
#ifndef ADDR_U32Vector_Append
#define ADDR_U32Vector_Append 0x083dd1a0
#endif
#ifndef Animation_id
#define Animation_id 0x4
#endif
/* The ids of the animations a transition waits for. */
#ifndef LayoutManager_pending_animations
#define LayoutManager_pending_animations 0x58
#endif
/* 1 while the controller activates: showing a layout then only keeps its number. */
#ifndef ResourceScreenController_activating
#define ResourceScreenController_activating 0xe8
#endif
/* List over list: into layer 1, out of layer 2, sideways by push or pop. */
#ifndef InstanceStyle_ListSlide
#define InstanceStyle_ListSlide 0x1c
#endif

/* What File_OpenLegacyPath passes to FileHandle_Open for the handle's buffer. */
#ifndef FileHandle_DefaultBufferBytes
#define FileHandle_DefaultBufferBytes 0x400
#endif
#ifndef FileHandle_DefaultBufferCount
#define FileHandle_DefaultBufferCount 1
#endif
/* The second bitmap of a window on the display, beside Window_bitmap. */
#ifndef Window_back_bitmap
#define Window_back_bitmap 0x58
#endif
/* The function that runs with the animation's id at its end. */
#ifndef Animation_end_function
#define Animation_end_function 0x8
#endif
