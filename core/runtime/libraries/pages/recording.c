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

int rv_interface_recording_set(rv_extension_handle self, const char *screen,
                               uint32_t steps)
{
    return page_drawn_set(&page_recording_group, (Pkg *)self, screen, steps,
                          RV_RECORDINGS_ALL);
}
