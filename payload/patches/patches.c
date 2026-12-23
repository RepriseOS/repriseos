/* SPDX-License-Identifier: GPL-3.0-only */

#include "patch.h"
#include "../../rvx-sdk/osos-2.0.5.h"

PATCH_CALL(SITE_MusicLoadingTask_Run_LoadDatabases_call, ADDR_Library_LoadDatabases,
           cfw_disk_mode_reload);

PATCH_CALL(SITE_Fat_ResolveDirectory_LookupChild_call, ADDR_Fat_LookupChild, cfw_reprise_lookup);
PATCH_CALL(SITE_Fat_UnmountDrive_InvalidateDriveBuffers_call, ADDR_Fat_InvalidateDriveBuffers,
           cfw_reprise_invalidate_volume);

/* Song locations outside :iPod_Control:Music: */
PATCH_CALL(SITE_ITunesDB_ImportLibrary_call, ADDR_ITunesDB_ImportLibrary,
           cfw_music_import_library);
PATCH_CALL(SITE_ITunesDB_ImportLocation_call, ADDR_ITunesDB_ImportLocation,
           cfw_music_import_location);
PATCH_CALL(SITE_SongRecord_StorePath_call, ADDR_SongRecord_StorePath,
           cfw_music_store_location);
PATCH_CALL(SITE_SongRecord_GetFullPath_VoiceMemo_call, ADDR_SongRecord_GetFullPath,
           cfw_music_location_path);
PATCH_CALL(SITE_SongRecord_GetFullPath_CreateFileRecord_call, ADDR_SongRecord_GetFullPath,
           cfw_music_location_path);
PATCH_CALL(SITE_SongRecord_GetFullPath_ItemFile_call, ADDR_SongRecord_GetFullPath,
           cfw_music_location_path);
PATCH_CALL(SITE_SongRecord_GetFullPath_ItemMfil_call, ADDR_SongRecord_GetFullPath,
           cfw_music_location_path);
PATCH_CALL(SITE_SongRecord_GetFullPath_Lookup_call, ADDR_SongRecord_GetFullPath,
           cfw_music_lookup_path);

/* Shared Settings hooks */
PATCH_POINTER(SITE_Settings_Property_slot, ADDR_SettingsModel_GetProperty,
              cfw_settings_property);
PATCH_CALL(SITE_Preferences_LoadFile_call, ADDR_Preferences_LoadFile, cfw_preferences_hook);
PATCH_CALL(SITE_Preferences_FlushIfDirty_call, ADDR_Preferences_FlushIfDirty, cfw_settings_flush);
PATCH_CALL(SITE_Sleep_Idle_call, ADDR_Power_EnterLightSleep, cfw_sleep_hook);
PATCH_CALL(SITE_Sleep_Request_call, ADDR_Power_EnterLightSleep, cfw_sleep_hook);
PATCH_CALL(SITE_SettingsModel_ResetAllSettings_call, ADDR_SettingsModel_ResetAllSettings, cfw_settings_reset);
PATCH_POINTER_PAIR(SITE_Settings_Action_slot, SITE_Settings_SecondaryAction_slot,
                   ADDR_Settings_HandleAction, cfw_settings_action);

/* Reserve the payload above native BSS and stacks. */
PATCH_POINTER(SITE_HeapRegionBase_literal, OSOS_NATIVE_HEAP_BASE, __payload_limit);
PATCH_POINTER(SITE_RuntimeHeapBase_literal, OSOS_NATIVE_HEAP_BASE, __payload_limit);

/* Panic */
PATCH_JUMP(SITE_Panic_entry, 0xe59f1010, 0xe3a00004, cfw_panic_entry);
PATCH_JUMP(SITE_Abort_entry, 0xe3a01000, 0xe92d4010, cfw_abort_entry);
PATCH_POINTER(SITE_Runtime_ReportUncaughtException_slot, ADDR_Runtime_ReportUncaughtException,
              cfw_panic_uncaught);

/* Main and Music menu visibility */
PATCH_POINTER(SITE_Settings_IndexedProperty_slot, ADDR_SettingsModel_GetIndexedProperty,
              cfw_settings_indexed_property);
PATCH_CALL_WORD(SITE_MainMenu_Index_call, 0xe12fff31, cfw_ui_main_menu_index);
PATCH_CALL_WORD(SITE_MusicMenu_Index_call, 0xe12fff31, cfw_ui_music_menu_index);
PATCH_CALL(SITE_MainMenu_Toggle_call, ADDR_SettingsModel_ToggleMainMenuItem, cfw_ui_main_menu_toggle);
PATCH_CALL(SITE_MusicMenu_Toggle_call, ADDR_SettingsModel_ToggleMusicMenuItem,
           cfw_ui_music_menu_toggle);

/* Resources */
PATCH_CALL(SITE_ResourceBlockList_AppendBorrowedBlock_call, ADDR_ResourceBlockList_AppendBorrowedBlock,
           cfw_ui_append_resource_block);
PATCH_CALL(SITE_UI_LoadLayoutEvents_call, ADDR_UI_LoadLayoutEventTables, cfw_ui_load_events);
PATCH_CALL(SITE_ResourceBank_InitOverrides_call, ADDR_ResourceBank_InitOverrides,
           cfw_resource_hook);

/* Movies and TV episodes have no native contextual menu. */
PATCH_POINTER_PAIR(SITE_Movies_ShowContextMenu_slot, SITE_Movies_SecondaryContextMenu_slot,
                   ADDR_MediaListController_ShowContextMenuDefault, cfw_movie_menu);
PATCH_POINTER_PAIR(SITE_TVEpisodes_ShowContextMenu_slot, SITE_TVEpisodes_SecondaryContextMenu_slot,
                   ADDR_MediaListController_ShowContextMenuDefault, cfw_tv_episode_menu);

/* The reflection row starts with a uint16_t width and skips an empty row.
 * Count down directly. Each subsequent pixel can reuse the row's 1.0 stack
 * constant and still passes through Apple's blend call. */
PATCH_WORD(SITE_ArtworkReflection_PixelCountDown_word, 0xe2470001, 0xe2577001); /* subs r7, r7, #1 */
PATCH_WORD(SITE_ArtworkReflection_PixelCountDown_word + 4, 0xe1a07800,
           0x1afffff8); /* bne pixel load */
PATCH_WORD(SITE_ArtworkReflection_PixelCountDown_word + 8, 0xe1a07827, 0xea000001); /* b row end */

/* Codec entries can push SysInfoExtended past 0x3500 bytes. Reserve 16 KiB
 * up front to cover the full retry range without replacing the XML buffer. */
PATCH_WORD(SITE_SysInfo_XmlCapacity_word, 0xe3a01c35, 0xe3a01901);
