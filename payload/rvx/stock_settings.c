/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's own settings for extensions (rv_stock_setting_get/set): each set
 * goes through the setter Apple's Settings screens use and notifies their
 * rows. A set marks Apple's preferences file dirty; the core writes it before
 * sleep (settings.c). */

#include "screen.h"
#include "patch.h"
#include "../../rvx-sdk/osos-2.0.5.h"
#include "../../rvx-sdk/rv_api.h"

/* Settings > Backlight's choices in seconds, and the 15 s Apple keeps without
 * a row; -1 is Always On. */
static const struct {
    int16_t seconds;
    uint16_t id;
} backlight[] = {
    {0, BacklightTimer_AlwaysOff}, {2, BacklightTimer_2s},
    {5, BacklightTimer_5s},        {10, BacklightTimer_10s},
    {15, BacklightTimer_15s},      {20, BacklightTimer_20s},
    {30, BacklightTimer_30s},      {-1, BacklightTimer_AlwaysOn},
};

/* Clicker by where the click sounds: off, speaker, headphones, both. Apple's
 * row labels the two single routes the other way round. */
static const uint16_t clicker[] = {Clicker_Off, Clicker_Speaker, Clicker_Headphones,
                                   Clicker_Both};

typedef u32 (*GetFn)(void *, u32, u32);
typedef u32 (*GetTypedFn)(void *, u32, u32, u32);
typedef void (*SetFn)(void *, u32, u32, u32);

static u32 pref_get(void *service, u32 id)
{
    return RV_METHOD(service, Preferences_get_method, GetFn)(service, id,
                                                             Service_Preferences);
}

static void pref_set(void *service, u32 id, u32 value)
{
    RV_METHOD(service, Preferences_set_method, SetFn)(service, id, Service_Preferences,
                                                      value);
}

/* The choice of a stored id from `base`, RV_NOT_FOUND past `last`. */
static int choice(u32 id, u32 base, u32 last, int32_t *out)
{
    if (id < base || id > last)
        return NOT_FOUND;
    *out = (int32_t)(id - base);
    return OK;
}

enum { LANGUAGES = 21 };

/* SettingsModel_SetLanguage returns through ARM code that ends in `mov pc,
 * lr`, so its caller has to be ARM and must not tail-call it. */
static PATCH_ARM __attribute__((noinline, optimize("no-optimize-sibling-calls"))) void
set_language(void *model, u32 index)
{
    NATIVE_CALL(SettingsModel_SetLanguage)(model, index);
    __asm__ volatile("" ::: "memory");
}

static int dst_on(void)
{
    int16_t zone = 0;
    uint8_t dst = 0;
    NATIVE_CALL(RTC_GetZoneOffsets)(&zone, &dst);
    return dst != 0;
}

static u32 volume_ceiling(void *volume)
{
    return RV_METHOD(volume, Volume_ceiling_method, u32 (*)(void *))(volume);
}

static int locked(void)
{
    void *lock = NATIVE_CALL(ScreenLockService_Get)();
    return lock &&
           NATIVE_CALL(ScreenLockService_GetLockState)(lock) == ScreenLockState_Locked;
}

int rvx_stock_setting_get(u32 id, int32_t *out)
{
    void *service = NATIVE_CALL(PreferencesService_Get)();
    void *model = NATIVE_CALL(SettingsModel_GetInstance)();
    void *volume = NATIVE_CALL(Volume_Get)();
    if (!out || !service || !model || !volume)
        return BAD_ARGUMENT;
    u32 v;
    switch (id) {
    case RV_STOCK_SETTING_SHUFFLE:
        return choice(pref_get(service, Preference_Shuffle), Preference_ShuffleOff,
                      Preference_ShuffleOff + 2, out);
    case RV_STOCK_SETTING_REPEAT:
        return choice(pref_get(service, Preference_Repeat), Preference_RepeatOff,
                      Preference_RepeatOff + 2, out);
    case RV_STOCK_SETTING_SOUND_CHECK:
        v = pref_get(service, Preference_SoundCheck);
        if (v != Preference_On && v != Preference_Off)
            return NOT_FOUND;
        *out = v == Preference_On;
        return OK;
    case RV_STOCK_SETTING_EQ:
        v = RV_METHOD(service, Preferences_get_typed_method,
                      GetTypedFn)(service, Preference_EQMenuIndex, Service_Preferences,
                                  PreferenceType_Uint32);
        return choice(v, 0, EQ_PresetCount - 1, out);
    case RV_STOCK_SETTING_VOLUME_LIMIT:
        *out = (int32_t)NATIVE_CALL(Volume_GetLimit)(volume);
        return OK;
    case RV_STOCK_SETTING_VOLUME_CEILING:
        *out = (int32_t)volume_ceiling(volume);
        return OK;
    case RV_STOCK_SETTING_BACKLIGHT:
        v = pref_get(service, Preference_BacklightTimer);
        for (unsigned i = 0; i < sizeof backlight / sizeof *backlight; i++)
            if (backlight[i].id == v) {
                *out = backlight[i].seconds;
                return OK;
            }
        return NOT_FOUND;
    case RV_STOCK_SETTING_BRIGHTNESS:
        return choice(NATIVE_CALL(PreferencesService_GetBrightness)(service), 0, 100,
                      out);
    case RV_STOCK_SETTING_CLICKER:
        v = pref_get(service, Preference_Clicker);
        for (unsigned i = 0; i < sizeof clicker / sizeof *clicker; i++)
            if (clicker[i] == v) {
                *out = (int32_t)i;
                return OK;
            }
        return NOT_FOUND;
    case RV_STOCK_SETTING_CLOCK_24H:
        v = pref_get(service, Preference_TimeFormat);
        if (v != Preference_TimeFormat24 && v != Preference_TimeFormat12)
            return NOT_FOUND;
        *out = v == Preference_TimeFormat24;
        return OK;
    case RV_STOCK_SETTING_TIME_IN_TITLE:
        v = pref_get(service, Preference_TimeInTitle);
        if (v != Preference_On && v != Preference_Off)
            return NOT_FOUND;
        *out = v == Preference_On;
        return OK;
    case RV_STOCK_SETTING_DAYLIGHT_SAVING:
        *out = dst_on();
        return OK;
    case RV_STOCK_SETTING_LANGUAGE:
        return choice((u32)NATIVE_CALL(SettingsModel_GetLanguageIndex)(model), 0,
                      LANGUAGES - 1, out);
    case RV_STOCK_SETTING_SORT_BY:
        return choice(pref_get(service, Preference_SortBy), SortBy_First,
                      SortBy_First + 1, out);
    }
    return BAD_ARGUMENT;
}

