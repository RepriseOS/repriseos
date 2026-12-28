/* SPDX-License-Identifier: GPL-3.0-only */
/* Names on their way into rvx-sdk/osos-2.0.5.h. A name goes when the header has it. */
#pragma once

/* Rows of the Main menu's table RES_MainMenu_Items. */
#ifndef RES_MainMenu_Settings_Item
#define RES_MainMenu_Settings_Item 0x0dad0793
#endif
#ifndef RES_MainMenu_Backlight_Item
#define RES_MainMenu_Backlight_Item 0x0dad0795
#endif
/* Apple shows it while the player is not stopped. */
#ifndef RES_MainMenu_NowPlaying_Item
#define RES_MainMenu_NowPlaying_Item 0x0dad0797
#endif
/* The screen and layout Videos > Settings pushes. */
#ifndef RES_Video_Settings_Screen
#define RES_Video_Settings_Screen 0x0dad0825
#endif
#ifndef RES_Video_Settings_Screen_Default
#define RES_Video_Settings_Screen_Default 0x0dad0826
#endif
/* The layout Photos > Settings pushes RES_PhotosSettings_Screen with. */
#ifndef RES_Photos_SettingsMenu
#define RES_Photos_SettingsMenu 0x0dad0a47
#endif

/* What File_OpenLegacyPath passes to FileHandle_Open for the handle's buffer. */
#ifndef FileHandle_DefaultBufferBytes
#define FileHandle_DefaultBufferBytes 0x400
#endif
#ifndef FileHandle_DefaultBufferCount
#define FileHandle_DefaultBufferCount 1
#endif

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
/* The second bitmap of a window on the display, beside Window_bitmap. */
#ifndef Window_back_bitmap
#define Window_back_bitmap 0x58
#endif
/* The function that runs with the animation's id at its end. */
#ifndef Animation_end_function
#define Animation_end_function 0x8
#endif
