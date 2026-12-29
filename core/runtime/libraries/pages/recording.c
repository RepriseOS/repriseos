/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's screens of a Voice Memos recording drawn by the interface
 * (rv_interface_recording_set). */

#include "drawn.h"

static const struct drawn_layout recording_layouts[] = {
    {RES_VoiceMemos_Screen, RES_VoiceMemos_Screen_Recording_Layout,
     RV_RECORDING_STEP_RECORDING, RV_RECORDING_STEP_RECORDING},
    {RES_VoiceMemos_Context_Menu_Screen, RES_VoiceMemos_Menu_Screen_Paused_Layout,
     RV_RECORDING_STEP_PAUSED, RV_RECORDING_STEP_PAUSED},
};

static char name[64];

static void read_recording(void *top, const struct drawn_layout *l, void *shown)
{
    (void)top;
    struct rv_recording_screen *out = shown;
    void *memos = NATIVE_CALL(VoiceMemos_Get)();
    out->step = l->step;
    out->selected = -1;
    if (!memos)
        return;
    /* A disk that ran full pauses it under the recording screen. */
    out->paused = RV_FIELD(memos, VoiceMemos_paused, uint8_t) != 0;
    out->high_quality =
        RV_FIELD(memos, VoiceMemos_quality, uint8_t) == VoiceMemosQuality_High;
    out->seconds = RV_FIELD(memos, VoiceMemos_elapsed_hours, uint8_t) * 3600u +
                   RV_FIELD(memos, VoiceMemos_elapsed_minutes, uint8_t) * 60u +
                   RV_FIELD(memos, VoiceMemos_elapsed_seconds, uint8_t);
    if (out->step == RV_RECORDING_STEP_PAUSED) {
        void *model = NATIVE_CALL(UI_GetSelectionModel)();
        out->selected = (int8_t)RV_METHOD(model, SelectionModel_current_index_method,
                                          int (*)(void *))(model);
    }
}

/* Apple puts these texts together on every call. */
static void complete_recording(void *top, void *shown)
{
    struct rv_recording_screen *out = shown;
    void *service = NATIVE_CALL(UI_FindServiceById)(Service_VoiceMemos);
    page_drawn_text(name, sizeof name,
                    service ? NATIVE_CALL(ResourceService_GetString)(
                                  service, Property_VoiceMemoNextName)
                            : NULL);
    out->name = name;
    for (u32 i = 0; out->step == RV_RECORDING_STEP_PAUSED && i < RV_RECORDING_ROWS; i++)
        out->rows[i] = page_row_text(page_list_item(top, i), SourceDestination_Title);
}

struct drawn_group page_recording_group = {
    .layouts = recording_layouts,
    .count = sizeof recording_layouts / sizeof *recording_layouts,
    .read = read_recording,
    .complete = complete_recording};

void page_recording_opened(void *controller)
{
    /* Apple starts the menu on Resume as it slides in. Without a slide it would come on
     * the row chosen last, which can be Delete. */
    if (rvx_top_controller() != controller ||
        rvx_screen_id(controller) != RES_VoiceMemos_Context_Menu_Screen)
        return;
    NATIVE_CALL(UI_SetScreenStateIndex)(NATIVE_CALL(UI_GetLayoutManager)(), 0);
    /* The time was read each second. This is that of the pause. */
    void *memos = NATIVE_CALL(VoiceMemos_Get)();
    if (memos)
        NATIVE_CALL(VoiceMemos_RefreshElapsed)(memos);
}

/* Apple's controller of the recording screen gets what the canvas leaves. */
typedef int (*handler)(void *controller, void *event);
static handler own_handler;

/* Apple's Menu and Play pause and open the menu. On a recording that rv_recording_pause
 * paused they would continue it, so only the menu opens. */
static int opens_menu(void *controller, void *event)
{
    void *memos = NATIVE_CALL(VoiceMemos_Get)();
    if (controller != rvx_top_controller() || !memos ||
        !RV_FIELD(memos, VoiceMemos_recording, uint8_t) ||
        !RV_FIELD(memos, VoiceMemos_paused, uint8_t) ||
        RV_FIELD(event, InputEvent_kind, u32) != InputEvent_ButtonUp)
        return 0;
    u32 key = osos_button_ui_key(event);
    if (key != UIKey_Menu && key != UIKey_Play)
        return 0;
    void *menu = osos_create_screen_controller(
        osos_controller_registry(), RES_VoiceMemos_Context_Menu_Screen,
        RES_VoiceMemos_Menu_Screen_Paused_Layout, Transition_Standard);
    if (menu)
        osos_controller_push(controller, menu);
    return 1;
}

static PATCH_ARM int hear(void *controller, void *event)
{
    return page_drawn_input(&page_recording_group, controller, event) ||
                   opens_menu(controller, event)
               ? 1
               : own_handler(controller, event);
}

