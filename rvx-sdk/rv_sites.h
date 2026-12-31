/* SPDX-License-Identifier: GPL-3.0-only */
/* Generated from core/hooks/sites.def: the ids extensions bind hooks by. A
 * site marked with an API minor is unknown to an older core: a bind there
 * returns RV_BAD_SITE. */
#pragma once

#define RV_SITE_Preferences_LoadFile_call 0x45b7a111
#define RV_SITE_MenuItem_SetVisible_branch 0x9c27e8b1
#define RV_SITE_ResourceBlockList_AppendBorrowedBlock_call 0x6a870ad1
#define RV_SITE_Settings_Property_slot 0x7986a911
#define RV_SITE_Settings_IndexedProperty_slot 0x34f2f35c
#define RV_SITE_SettingsMainMenu_Action_slot 0x27f8c06a
#define RV_SITE_SettingsMainMenu_SecondaryAction_slot 0xe5c85ab6
#define RV_SITE_SettingsMusicMenu_Action_slot 0x6e317f10
#define RV_SITE_SettingsMusicMenu_SecondaryAction_slot 0xf871f644
#define RV_SITE_Settings_Action_slot 0x1a6513fc
#define RV_SITE_Main_Action_slot 0x76bd65fc
#define RV_SITE_Music_Action_slot 0xde5a9f88
#define RV_SITE_Main_SecondaryAction_slot 0x53b9c0f8
#define RV_SITE_Music_SecondaryAction_slot 0x49e85afc
#define RV_SITE_Videos_Action_slot 0x0fb2993d
#define RV_SITE_Videos_SecondaryAction_slot 0x183a8f9b
#define RV_SITE_NowPlaying_SecondaryAction_slot 0x9815797d
#define RV_SITE_Extras_Action_slot 0x9c5686ee
#define RV_SITE_NowPlaying_Action_slot 0x91f302df
#define RV_SITE_Artists_Action_slot 0x403d833b
#define RV_SITE_Albums_Action_slot 0xc6434f3d
#define RV_SITE_SongList_DispatchAction_entry 0x509b4626
#define RV_SITE_NestedPlaylists_DispatchAction_entry 0xc90851b9
#define RV_SITE_Genius_DispatchAction_entry 0x05db3232
#define RV_SITE_SystemUI_HandleHoldChange_call 0x5fa8f8b9
#define RV_SITE_HoldSwitch_GetLogicalState_entry 0xf85e3554
#define RV_SITE_InputWheel_ConsumeMotionAndExtra_entry 0x0e1133a7
#define RV_SITE_MediaListController_HandleShowContextualMenu_entry 0x7cbb9c14
#define RV_SITE_SongList_CancelAppend_call 0x28d91140
#define RV_SITE_NestedPlaylists_CancelAppend_call 0x4a6e84ad
#define RV_SITE_Genius_CancelAppend_call 0xa7e35c24
#define RV_SITE_NowPlaying_CancelAppend_call 0xf257ea9f
#define RV_SITE_Artists_CancelAppend_call 0x7d1d2afb
#define RV_SITE_Albums_CancelAppend_call 0x6213dc3d
#define RV_SITE_ContextMenu_ScreenActionCompare_call 0x1e4c792e
#define RV_SITE_ScreenController_Deactivate_slot 0x83274ead
#define RV_SITE_SettingsMenuListController_Deactivate_slot 0xc9a50e9b
#define RV_SITE_GamesMenuController_Deactivate_slot 0x3fa12017
#define RV_SITE_UI_LoadLayoutEvents_call 0x78bc5114
#define RV_SITE_UI_DisplayPreparedLayout_call 0xd21f3e6a
#define RV_SITE_Sleep_Idle_call 0xf2e66b34
#define RV_SITE_Sleep_Request_call 0x0a9cd117
#define RV_SITE_Preferences_FlushIfDirty_call 0x1d979c42
#define RV_SITE_System_PrepareDiskMode_FontCacheCloseAll_call 0x77e6e334
#define RV_SITE_System_PrepareDiskMode_ReleaseVolumes_call 0x6dd16ff8
#define RV_SITE_SettingsModel_ResetAllSettings_call 0x7185f122
#define RV_SITE_SettingsModel_SetLanguage_Stored_call 0xddafbc2f
#define RV_SITE_SettingsModel_ApplyLanguage_Stored_call 0x9bf3420f
#define RV_SITE_UI_PreloadScreenGlyphs_BuildNormal_call 0xcd373f67
#define RV_SITE_SettingsModel_SetLanguage_entry 0xd85ae16f
#define RV_SITE_SettingsModel_LanguageCount_word 0x613f80fc
#define RV_SITE_SettingsModel_GetLanguageName_call 0xfaeeef6c
#define RV_SITE_LanguageResourceService_GetResource_slot 0xdc5edfe6
#define RV_SITE_BlockCache_ImportCost_word 0x7322d7ce
#define RV_SITE_BlockCache_ReserveNative_word 0x0839a075
#define RV_SITE_BlockCache_FloorTest_word 0x5e28bb4a
#define RV_SITE_BlockCache_FloorSet_word 0xac64de7c
#define RV_SITE_MediaPlayer_ReadAheadMinTest_word 0xdef811b5
#define RV_SITE_MediaPlayer_ReadAheadMinSet_word 0x0610bf79
#define RV_SITE_FixedPool_SlotRoundAdd_word 0x35c404e8
#define RV_SITE_FixedPool_SlotRoundMask_word 0x96383f99
#define RV_SITE_EAppBlocks_Acquire_call 0x6f66438b
#define RV_SITE_EAppBlocks_Release_call 0x222c6a08
#define RV_SITE_GameManifest_InitReader_call 0x50ef787f
#define RV_SITE_GamesService_ScanBuiltInRoot_call 0x047bf59d
#define RV_SITE_GamesService_ScanDiskRoot_call 0x5b40b3e9
#define RV_SITE_GamesService_BuildList_entry 0x89f47153
#define RV_SITE_GamesService_ResetAfterGame_entry 0x2202942e
#define RV_SITE_GamesService_PlayedString_call 0x30cfb6eb
#define RV_SITE_GamesService_PlayedTimesString_call 0xff578613
#define RV_SITE_GameFiles_BuildPath_entry 0x9353ba41
#define RV_SITE_GamesService_GetArtworkId_entry 0x367d7a72
#define RV_SITE_GamesService_GetArtworkPath_entry 0xf9f71d70
#define RV_SITE_GamesService_GetArtworkStorage_entry 0xf5ac72d6
#define RV_SITE_MediaList_GetEntryOrderIndex_entry 0xf15cf4eb
#define RV_SITE_MediaArtworkProvider_LoadShowcases_entry 0xaf7807ca
#define RV_SITE_ArtworkDatabase_Import_call 0x53d60fd3
#define RV_SITE_ArtworkDatabase_ReadImageThumbs_call 0x805da94e
#define RV_SITE_ArtworkDatabase_FindById_PhotoAlbum_call 0x0e5ade2b
#define RV_SITE_ArtworkDatabase_FindByDbid_0804581c_call 0x8ddac977
#define RV_SITE_ArtworkDatabase_FindByDbid_08046494_call 0x0554342d
#define RV_SITE_TrackData_ArtworkId_word 0x7d80f227
#define RV_SITE_ITunesDB_ImportTrackDataset_call 0x76284307
#define RV_SITE_ITunesDB_DiscardMhod_call 0x77a80033
#define RV_SITE_ITunesDB_SkipMhod_call 0x8a4916ac
#define RV_SITE_TrackData_DestroyStorage_call 0xfcacf807
#define RV_SITE_MediaBrowser_BuildArtists_RefreshCounts_call 0x144a4223
#define RV_SITE_MediaBrowser_BuildArtists_SecondaryInit_call 0x7498a522
#define RV_SITE_LibraryBrowser_BuildArtists_slot 0x951238f2
#define RV_SITE_MediaBrowser_ClearArtists_entry 0x0a565c26
#define RV_SITE_MediaBrowser_ReadArtistName_entry 0x966e63fd
#define RV_SITE_MediaBrowser_ReadArtistJumpLabel_entry 0x7f8feaae
#define RV_SITE_MediaBrowser_ArtistFilterCompare_call 0x50e520db
#define RV_SITE_AlbumGroup_literal 0x9a3cad7f
#define RV_SITE_AlbumSubtitle_slot 0x3770ae31
#define RV_SITE_LibraryBrowser_Destroy_entry 0x4747c776
#define RV_SITE_MediaListSelection_SelectArtworkSource_call 0x5007cdba
#define RV_SITE_AlbumArtworkProvider_Create_call 0x88b4c62b
#define RV_SITE_AlbumGroup_Compilations_literal 0x6def370c
#define RV_SITE_AlbumGroup_MergedAlbums_literal 0x6ab131c0
#define RV_SITE_MediaBrowser_AlbumFilterCompare_call 0xbff16cb7
#define RV_SITE_MediaBrowser_ReadAlbumJumpLabel_entry 0x1ad9a74a
#define RV_SITE_MediaBrowser_BuildGroupedValues_Albums_call 0xd1880350
#define RV_SITE_MediaBrowser_BuildGroupedValues_Compilations_call 0x4004b374
#define RV_SITE_MediaBrowser_BuildGroupedValues_MergedAlbums_call 0x89803edc
#define RV_SITE_CoverFlowModel_SelectAlbum_BuildMergedAlbums_call 0x3cf998b7
#define RV_SITE_QuickScrollList_Update_ClassifyLabel_call 0x25631a5d
#define RV_SITE_QuickScrollList_Update_ShowDigitsImage_call 0xa6145dbd
#define RV_SITE_QuickScrollList_StepGroup_ClassifyStart_call 0x435352c3
#define RV_SITE_QuickScrollList_StepGroup_ClassifyBack_call 0x4d32777a
#define RV_SITE_QuickScrollList_StepGroup_ClassifyBackKey_call 0x39f83645
#define RV_SITE_QuickScrollList_StepGroup_ClassifyProbe_call 0xc03d11e1
#define RV_SITE_QuickScrollList_StepGroup_ClassifyWalk_call 0x7dc64458
#define RV_SITE_QuickScrollModel_AddGlyphs_slot 0xe0517c06
#define RV_SITE_QuickScrollModel_AddGlyphs_Derived_slot 0x63a05b84
#define RV_SITE_MediaBrowser_BuildSongs_GetOrderMode_call 0xa04fefc3
#define RV_SITE_MediaPlayer_PlayBrowserSelection_GetOrderMode_call 0xd950da14
#define RV_SITE_MediaPlayer_PlayBrowserSelection_GetOrderModeSingle_call 0x627cfe8c
#define RV_SITE_MediaPlayer_RebuildPlaybackListFromBrowser_GetOrderMode_call 0xc7ab1ede
#define RV_SITE_MediaPlayer_PlayBrowserSelection_GetOrderFlag_call 0xb1c8ecf7
#define RV_SITE_MediaPlayer_PlayBrowserSelection_GetOrderFlagSingle_call 0x825f91cf
#define RV_SITE_MediaPlayer_RebuildPlaybackListFromBrowser_GetOrderFlag_call 0x0c6e6d65
#define RV_SITE_MediaStream_Open_CreateParser_call 0xffdeaedb
#define RV_SITE_TrackLoader_OpenUpcoming_OpenStream_call 0xa45d2b1c
#define RV_SITE_MeCCATrackLoader_StartStream_slot 0x5d66fbfc
#define RV_SITE_MeCCATrackLoader_PlayIndex_slot 0x62658d86
#define RV_SITE_MediaStream_ReserveBlocks_CountFileBlocks_call 0x6af4e183
#define RV_SITE_AudioDecoder_SelectForCodec_entry 0x9ab823e8
#define RV_SITE_MediaBrowser_CountSongs_BuildSongs_call 0xd877e731
#define RV_SITE_MediaBrowser_FindSongRowByDbid_BuildSongs_call 0x150c05ae
#define RV_SITE_OnTheGo_AddBrowserSelection_AddToOnTheGo_call 0x7c680c41
#define RV_SITE_OnTheGo_AddSelection_GetOrderMode_call 0x0e5fc0ba
#define RV_SITE_LibraryBrowser_CopySongJumpLabel_ReadSongJumpLabel_call 0x8c5a2e2c
#define RV_SITE_SysInfo_AudioCodecs_CloseDict_call 0x77711070
#define RV_SITE_SysInfo_WAVMaximumSampleRate_call 0x87e76ad4
#define RV_SITE_SysInfo_WAVMaximumBitDepth_call 0x0a8e4960
#define RV_SITE_SysInfo_AIFFMaximumSampleRate_call 0x2101ced6
#define RV_SITE_SysInfo_AIFFMaximumBitDepth_call 0x14b5a926
#define RV_SITE_USB_HandleVendorDeviceRead_call 0x18ea1c99
#define RV_SITE_USB_DispatchControlRead_call 0x14d40436 /* API 2.36 */
#define RV_SITE_USB_DispatchNoDataRequest_call 0xe33b3715
/* Every disk command of a computer, before Apple runs it: (msc, cbw). The
 * storage task waits for the handler. Do not use files in it. API 2.75. */