int rvx_stock_setting_set(u32 id, int32_t value)
{
    void *service = NATIVE_CALL(PreferencesService_Get)();
    void *model = NATIVE_CALL(SettingsModel_GetInstance)();
    void *volume = NATIVE_CALL(Volume_Get)();
    void *app = *(void **)ADDR_App;
    if (!service || !model || !volume || !app)
        return BAD_ARGUMENT;
    int32_t now;
    switch (id) {
    case RV_STOCK_SETTING_SHUFFLE:
        if (value < 0 || value > 2)
            return BAD_ARGUMENT;
        pref_set(service, Preference_Shuffle, Preference_ShuffleOff + (u32)value);
        NATIVE_CALL(SettingsModel_NotifyShuffle)(model);
        return OK;
    case RV_STOCK_SETTING_REPEAT:
        if (value < 0 || value > 2)
            return BAD_ARGUMENT;
        pref_set(service, Preference_Repeat, Preference_RepeatOff + (u32)value);
        NATIVE_CALL(SettingsModel_NotifyRepeat)(model);
        return OK;
    case RV_STOCK_SETTING_SOUND_CHECK:
        if (value < 0 || value > 1)
            return BAD_ARGUMENT;
        pref_set(service, Preference_SoundCheck,
                 value ? Preference_On : Preference_Off);
        NATIVE_CALL(SettingsModel_NotifySoundCheck)(model);
        return OK;
    case RV_STOCK_SETTING_EQ:
        if (value < 0 || value >= EQ_PresetCount)
            return BAD_ARGUMENT;
        NATIVE_CALL(SettingsModel_SelectEQMenuIndex)(model, (u32)value);
        return OK;
    case RV_STOCK_SETTING_VOLUME_LIMIT:
        /* Apple raises a limit below a tenth of the ceiling; the ceiling is Off.
         * The combination lock guards the limit. */
        if (value < 0 || (u32)value > volume_ceiling(volume))
            return BAD_ARGUMENT;
        if (locked())
            return CONFLICT;
        NATIVE_CALL(App_SetVolumeLimit)(app, (u32)value);
        NATIVE_CALL(App_ApplyVolume)(app, RV_FIELD(volume, Volume_current, u32));
        NATIVE_CALL(SettingsModel_NotifyVolumeLimit)(model);
        return OK;
    case RV_STOCK_SETTING_BACKLIGHT:
        for (unsigned i = 0; i < sizeof backlight / sizeof *backlight; i++)
            if (backlight[i].seconds == value) {
                NATIVE_CALL(SettingsModel_SetBacklightTimer)(model, backlight[i].id);
                return OK;
            }
        return BAD_ARGUMENT;
    case RV_STOCK_SETTING_BRIGHTNESS:
        if (value < 0 || value > 100)
            return BAD_ARGUMENT;
        NATIVE_CALL(PreferencesService_SetBrightness)(service, (u32)value);
        NATIVE_CALL(SettingsModel_NotifyBrightness)(model);
        return OK;
    case RV_STOCK_SETTING_CLICKER:
        if (value < 0 || value > 3)
            return BAD_ARGUMENT;
        pref_set(service, Preference_Clicker, clicker[value]);
        NATIVE_CALL(SettingsModel_NotifyClicker)(model);
        return OK;
    case RV_STOCK_SETTING_CLOCK_24H:
    case RV_STOCK_SETTING_TIME_IN_TITLE:
    case RV_STOCK_SETTING_DAYLIGHT_SAVING:
        if (value < 0 || value > 1 || rvx_stock_setting_get(id, &now) != OK)
            return BAD_ARGUMENT;
        if (now != value) {
            void *settings = NATIVE_CALL(DateTimeSettings_Get)();
            if (!settings)
                return BAD_ARGUMENT;
            if (id == RV_STOCK_SETTING_CLOCK_24H)
                NATIVE_CALL(DateTimeSettings_Toggle24HourClock)(settings);
            else if (id == RV_STOCK_SETTING_TIME_IN_TITLE)
                NATIVE_CALL(DateTimeSettings_ToggleTimeInTitle)(settings);
            else
                NATIVE_CALL(DateTimeSettings_ToggleDaylightSaving)(settings);
        }
        return OK;
    case RV_STOCK_SETTING_LANGUAGE:
        if (value < 0 || value >= LANGUAGES)
            return BAD_ARGUMENT;
        set_language(model, (u32)value);
        return OK;
    case RV_STOCK_SETTING_SORT_BY:
        if (value < 0 || value > 1)
            return BAD_ARGUMENT;
        pref_set(service, Preference_SortBy, SortBy_First + (u32)value);
        NATIVE_CALL(SettingsModel_NotifySortBy)(model);
        return OK;
    }
    return BAD_ARGUMENT;
}
