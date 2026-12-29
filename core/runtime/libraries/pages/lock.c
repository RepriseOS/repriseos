/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's lock screens drawn by the interface (rv_interface_lock_set). */

#include "drawn.h"

static const struct drawn_layout lock_layouts[] = {
    {RES_LockediPod_Screen, RES_LockediPod_Default_Layout, RV_LOCK_KIND_IPOD,
     RV_LOCK_STEP_LOCKED},
    {RES_LockediPod_Screen, RES_LockediPod_Locked_Layout, RV_LOCK_KIND_IPOD,
     RV_LOCK_STEP_LOCKED},
    {RES_LockediPod_Screen, RES_LockediPod_Unlock_Layout, RV_LOCK_KIND_IPOD,
     RV_LOCK_STEP_ENTER},
    {RES_LockediPod_Screen, RES_LockediPod_Incorrect_Layout, RV_LOCK_KIND_IPOD,
     RV_LOCK_STEP_WRONG},
    {RES_LockConfirmation_Screen, RES_LockConfirmation_Default_Layout, RV_LOCK_KIND_QUESTION,
     RV_LOCK_STEP_CHOOSE},
    {RES_LockConfirmation_Screen, RES_LockConfirmation_Lock_Layout, RV_LOCK_KIND_QUESTION,
     RV_LOCK_STEP_CHOOSE},
    {RES_LockConfirmation_Screen, RES_LockConfirmation_Passkey_Layout, RV_LOCK_KIND_QUESTION,
     RV_LOCK_STEP_CHOOSE},
    {RES_Lock_Screen, RES_Lock_Screen_Default_Layout, RV_LOCK_KIND_CODE,
     RV_LOCK_STEP_ENTER},
    {RES_Lock_Screen, RES_Lock_Screen_Enter_Layout, RV_LOCK_KIND_CODE,
     RV_LOCK_STEP_ENTER},
    {RES_Lock_Screen, RES_Lock_Screen_New_Layout, RV_LOCK_KIND_CODE,
     RV_LOCK_STEP_NEW},
    {RES_Lock_Screen, RES_Lock_Screen_Confirm_Layout, RV_LOCK_KIND_CODE,
     RV_LOCK_STEP_CONFIRM},
    {RES_Lock_Screen, RES_Lock_Screen_Incorrect_Layout, RV_LOCK_KIND_CODE,
     RV_LOCK_STEP_WRONG},
    {RES_VolumeLimitLock_Screen, RES_VolumeLimitLock_Screen_Locked, RV_LOCK_KIND_VOLUME,
     RV_LOCK_STEP_ENTER},
    {RES_VolumeLimitLock_Screen, RES_VolumeLimitLock_Screen_Unlocked, RV_LOCK_KIND_VOLUME,
     RV_LOCK_STEP_NEW},
    {RES_VolumeLimitLock_Screen, RES_VolumeLimitLock_Screen_Incorrect_Layout, RV_LOCK_KIND_VOLUME,
     RV_LOCK_STEP_WRONG},
};

static void read_lock(void *top, const struct drawn_layout *l, void *shown)
{
    (void)top;
    struct rv_lock_screen *out = shown;
    out->kind = l->kind;
    out->step = l->step;
    out->selected = -1;
    if (out->step == RV_LOCK_STEP_CHOOSE) {
        void *model = NATIVE_CALL(UI_GetSelectionModel)();
        out->selected = RV_METHOD(model, SelectionModel_current_index_method,
                                  int (*)(void *))(model) != 0;
    } else if (out->step != RV_LOCK_STEP_LOCKED && out->step != RV_LOCK_STEP_WRONG) {
        void *service = NATIVE_CALL(ScreenLockService_Get)();
        for (unsigned d = 0; d < 4; d++) {
            uintptr_t text = 0;
            if (NATIVE_CALL(ScreenLockService_GetProperty)(
                    service, Resource_String, Property_ScreenLockDigit0 + d, &text) &&
                text)
                out->digits[d] = (uint8_t)(*(const char *)text - '0') % 10;
        }
        out->selected = (int8_t)NATIVE_CALL(ScreenLockService_GetFocusedDigit)(service);
    }
}

struct drawn_group page_lock_group = {
    .layouts = lock_layouts, .count = sizeof lock_layouts / sizeof *lock_layouts, .read = read_lock};

int rv_interface_lock_set(rv_extension_handle self, const char *screen, uint32_t kinds)
{
    return page_drawn_set(&page_lock_group, (Pkg *)self, screen, kinds, RV_LOCKS_ALL);
}