#define RV_SITE_USBMSC_ProcessCommandBlockWrapper_call 0x72be594a /* API 2.75 */
#define RV_SITE_DiskClient_Yield_slot 0x0321740a
#define RV_SITE_DiskModeExit_PopToMainScreen_call 0x5b4b8520
#define RV_SITE_NavigatorAction_PopToScreen_call 0xc8e9acee
/* Runs in interrupt context: see Interrupts in docs/hook-sites.md. */
#define RV_SITE_IRQ_Dispatch_entry 0x3b916f07
#define RV_SITE_TextView_DrawString_entry 0x52587f80
#define RV_SITE_MarqueeTextView_DrawColor_call 0xa08204f0
#define RV_SITE_MarqueeTextView_SetText_GetUtf8_call 0xbc15198a
#define RV_SITE_MarqueeTextView_Draw_slot 0x38596291
#define RV_SITE_MarqueeTextView_Draw_CopyVisibleRect_call 0xe1498f15
#define RV_SITE_MarqueeTextView_Draw_CopyWrappedRect_call 0x39dc1b54
#define RV_SITE_ScalableFont_GetGlyphIndex_slot 0xf3a7554b
#define RV_SITE_ScalableFont_GetGlyphMetrics_slot 0xc044fda0
#define RV_SITE_ScalableFont_RenderGlyph_slot 0xd1dab873
#define RV_SITE_TextView_DrawColor_call 0x9aa6f322
#define RV_SITE_GraphicsContext_FillRect_call 0xc9847d18
#define RV_SITE_View_BackgroundFill_call 0xc70b8041
#define RV_SITE_CoverFlow_ClearColor_call 0x4e734b32
#define RV_SITE_AlbumArt_ClearColor_call 0x46d2f687
#define RV_SITE_DisplayPipe_SetBackgroundColor_slot 0xff356e7a
#define RV_SITE_ArtworkReflection_Blend_call 0xb27e6e1b
#define RV_SITE_GraphicsContext_ClearRect_call 0x01dfd8d4
#define RV_SITE_BitmapView_DrawColor_call 0x3ea14f1a
#define RV_SITE_KeyboardView_DrawColor_call 0xc230f2d8
#define RV_SITE_OptionBarView_DrawColor_call 0x955ff78b
#define RV_SITE_CalendarDayCell_DrawColor_call 0x62b3235a
#define RV_SITE_CalendarView_DrawColor_call 0x72492211
#define RV_SITE_GeniusSliderView_DrawColor_call 0xb1d81647
#define RV_SITE_BitmapView_Blit_call 0xc1f5f7fc
#define RV_SITE_BitmapView_TileBlit_call 0x370966f0
#define RV_SITE_MenuRowBitmapView_Blit_call 0xe3f97673
#define RV_SITE_MenuRowBitmapView_TileBlit_call 0x3e093b47
#define RV_SITE_CalendarDayCell_TopMarkerBlit_call 0xf92cbe77
#define RV_SITE_CalendarDayCell_BottomMarkerBlit_call 0x3864afef
#define RV_SITE_GLAlbumArtView_Draw_slot 0x2c4978af
#define RV_SITE_AlbumArt_RendererDraw_call 0x3c632bd8
#define RV_SITE_AlbumArt_EdgeLines_call 0x3e3549f3
#define RV_SITE_SelectionBar_StyleBranch_word 0x53a91735
#define RV_SITE_SelectionBar_TopLine_literal 0x3d4ba6e8
#define RV_SITE_MediaArtworkProvider_GetSlotArtwork_entry 0x01b1b48a
#define RV_SITE_UI_ProcessMessage_call 0xde9baaa9
#define RV_SITE_IAP_VerifyDeviceSignatureRSA_call 0xf96f0726
#define RV_SITE_IAP_VerifyDeviceSignatureAlternate_call 0xaee01aaa
#define RV_SITE_VolumePolicy_RegionTest_word 0xf764113f
#define RV_SITE_Volume_EUOffCeiling_word 0xc64ce83f
#define RV_SITE_Volume_EUDefaultLimit_word 0x5de14cbf
#define RV_SITE_VolumePolicy_WarningPolicyTest_word 0xce460999
#define RV_SITE_Volume_StartupClampTest_word 0x59ea5621
#define RV_SITE_VolumeExposure_TrackFinishTest_word 0xcd16e6f2
#define RV_SITE_MediaPlayer_PostVolumeExposureLimitEvent_word 0xdd7688a4
#define RV_SITE_EQ_Process_slot 0xcbb90426
#define RV_SITE_EQ_Reset_slot 0xdddb70f8
#define RV_SITE_EQ_SetPreset_Load_call 0x7dec66a9
#define RV_SITE_EQ_SetRate_Load_call 0x5f302d54
#define RV_SITE_EQ_SettingsIdToDspPreset_entry 0x0b75c6c4
#define RV_SITE_EQ_ApplySettingsId_slot 0xd8f97539
#define RV_SITE_EQ_TrackPreset_call 0xae9badcd
#define RV_SITE_EQ_DspCount_word 0x52f862d3
#define RV_SITE_EQ_PreviewCount_word 0x17a08a10
#define RV_SITE_EQ_NameCount_word 0x7983bc97
#define RV_SITE_EQ_SettingsCount_word 0xa20ebab5
#define RV_SITE_EQ_ProviderCount_word 0x64a5b8dd
#define RV_SITE_EQ_ResourceCount_word 0xa251b488
#define RV_SITE_EQ_MenuIds_literal 0x1231a1ef
#define RV_SITE_EQ_SettingsIds_literal 0x6eb540bd
#define RV_SITE_EQ_PreviewTable_literal 0x7abcdeb8
#define RV_SITE_EQ_NameTable_literal 0xc857c8d9
#define RV_SITE_EQ_ResourceTable_literal 0xa3a433f0
#define RV_SITE_MediaList_OnTheGoAdd_call 0xa457ce4e
#define RV_SITE_PodcastEpisodes_CancelAppend_call 0x5289ae7d
#define RV_SITE_PodcastEpisodes_Action_slot 0x82cd107d
#define RV_SITE_AudioOutputQueue_Get_call 0xe1e7d11d
#define RV_SITE_ITunesUEpisodes_CancelAppend_call 0x0226bcd8
#define RV_SITE_ITunesUEpisodes_Action_slot 0x63559f18
#define RV_SITE_Audiobooks_CancelAppend_call 0x887dcf8d
#define RV_SITE_Audiobooks_Action_slot 0x14751dad
#define RV_SITE_Movies_ShowContextMenu_slot 0xed33159d
#define RV_SITE_Movies_Action_slot 0x4e0364e8
#define RV_SITE_TVEpisodes_ShowContextMenu_slot 0xbb512bee
#define RV_SITE_TVEpisodes_Action_slot 0xfeb04f69
#define RV_SITE_NestedVideoPlaylists_Action_slot 0x81c25998
#define RV_SITE_MediaPlayer_ToggleStopped_call 0xf25c81d1
#define RV_SITE_MediaListSelection_IndexedProperty_slot 0x83c3f3a9
#define RV_SITE_MediaListSelection_Destroy_slot 0x09da5b53
#define RV_SITE_MediaListSelection_Destroy_call 0x45fda06f
#define RV_SITE_MP4Parser_SeekAudioTrack_entry 0xa26161c6
#define RV_SITE_MP4Parser_ReadEditStartTest_word 0x3154a8b1
#define RV_SITE_MP4Parser_ReadEditEndTest_word 0x5fd1ded6
#define RV_SITE_MP4Parser_SeekEditEndTest_word 0x091550c2
#define RV_SITE_ProgressBar_DrawMarkers_slot 0x143c194e
#define RV_SITE_ProgressBarStyle8_DrawMarkers_slot 0xfbe33657
#define RV_SITE_ProgressBar_MarkerBlit_call 0xf7195d2e
#define RV_SITE_DisplayPipe_Init_SetGammaTables_call 0x0473038a
#define RV_SITE_NowPlayingModel_Property_slot 0xd42f8481
#define RV_SITE_MediaPlayer_AdvanceFinish_call 0xa59ca761
#define RV_SITE_MediaPlayer_ReleaseFinish_call 0xf76b372c
#define RV_SITE_MediaPlayer_AdvanceSelect_call 0x108aed58
#define RV_SITE_TrackSession_Complete_entry 0x7272a8e1
#define RV_SITE_MediaPlayer_Notify_entry 0xa3e04931
#define RV_SITE_MediaPlayer_Event_entry 0x0afc5806
#define RV_SITE_ArtworkReflection_Background_word 0x7aba078c
#define RV_SITE_ATA_Open_WaitNotBusy_call 0xdf6c36b1
#define RV_SITE_ATA_DriverTable_ReadSectors_slot 0x81c985c7 /* API 2.24 */
#define RV_SITE_ATA_DriverTable_WriteSectors_slot 0x3cbc691e /* API 2.24 */
#define RV_SITE_CEATA_DriverTable_ReadSectors_slot 0xe9224237 /* API 2.66 */
#define RV_SITE_CEATA_DriverTable_WriteSectors_slot 0x184e39ee /* API 2.66 */
#define RV_SITE_ScsiDiskMedia_HandlePowerEvent_InitAndOpen_branch 0x837335d3
#define RV_SITE_MeCCA_LoadInit_ALACImage_call 0xe83902d3
#define RV_SITE_MeCCA_LoadDecoder_ALACImage_call 0x3f0c95bf
#define RV_SITE_IRAM_StreamController_Get_target 0x7a5f1da2
#define RV_SITE_PowerStatusView_Draw_slot 0x526b288d
#define RV_SITE_PowerStatusView_FitChildren_slot 0xb74ba8bf
#define RV_SITE_PowerStatusView_OnNotify_slot 0xde5b8d97
#define RV_SITE_SilverGlobalController_MikeyCenterDoubleClick_HandleNext_call 0x2173aba8 /* API 2.23 */
#define RV_SITE_SilverGlobalController_MikeyCenterTripleClick_HandlePrevious_call 0xee592ed7 /* API 2.23 */
#define RV_SITE_Photos_Action_slot 0x6e6b58b4 /* API 2.29 */
#define RV_SITE_PhotosMenu_HiliteAlbum_Index_call 0x83d39a0e /* API 2.29 */
#define RV_SITE_PhotosMenu_BrowseAlbum_Index_call 0x9098e593 /* API 2.29 */
#define RV_SITE_PhotosMenu_PlayPause_Index_call 0xb50d8c60 /* API 2.29 */
#define RV_SITE_AlarmsService_HoldSelectedAlarm_slot 0xd2f8d041 /* API 2.30 */
#define RV_SITE_NowPlaying_ClearEvents_call 0x044386a9 /* API 2.42 */
#define RV_SITE_BacklightDriver_SetLevel_slot 0x30eb95f8 /* API 2.42 */
#define RV_SITE_BacklightDriver_Enable_slot 0x3516de0f /* API 2.42 */
#define RV_SITE_IdleClock_Create_literal 0x9a52a5e0 /* API 2.42 */
#define RV_SITE_IdleClock_Destroy_slot 0x419b121b /* API 2.42 */
#define RV_SITE_IdleClock_Delete_slot 0xc18186c8 /* API 2.42 */
#define RV_SITE_SleepService_HandleTimer_call 0xf30f6e94 /* API 2.42 */
#define RV_SITE_ArtworkReflection_PixelCountDown_word 0xd7dcf575 /* API 2.42 */
#define RV_SITE_ArtworkReflection_PixelCountShiftLeft_word 0x3e341e9e /* API 2.42 */
#define RV_SITE_ArtworkReflection_PixelCountShiftRight_word 0xe836df8b /* API 2.42 */
#define RV_SITE_Window_SwapBuffers_CopyFrame_branch 0xbbd3ac96 /* API 2.43 */
#define RV_SITE_Window_Present_CopyChild_call 0x63aaddf0 /* API 2.43 */
#define RV_SITE_Surface_CopyRect_BlendAlpha_call 0x40dfd36f /* API 2.43 */
#define RV_SITE_Surface_CopyRect_ConvertFormat_call 0xd1a349aa /* API 2.43 */
#define RV_SITE_DisplayLayer_SetPlanes_CleanRange_call 0xed2cbe8a /* API 2.43 */
#define RV_SITE_Window_Redraw_entry 0xc9404daa /* API 2.43 */
#define RV_SITE_Window_CreateBackBitmap_entry 0x7d4b68b1 /* API 2.43 */
#define RV_SITE_AnimationEndAction_Run_ClearPane_call 0xf91884e3 /* API 2.43 */
#define RV_SITE_GraphicsContext_MeasureWrappedUtf8_entry 0x0fb00ad5 /* API 2.44 */
#define RV_SITE_Text_FitWidth_entry 0x972ab7dd /* API 2.44 */
#define RV_SITE_GlyphCache_Build_entry 0x0e12fd35 /* API 2.44 */
#define RV_SITE_GlyphCache_FreeStrike_entry 0x9bb2ba35 /* API 2.44 */
#define RV_SITE_ScalableFont_Close_entry 0x9c128e33 /* API 2.44 */
#define RV_SITE_ScalableFont_Open_entry 0xf6f6c3ef /* API 2.44 */
#define RV_SITE_ScalableFont_Init_entry 0xea44bea5 /* API 2.44 */
#define RV_SITE_Text_MeasureCharacters_entry 0xad8b49de /* API 2.44 */
#define RV_SITE_Text_DrawLine_entry 0x11912820 /* API 2.44 */
#define RV_SITE_UI_ApplyInstanceResources_entry 0x6a8319c7 /* API 2.45 */
#define RV_SITE_UI_InstanceEnterStyle_entry 0x7e5b6d7f /* API 2.45 */
#define RV_SITE_UI_InstanceLeaveStyle_entry 0x7afdb64c /* API 2.45 */
#define RV_SITE_UI_AnimateViewEdge_CreateAnimation_call 0x621d4a3f /* API 2.45 */
#define RV_SITE_UI_AnimateListClips_entry 0xec559721 /* API 2.45 */
#define RV_SITE_Heap_TakeFreeBlock_First_word 0x164250f8 /* API 2.46 */
#define RV_SITE_Heap_TakeFreeBlock_Abort_word 0x819bf410 /* API 2.46 */
#define RV_SITE_Heap_InsertFreeBlock_First_word 0x2df44b0a /* API 2.46 */
#define RV_SITE_Heap_InsertFreeBlock_Abort_word 0x45c0a2c2 /* API 2.46 */
#define RV_SITE_Heap_AllocateBlock_UnlinkNext_word 0x6f694bc0 /* API 2.46 */
#define RV_SITE_Heap_AllocateBlock_UnlinkNextSecond_word 0xf9db6e98 /* API 2.46 */
#define RV_SITE_View_DrawBackgroundAndBorder_CopySelection_call 0xb082db55 /* API 2.48 */
#define RV_SITE_ListView_DrawRow_slot 0xe5a3489a /* API 2.48 */
#define RV_SITE_ListView_InvalidateRow_slot 0xeb3f5949 /* API 2.48 */
#define RV_SITE_MPScrollBarView_DrawImages_Top_call 0x7771e1c1 /* API 2.48 */
#define RV_SITE_MPScrollBarView_DrawImages_Bottom_call 0x63b33bd3 /* API 2.48 */
#define RV_SITE_MPScrollBarView_DrawImages_Center_call 0x6a4e40e1 /* API 2.48 */
#define RV_SITE_GLTile_DrawBilinear_literal 0x711d19bd /* API 2.49 */
#define RV_SITE_GLTile_DrawNearest_literal 0x24f2ba89 /* API 2.49 */
#define RV_SITE_GLAlbumArtView_UseOwnLayer_slot 0x57be554b /* API 2.49 */
#define RV_SITE_Array_GetAt_entry 0xe5168d73 /* API 2.49 */
#define RV_SITE_FontCache_Resolve_FindScaled_call 0x914e6690 /* API 2.49 */
#define RV_SITE_Surface_FillRect_FillRows_call 0x7500cc54 /* API 2.49 */
#define RV_SITE_Fat_BuildExtentMap_GetClusterRun_call 0x8fb32ca0 /* API 2.49 */
#define RV_SITE_SongText_CompareByWeight_CompareWeights_call 0xeb2e19b4 /* API 2.49 */
#define RV_SITE_GLShaderGenerator_Finish_FlushCode_call 0x428b5ecb /* API 2.49 */
#define RV_SITE_AudioVoice_MixStereo16Resampled_slot 0x3742c265 /* API 2.49 */
#define RV_SITE_AudioVoice_MixMono16Resampled_slot 0x6bec614e /* API 2.49 */
#define RV_SITE_AudioVoice_MixStereo8Resampled_slot 0xcd80637e /* API 2.49 */
#define RV_SITE_AudioVoice_MixMono8Resampled_slot 0x306da383 /* API 2.49 */
#define RV_SITE_ArtworkRenderer_Draw_Cover_call 0xd71fec98 /* API 2.50 */
#define RV_SITE_ArtworkRenderer_Draw_Reflection_call 0x86c87f6e /* API 2.50 */
#define RV_SITE_GLContext_BeginDraw_SelectFunctions_call 0xd58ea08c /* API 2.50 */
#define RV_SITE_ProgressBar_Draw_Thumb_call 0xc471832a /* API 2.51 */
#define RV_SITE_CoverFlowView_DrawList_call 0x54d99055 /* API 2.52 */
#define RV_SITE_ProgressBar_Draw_slot 0x1558f21b /* API 2.53 */
#define RV_SITE_GLTile_TestDepth_entry 0xf881ef3f /* API 2.54 */
#define RV_SITE_GLTile_TestDepthSpans_entry 0x87f9748e /* API 2.54 */
#define RV_SITE_GLTile_FillPolygon_Tiles_branch 0x6145e40b /* API 2.54 */
#define RV_SITE_GLTile_FillTriangle_Tiles_branch 0x0b252469 /* API 2.54 */
#define RV_SITE_Surface_CopyRect_CopyRows_call 0xc851fcb0 /* API 2.54 */
#define RV_SITE_NowPlaying_AssignEvents_call 0x954a0d5d /* API 2.54 */
#define RV_SITE_UIEventMap_ReadStream_entry 0xfc610135 /* API 2.54 */
#define RV_SITE_UIEventMap_Merge_entry 0xa7a6fb6d /* API 2.54 */
#define RV_SITE_UIEventMap_Assign_entry 0xaf993efc /* API 2.54 */
#define RV_SITE_ArtworkThumb_ResolveFilePath_Find_call 0x4eb1053c /* API 2.54 */
#define RV_SITE_TemplateView_SetShown_slot 0x3b27e1bb /* API 2.55 */
#define RV_SITE_OptionBarView_Draw_Well_call 0xf2ab11d1 /* API 2.55 */
#define RV_SITE_OptionBarView_Draw_Thumb_call 0x2e3fe829 /* API 2.55 */
#define RV_SITE_GeniusSliderView_Draw_Well_call 0xf0fee4bd /* API 2.55 */
#define RV_SITE_GeniusSliderView_Draw_Fill_call 0x3936154a /* API 2.55 */
#define RV_SITE_GeniusSliderView_Draw_Knob_call 0x8ea7d121 /* API 2.55 */
#define RV_SITE_GeniusSliderView_Draw_Icon_call 0x2a1fc232 /* API 2.55 */
#define RV_SITE_KeyboardView_Draw_Well_call 0x54735f4e /* API 2.56 */
/* Music after the queue read, before volume and voice mixing. */
#define RV_SITE_AudioMixer_MixOutputBuffer_entry 0xa1bc940b /* API 2.57 */
#define RV_SITE_GameLoader_ReadVerifyAndDecryptExecutable_call 0xc12d596b /* API 2.58 */
#define RV_SITE_GameManifest_ReadWithOptionalSignature_entry 0xb424890c /* API 2.58 */
#define RV_SITE_UI_TransitionToLayout_FinishRunningAnimations_call 0xf93b3bef /* API 2.59 */
#define RV_SITE_UI_AnimateSharedInstance_HoldLinkedWindow_call 0x6415a5cb /* API 2.59 */
#define RV_SITE_UI_AnimateSharedInstance_HoldWindow_call 0x397c0828 /* API 2.59 */
#define RV_SITE_AnimationEndAction_Run_DeleteWindow_call 0xfeab2b19 /* API 2.59 */
#define RV_SITE_Window_InvalidateRect_entry 0xe59b677a /* API 2.59 */
#define RV_SITE_View_InvalidateRect_entry 0xadadcb5d /* API 2.59 */
#define RV_SITE_View_RequestLayout_InvalidateRect_call 0x54752327 /* API 2.59 */
#define RV_SITE_CompositeView_HandleChildLayoutRequest_InvalidateBounds_call 0x9a71186b /* API 2.59 */
#define RV_SITE_BitmapShowcaseView_CreateStep_entry 0xb69ec7de /* API 2.60 */
#define RV_SITE_RGB565_ToYuv420_entry 0xab094043 /* API 2.60 */
#define RV_SITE_BGRA8888_ToYuv420_entry 0xdd6733d4 /* API 2.60 */
/* The UI loop: the wait for its timer, and the timer's start after the wait. */
#define RV_SITE_UI_RunMessageLoop_WaitTick_call 0x2f5cb8f0 /* API 2.61 */
#define RV_SITE_UI_RunMessageLoop_StartTimer_call 0x18244323 /* API 2.61 */
/* A message on its way to an event queue. TimeManager_Run and a few others send
 * past it. The hook gets wait_for_node behind `next`. */
