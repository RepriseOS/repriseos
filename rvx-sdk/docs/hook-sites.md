# Hook sites

A hook site is a place in Apple's code that an extension binds a handler to by id. The core patches a site when its first handler binds. It restores the site when the last handler unbinds.

## Site ids

A named site's id is the 32-bit FNV-1a hash of its name, such as `Preferences_LoadFile_call`. `rv_sites.h` defines each id as `RV_SITE_<name>`. A raw site's id is `RV_RAW_SITE(n)`, for the n-th `[[site]]` of the manifest. See [Raw sites](raw-sites.md).

### Sites that may change

A minor version keeps the named sites, except those that only Firmware Fixes uses. It may change or remove these. Pick another site, or [propose](#adding-a-named-site) to keep the one you need. The names go without `RV_SITE_`:

```
AnimationEaseOut_Update_slot
AnimationEndAction_Run_ClearPane_call
AnimationEndAction_Run_DeleteWindow_call
Array_GetAt_entry
ArtworkReflection_PixelCountDown_word
ArtworkReflection_PixelCountShiftLeft_word
ArtworkReflection_PixelCountShiftRight_word
ArtworkThumb_ResolveFilePath_Find_call
AudioMixer_MixOutputBuffer_entry
AudioVoice_MixMono16Resampled_slot
AudioVoice_MixMono8Resampled_slot
AudioVoice_MixStereo16Resampled_slot
AudioVoice_MixStereo8Resampled_slot
BGRA8888_ToYuv420_entry
BacklightDriver_Enable_slot
BacklightDriver_SetLevel_slot
BitmapShowcaseView_CreateStep_entry
CompositeView_HandleChildLayoutRequest_InvalidateBounds_call
CoverFlowCover_InitializeBeside_entry
CoverFlowList_Scroll_Retarget_call
CoverFlowView_RenderFrame_ClearColor_call
CoverFlowView_RenderFrame_ClearDepth_call
DisplayLayer_SetPlanes_CleanRange_call
Fat_BuildExtentMap_GetClusterRun_call
FontCache_Resolve_FindScaled_call
GLAlbumArtView_UseOwnLayer_slot
GLShaderGenerator_Finish_FlushCode_call
GLTile_DrawBilinear_literal
GLTile_DrawNearest_literal
GLTile_FillPolygon_Tiles_branch
GLTile_FillTriangle_Tiles_branch
GLTile_TestDepthSpans_entry
GLTile_TestDepth_entry
GlyphCache_Build_entry
GlyphCache_FreeStrike_entry
GraphicsContext_MeasureWrappedUtf8_entry
Heap_AllocateBlock_UnlinkNextSecond_word
Heap_AllocateBlock_UnlinkNext_word
Heap_InsertFreeBlock_Abort_word
Heap_InsertFreeBlock_First_word
Heap_TakeFreeBlock_Abort_word
Heap_TakeFreeBlock_First_word
IAPIncoming_HandleMessage_slot
IdleClock_Create_literal
IdleClock_Delete_slot
IdleClock_Destroy_slot
MP4Parser_ReadEditEndTest_word
MP4Parser_ReadEditStartTest_word
MP4Parser_SeekAudioTrack_entry
MP4Parser_SeekEditEndTest_word
NowPlaying_AssignEvents_call
NowPlaying_ClearEvents_call
PreferencesService_SyncFromFile_call
RGB565_ToYuv420_entry
ScalableFont_Close_entry
ScalableFont_Init_entry
ScalableFont_Open_entry
SleepService_HandleTimer_call
SongText_CompareByWeight_CompareWeights_call
Surface_CopyRect_BlendAlpha_call
Surface_CopyRect_ConvertFormat_call
Surface_CopyRect_CopyRows_call
Surface_FillRect_FillRows_call
Text_DrawLine_entry
Text_FitWidth_entry
Text_MeasureCharacters_entry
UIEventMap_Assign_entry
UIEventMap_Merge_entry
UIEventMap_ReadStream_entry
UI_AnimateSharedInstance_HoldLinkedWindow_call
UI_AnimateSharedInstance_HoldWindow_call
View_InvalidateRect_entry
View_RequestLayout_InvalidateRect_call
VoiceMemos_DiscardRecording_DeleteFile_call
Window_CreateBackBitmap_entry
Window_InvalidateRect_entry
Window_Present_CopyChild_call
```

## Site rows

`core/runtime/hooks/site_table.inc` in the RepriseOS repository lists the named sites. Each row is `{id, address, stock word, kind, chain, argc, copy}`. The id is the site's `RV_SITE_` name. The address is its `SITE_` or `ADDR_` name from `osos-2.0.5.h`.

| Field | Meaning |
|---|---|
| id | the site id |
| address | the patched word |
| stock word | the word Apple has there; the runtime keeps a 16-bit check of it, and the first bind refuses a word that fails the check, except at a word the RepriseOS core patches itself |
| kind | what the word is, see [Kinds](#kinds) |
| chain | 1 when several filters may share the site, 0 for an exclusive site |
| argc | Apple's register arguments in the low four bits, its stack arguments in the three bits above; `20` (0x14) is four register arguments and one stack argument |
| copy | 0 for most sites; see below |

A nonzero `copy` hands the handler arguments from other registers, such as callee-saved ones. Bits 0-15 hold four bits per argument 0 to 3, naming the register that supplies it. 0 keeps the argument's own register. Bits 16-19 name a register the site adds after Apple's arguments. The handler reads that value with `rv_hook_added(next)`.

## Kinds

| Kind | Patches | At the chain end |
|---|---|---|
| `CALL` over a `BL` or `BLX` | a call | `rv_hook_next` calls Apple's original target |
| `BRANCH` | the `B` that is a tail-call thunk | as `CALL` |
| `VTABLE` | a pointer in a vtable or table | `rv_hook_next` calls Apple's original function |
| `ENTRY` | the first word of a function, or the first two when the function is out of branch range | `rv_hook_next` runs Apple's function |
| `CALL` over another instruction | an instruction on an exclusive site | `rv_hook_next` returns 0; the handler does the replaced instruction's work |
| `OBSERVE` | the first two words of `IRQ_Dispatch` | `rv_hook_next` returns 0; Apple's function runs after the last handler has returned; see [Interrupts](#interrupts) |
| `JUMP` | the first word of a function | replace hooks only; `RV_HOOK_POINTER` names an ARM function, which gets every register as Apple's caller left it. It runs without the core's dispatcher, for functions called too often for one |
| `INSERT` | an ordinary instruction | `rv_hook_next` returns 0; the core restores every register and the flags and discards the handler's result |
| `WORD` | an instruction, constant or table entry | replace hooks only; `RV_HOOK_WORD` or `RV_HOOK_POINTER` gives the word |

Raw sites use `call` (a `BL`), `vtable` and `word`.

## Handlers

A handler receives Apple's arguments followed by `next`. `next` arrives in the register after the last register argument. With four register arguments, `next` is the first stack argument, ahead of Apple's stack arguments. A handler gets at most eight values. `next` is valid during the handler call only. The handler's result returns in r0. r1-r3 keep their values for Apple's code.

| Mode | Behaviour |
|---|---|
| filter | may continue with `rv_hook_next(next, ...)` or return without it; filters on a chained site run lowest priority first, equal priorities in binding order |
| replace | exclusive; a second handler or filter on the site is a conflict |

`rv_hook_next(next, a, b, c, d, e, f)` takes six values after `next`. Pass 0 for the ones the site lacks: `rv_hook_next(next, a, b, 0, 0, 0, 0)`. Apple's seventh argument, where a site has one, goes on unchanged. On a site that adds a value, pass Apple's arguments alone to `rv_hook_next`. A handler may unbind itself once its `rv_hook_next` has returned.

A handler must lie in the text of one of the extension's modules. A failed bind of a descriptor hook stops the module from loading. When a module unloads, the core removes the bindings whose hook or handler lies in its image. The removal does not wait for a handler that is running on another task or further up the stack. [Hooks in a module that unloads](modules.md#hooks-in-a-module-that-unloads) names the sites such a module may bind.

The core and all extensions share 512 bindings. A removed binding is free again once no call is inside its site.

`rv_sites.h` marks a site added after API 3.0 with its minor. An older core returns `RV_BAD_SITE` for it. Set the manifest's `api` to that minor when a descriptor hook binds the site.

## Interrupts

`RV_SITE_IRQ_Dispatch_entry` calls its handlers on every interrupt, before Apple's `IRQ_Dispatch`. A handler receives the registers of the interrupted code as an array of words. The `IRQFrame_` names in `osos-2.0.5.h` are their byte offsets.

Every handler on the site runs, lowest priority first. The core ignores the results. Apple's function runs after the last handler has returned. The site takes filters only. A replace hook gets `RV_BAD_ARGUMENT`.

Handlers run on Apple's 512-byte interrupt stack with interrupts masked. These rules apply:

- Use at most 128 bytes of stack, including the functions the handler calls. `rv_hook_next` alone takes about 100.
- Leave interrupts masked.
- Do not allocate or free memory, use files, log, wait, or call the UI.
- Do not bind hooks. A handler may unbind itself.
- Keep the handler short. It delays every interrupt.

## Raw sites

A manifest declares up to eight [raw sites](raw-sites.md). They are exclusive. All extensions together bind at most 16. [Raw sites](raw-sites.md#checks) lists the checks a bind makes.

## Adding a named site

Propose a named site to the RepriseOS repository when other extensions could use it too:

1. Name the function and the patch site in [RepriseOS/reversing](https://github.com/RepriseOS/reversing). The SDK gets the names with the next [firmware symbols](firmware-symbols.md) update.
2. Add the row to `core/runtime/hooks/site_table.inc` with the `RV_SITE_` and `SITE_` names. The row takes one hook vector. The build fails when fewer than 16 vectors are left for raw sites. Raise `RVX_HOOK_SLOTS` in `core/runtime/host.h` by one then.
3. Add `RV_SITE_<name>` with the same id to `rv_sites.h`, marked with the API minor that adds it.