int rv_interface_recording_set(rv_extension_handle self, const char *screen,
                               uint32_t steps)
{
    int result = page_drawn_set(&page_recording_group, (Pkg *)self, screen, steps,
                                RV_RECORDINGS_ALL);
    handler *slot = (handler *)SITE_VoiceMemosController_HandleEvent_slot;
    if (result == RV_OK && screen && !own_handler) {
        own_handler = *slot;
        *slot = hear;
    }
    return result;
}

/* RV_OK with the service in `memos` when `self` may control recordings. */
static int control(rv_extension_handle self, void **memos)
{
    if (rvx_drawing)
        return RV_BAD_CONTEXT;
    *memos = self && page_interface() == (Pkg *)self ? NATIVE_CALL(VoiceMemos_Get)()
                                                     : NULL;
    return *memos ? RV_OK : RV_NOT_FOUND;
}

/* The same while the recording screen is in front. Apple's menu of a paused recording has
 * a timer of its own that continues it. */
static int recorded(rv_extension_handle self, void **memos)
{
    int result = control(self, memos);
    if (result != RV_OK)
        return result;
    void *top = rvx_top_controller();
    return RV_FIELD(*memos, VoiceMemos_recording, uint8_t) && top &&
                   rvx_screen_id(top) == RES_VoiceMemos_Screen
               ? RV_OK
               : RV_NOT_FOUND;
}

int rv_recording_start(rv_extension_handle self)
{
    void *memos;
    int result = control(self, &memos);
    if (result == RV_OK)
        result = page_may_open();
    if (result != RV_OK)
        return result;
    /* During a pop the navigator keeps the push and makes it afterwards. */
    if (RV_FIELD(NATIVE_CALL(Navigator_Get)(), Navigator_popping, uint8_t))
        return RV_NOT_READY;
    if (!NATIVE_CALL(VoiceMemos_HasMicrophone)(memos))
        return RV_NOT_FOUND;
    /* In the dark the power controller misses the start, and a paused recording could
     * sleep. Apple's screen slides in before the recording begins. */
    int prepared = RV_FIELD(memos, VoiceMemos_prepared, uint8_t);
    if (RV_FIELD(memos, VoiceMemos_recording, uint8_t) ||
        (prepared && page_on_stack(RES_VoiceMemos_Screen)) ||
        *(const volatile uint8_t *)ADDR_Backlight_state == BacklightState_Off)
        return RV_CONFLICT;
    /* The microphone went while the screen slid in. This gives the volume back. */
    if (prepared) {
        NATIVE_CALL(VoiceMemos_DiscardRecording)(memos);
        /* The writer had nothing to end. It would release the memory of the next
         * recording. */
        uint8_t *recorder = NATIVE_CALL(Recorder_Get)();
        if (!RV_FIELD(recorder + Recorder_writer, WavWriter_open, uint8_t))
            RV_FIELD(recorder, Recorder_release_buffer, uint8_t) = 0;
    }
    /* Each way out of a recording leads to the list of memos. */
    if (!page_on_stack(RES_VoiceMemos_Main_Menu_Screen)) {
        result = page_choose_stock(RES_MainMenu_VoiceMemos_Item);
        if (result != RV_OK)
            return result;
        if (!page_on_stack(RES_VoiceMemos_Main_Menu_Screen))
            return RV_CONFLICT;
    }
    void *top = rvx_top_controller();
    page_opening = 1;
    NATIVE_CALL(VoiceMemosMainMenu_StartRecording)(top);
    page_opening = 0;
    return rvx_screen_id(rvx_top_controller()) == RES_VoiceMemos_Screen ? RV_OK
                                                                        : RV_NO_MEMORY;
}

int rv_recording_pause(rv_extension_handle self, int on)
{
    void *memos;
    int result = recorded(self, &memos);
    if (result == RV_OK && !(page_recording_group.skin &&
                              page_recording_group.kinds &
                                  RV_RECORDING_BIT(RV_RECORDING_STEP_RECORDING)))
        return RV_NOT_FOUND; /* Apple's picture does not show a pause */
    if (result != RV_OK || !on == !RV_FIELD(memos, VoiceMemos_paused, uint8_t))
        return result;
    NATIVE_CALL(VoiceMemos_ToggleRecording)(memos);
    /* The time was read each second. This is that of the pause. */
    NATIVE_CALL(VoiceMemos_RefreshElapsed)(memos);
    return !on == !RV_FIELD(memos, VoiceMemos_paused, uint8_t) ? RV_OK : RV_CONFLICT;
}

static int finish(rv_extension_handle self, int keep)
{
    void *memos;
    int result = recorded(self, &memos);
    if (result != RV_OK)
        return result;
    if (keep)
        NATIVE_CALL(VoiceMemos_FinishRecording)(memos, 1);
    else
        NATIVE_CALL(VoiceMemos_DiscardRecording)(memos);
    NATIVE_CALL(Navigator_PopToScreen)(RES_VoiceMemos_Main_Menu_Screen, 1, 0);
    return RV_OK;
}

int rv_recording_save(rv_extension_handle self)
{
    return finish(self, 1);
}

int rv_recording_delete(rv_extension_handle self)
{
    return finish(self, 0);
}