#define RV_SITE_EventManager_ForwardMessage_entry 0x673a2b0c /* API 2.61 */
/* An event for the power controller. The UI loop runs one in a pass. */
#define RV_SITE_PowerController_PostEvent_entry 0x122ac5dc /* API 2.61 */
/* A layer with a new picture. */
#define RV_SITE_GraniteLayerManager_Update_Commit_call 0x50f752d6 /* API 2.61 */
/* The two views that count the passes of the UI loop. */
#define RV_SITE_BitmapShowcaseView_BeforeFrame_slot 0x41f65c52 /* API 2.61 */
#define RV_SITE_DaisyView_BeforeFrame_slot 0x52eaf900 /* API 2.61 */
#define RV_SITE_GameFileService_PerformOpen_Open_call 0x6f5b01f4 /* API 2.62 */
#define RV_SITE_GameFileService_PerformOpen_StoreSize_call 0xd71482e6 /* API 2.62 */
#define RV_SITE_GameFileService_PerformSeek_Seek_call 0xf016156c /* API 2.62 */
#define RV_SITE_GameFileService_PerformList_BuildList_call 0x41058022 /* API 2.62 */
#define RV_SITE_MediaFile_Open_Open_call 0x718e7b08 /* API 2.62 */
#define RV_SITE_MediaFile_Seek_Seek_call 0xdbc892c0 /* API 2.62 */
#define RV_SITE_MediaFile_GetSize_GetSize_call 0x14f1de96 /* API 2.62 */
#define RV_SITE_MediaFile_GetPosition_GetPosition_call 0x450f230a /* API 2.62 */
#define RV_SITE_TrackData_CreateFileRecord_GetStat_call 0x7d6f8e70 /* API 2.62 */
#define RV_SITE_GameArtworkProvider_GetImageLocation_entry 0x11739408 /* API 2.62 */
/* Apple's edge blending of the covers at rest. GLAlbumArtAnimation_RenderCover uses
 * the first one too. */
#define RV_SITE_CoverFlowEdges_SmoothCenter_entry 0x944442a7 /* API 2.63 */
#define RV_SITE_CoverFlowEdges_SmoothSide_entry 0x7a177a45 /* API 2.63 */
/* The two glClear calls of a Cover Flow frame. */
#define RV_SITE_CoverFlowView_RenderFrame_ClearColor_call 0x5aa81be9 /* API 2.63 */
#define RV_SITE_CoverFlowView_RenderFrame_ClearDepth_call 0x9a1a3ebf /* API 2.63 */
/* The easing of covers and screen slides. */
#define RV_SITE_AnimationEaseOut_Update_slot 0xda31a6c0 /* API 2.63 */
/* A font file that opens. */
#define RV_SITE_FontFile_Construct_FT_New_Face_call 0x99fb7443 /* API 2.63 */
/* The rate of the digital output, and the mixer's two output settings. */
#define RV_SITE_DigitalAudio_ChooseRate_slot 0x74cf35b8 /* API 2.63 */
#define RV_SITE_AudioMixer_SetOutputRate_literal 0x1837a5fe /* API 2.63 */
#define RV_SITE_AudioMixer_SetOutputRoute_literal 0x5b10fe0d /* API 2.63 */
/* The wheel of Cover Flow: (accumulator, motion, speed) with speed 0. The wheel event is
 * the added value, see rv_hook_added. The result is the number of albums to move. */
#define RV_SITE_CoverFlowController_HandleWheel_ConsumeMotion_call 0x77ee9152 /* API 2.64 */
/* A wheel step gives a cover its new place: (cover, start_ms, delta). */
#define RV_SITE_CoverFlowList_Scroll_Retarget_call 0x8416e42a /* API 2.65 */
/* A cover joins the row: (cover, neighbour, places). */
#define RV_SITE_CoverFlowCover_InitializeBeside_entry 0x1f272b17 /* API 2.65 */
/* A message with packets from an accessory in the dock connector or a car on USB, or a
 * timer of a lingo: (thread, message), on the task that answers accessories. The handler
 * may wait. */
#define RV_SITE_IAPIncoming_HandleMessage_slot 0x86ec3968 /* API 2.67 */
/* Apple reads the saved settings, at boot and after Reset Settings: (service). */
#define RV_SITE_PreferencesService_SyncFromFile_call 0xb828a355 /* API 2.68 */
/* The backlight goes on or off: (state), a BacklightState_* value, on the task that
 * asks for it. */
#define RV_SITE_Backlight_SetState_entry 0x6442d099 /* API 2.69 */
/* A screen opens over another one, or closes: (controller), the screen that goes out of
 * view. It runs before the screen that comes into view gets its data. */
#define RV_SITE_Navigator_Push_Cover_call 0xed8dc064 /* API 2.71 */
#define RV_SITE_Navigator_PopControllers_Leave_call 0x400f2490 /* API 2.71 */
/* A media list reads a value of its own, such as its row count or the row styles it
 * builds: (selection, type, property, out). 0 is no answer. */
#define RV_SITE_MediaListSelection_Property_slot 0x1acdecc6 /* API 2.71 */
/* The cover source of a list of songs: the number of songs (provider), and the ArtworkDB
 * id of a song's cover, 0 without one (provider, song). UI task. */
#define RV_SITE_SongArtworkProvider_GetCount_slot 0x161f13ba /* API 2.71 */
#define RV_SITE_SongArtworkProvider_GetArtworkId_slot 0xc98878b8 /* API 2.71 */
/* A slide or fade between two screens has ended. The arguments are Apple's. UI task. */
#define RV_SITE_UI_FinishTransition_NotifyLayoutChanged_call 0x5817c48f /* API 2.71 */
/* Text that Apple shortens with an ellipsis when it is too wide: (context, text, ellipsis,
 * width, align, mode), mode a TextTruncation_* value. Text that fits, or with mode
 * TextTruncation_None, goes on to Text_DrawLine. */
#define RV_SITE_GraphicsContext_DrawUtf8Truncated_entry 0xc3f0f156 /* API 2.72 */
