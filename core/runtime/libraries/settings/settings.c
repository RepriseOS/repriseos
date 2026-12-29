/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's own settings for extensions (rv_stock_setting_get/set): each set
 * goes through the setter Apple's Settings screens use and notifies their
 * rows. A set marks Apple's preferences file dirty; the core writes it before
 * sleep (rvx_flush). Main Menu and Music Menu items repeat what Settings'
 * toggle does; the clock and the time zone go through Apple's setters. */

#include "runtime/ui/screen.h"
#include "runtime/services/dark.h"
#include "resident/patch.h"
#include "osos-2.0.5.h"
#include "rv_api.h"

/* Settings > Backlight's choices in seconds; -1 is Always On. Apple also knows
 * 15 s, which has no row: with it stored, the Settings list faults on the
 * Backlight row's preview. */
static const struct {
    int16_t seconds;
    uint16_t id;
} backlight[] = {
    {0, BacklightTimer_AlwaysOff}, {2, BacklightTimer_2s},   {5, BacklightTimer_5s},
    {10, BacklightTimer_10s},      {15, BacklightTimer_15s}, {20, BacklightTimer_20s},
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

_Static_assert(RV_STOCK_EQ_COUNT == EQ_PresetCount &&
                   RV_STOCK_LANGUAGE_COUNT == SettingsLanguage_row_count &&
                   RV_STOCK_TIME_ZONE_COUNT == TimeZone_Count &&
                   RV_STOCK_RADIO_REGION_COUNT ==
                       sizeof RadioRegions / sizeof RadioRegions[0],
               "rv_api.h counts of Apple's lists");

/* SettingsModel_SetLanguage returns through ARM code that ends in `mov pc,
 * lr`, so its caller has to be ARM and must not tail-call it. */
static PATCH_ARM __attribute__((noinline, optimize("no-optimize-sibling-calls"))) void
set_language(void *model, u32 index)
{
    NATIVE_CALL(SettingsModel_SetLanguage)(model, index);
    __asm__ volatile("" ::: "memory");
}

/* The row of a Settings > Radio Regions region code in Apple's table; -1 for
 * another code. */
static int radio_row(u32 code)
{
    const uint8_t *regions = (const uint8_t *)ADDR_RadioRegions;
    for (int row = 0; row < RV_STOCK_RADIO_REGION_COUNT; row++)
        if (regions[row * RadioRegion_bytes + RadioRegion_code] == code)
            return row;
    return -1;
}

/* Settings > Time Zone's rows come from a list Apple sorts by map position
 * and keeps while that screen is open. Outside it the core builds the list
 * for one call and frees it after. */
static int zones_open(void)
{
    uint8_t **records = (uint8_t **)ADDR_TimeZone_sorted_records;
    if (*records)
        return 0;
    NATIVE_CALL(TimeZone_BuildSortedList)();
    return *records != NULL;
}

static void zones_close(int built)
{
    if (built)
        NATIVE_CALL(TimeZone_FreeSortedList)();
}

/* The record behind a row of the open list; NULL when the list could not be
 * built. */
static const uint8_t *zone_record(int32_t row)
{
    return NATIVE_CALL(TimeZone_GetSortedRecord)((u32)row);
}

static u32 zone_id(const uint8_t *record)
{
    return RV_FIELD(record, TimeZone_zone_id, uint16_t);
}

static void *browser(void *service)
{
    return RV_FIELD(service, PreferencesService_browser, void *);
}

/* Apple's commits of the clock and the time zone reschedule the alarms. */
static void reschedule_alarms(void)
{
    void *alarms = NATIVE_CALL(AlarmsService_Get)();
    if (alarms) {
        NATIVE_CALL(AlarmsService_AdvancePastAlarms)(alarms);
        NATIVE_CALL(AlarmsService_ScheduleNextAlarm)(alarms);
    }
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

/* Whether the iPod has Settings > Volume Limit > EU Volume Limit. */
static int eu_limited(void)
{
    return ((u32 (*)(void))ADDR_Platform_UsesVolumeWarningPolicy)() != 0;
}

static int locked(void)
{
    void *lock = NATIVE_CALL(ScreenLockService_Get)();
    return lock &&
           NATIVE_CALL(ScreenLockService_GetLockState)(lock) == ScreenLockState_Locked;
}

static int rvx_stock_setting_get(u32 id, int32_t *out)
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
    case RV_STOCK_SETTING_EU_VOLUME_LIMIT:
        if (!eu_limited())
            return NOT_FOUND;
        *out = NATIVE_CALL(Settings_GetEUVolumeLimit)(browser(service)) != 0;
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
                      RV_STOCK_LANGUAGE_COUNT - 1, out);
    case RV_STOCK_SETTING_SORT_BY:
        return choice(pref_get(service, Preference_SortBy), SortBy_First,
                      SortBy_First + 1, out);
    case RV_STOCK_SETTING_AUDIOBOOK_SPEED: {
        int speed = NATIVE_CALL(PreferencesService_GetAudiobookSpeed)(service);
        if (speed < -1 || speed > 1)
            return NOT_FOUND;
        *out = speed;
        return OK;
    }
    case RV_STOCK_SETTING_RADIO_REGION: {
        void *radio = NATIVE_CALL(RadioModel_Get)();
        int row = radio ? radio_row(RV_FIELD(radio, RadioModel_region, uint8_t)) : -1;
        if (row < 0)
            return NOT_FOUND;
        *out = row;
        return OK;
    }
    case RV_STOCK_SETTING_TIME_ZONE: {
        u32 zone = NATIVE_CALL(Preferences_GetTimeZoneId)(browser(service));
        int built = zones_open(), result = NOT_FOUND;
        if (!zone_record(0))
            result = NO_MEMORY;
        for (int32_t row = 0; row < TimeZone_Count; row++) {
            const uint8_t *record = zone_record(row);
            if (!record)
                break;
            if (zone_id(record) == zone) {
                *out = row;
                result = OK;
                break;
            }
        }
        zones_close(built);
        return result;
    }
    }
    return BAD_ARGUMENT;
}

static int rvx_stock_setting_set(u32 id, int32_t value)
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
            return RV_READ_ONLY;
        NATIVE_CALL(App_SetVolumeLimit)(app, (u32)value);
        NATIVE_CALL(App_ApplyVolume)(app, RV_FIELD(volume, Volume_current, u32));
        NATIVE_CALL(SettingsModel_NotifyVolumeLimit)(model);
        return OK;
    case RV_STOCK_SETTING_EU_VOLUME_LIMIT:
        if (value < 0 || value > 1)
            return BAD_ARGUMENT;
        if (!eu_limited())
            return NOT_FOUND;
        /* It also lowers a volume above the new ceiling. */
        NATIVE_CALL(Settings_SetEUVolumeLimit)(browser(service), (u32)value);
        NATIVE_CALL(SettingsModel_NotifyVolumeLimit)(model);
        return OK;
    case RV_STOCK_SETTING_BACKLIGHT:
        /* Settings > Backlight stops the firmware on a value without a row. */
        for (unsigned i = 0; i < sizeof backlight / sizeof *backlight; i++)
            if (backlight[i].seconds == value && backlight[i].id != BacklightTimer_15s) {
                NATIVE_CALL(SettingsModel_SetBacklightTimer)(model, backlight[i].id);
                rvx_backlight_moved(); /* Always Off is not dark */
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
        if (value < 0 || value >= RV_STOCK_LANGUAGE_COUNT)
            return BAD_ARGUMENT;
        set_language(model, (u32)value);
        return OK;
    case RV_STOCK_SETTING_SORT_BY:
        if (value < 0 || value > 1)
            return BAD_ARGUMENT;
        pref_set(service, Preference_SortBy, SortBy_First + (u32)value);
        NATIVE_CALL(SettingsModel_NotifySortBy)(model);
        return OK;
    case RV_STOCK_SETTING_AUDIOBOOK_SPEED: {
        if (value < -1 || value > 1)
            return BAD_ARGUMENT;
        /* As Settings > Audiobooks: store, then apply to the playing track. */
        NATIVE_CALL(PreferencesService_SetAudiobookSpeed)(service, value);
        void *player = NATIVE_CALL(MediaPlayer_GetInstance)();
        if (player)
            NATIVE_CALL(MediaPlayer_ApplyAudiobookSpeed)(player, (int8_t)value);
        return OK;
    }
    case RV_STOCK_SETTING_RADIO_REGION: {
        void *radio = NATIVE_CALL(RadioModel_Get)();
        if (value < 0 || value >= RV_STOCK_RADIO_REGION_COUNT || !radio)
            return BAD_ARGUMENT;
        NATIVE_CALL(RadioModel_SelectRegion)(radio, (u32)value);
        return OK;
    }
    case RV_STOCK_SETTING_TIME_ZONE: {
        void *settings = NATIVE_CALL(DateTimeSettings_Get)();
        if (value < 0 || value >= TimeZone_Count || !settings)
            return BAD_ARGUMENT;
        int built = zones_open();
        if (!zone_record(value)) {
            zones_close(built);
            return NO_MEMORY;
        }
        NATIVE_CALL(DateTimeSettings_SelectTimeZone)(settings, (u32)value);
        zones_close(built);
        reschedule_alarms();
        return OK;
    }
    }
    return BAD_ARGUMENT;
}

/* Settings > Main Menu (0) and Music Menu (1): 0x14-byte rows of item,
 * preference and the checkmark byte; the last row, Reset Menu, has none. */
static uint8_t *menu_rows(unsigned menu)
{
    return (uint8_t *)(menu ? ADDR_MusicMenuSettingsRows : ADDR_MainMenuSettingsRows);
}

static unsigned menu_count(unsigned menu)
{
    return menu ? MusicMenuSettings_row_count : MainMenuSettings_row_count;
}

static uint8_t *menu_row(unsigned menu, unsigned index)
{
    return menu_rows(menu) + index * MenuSettingsRow_bytes;
}

static uint8_t *find_menu_item(u32 item, unsigned *menu)
{
    if (!item)
        return NULL;
    for (unsigned m = 0; m < 2; m++)
        for (unsigned i = 0; i + 1 < menu_count(m); i++)
            if (RV_FIELD(menu_row(m, i), MenuSettingsRow_item, u32) == item) {
                *menu = m;
                return menu_row(m, i);
            }
    return NULL;
}

static int menu_pref_get(void *service, unsigned menu, u32 preference)
{
    return menu ? NATIVE_CALL(PreferencesService_IsMusicMenuItemVisible)(service, preference)
                : NATIVE_CALL(PreferencesService_IsMenuItemVisible)(service, preference);
}

static void menu_pref_set(void *service, unsigned menu, u32 preference, int shown)
{
    if (menu)
        NATIVE_CALL(PreferencesService_SetMusicMenuItemVisible)(service, preference, shown);
    else
        NATIVE_CALL(PreferencesService_SetMenuItemVisible)(service, preference, shown);
}

/* Whether `row` is the Radio row of its menu, which Apple keeps in step with
 * the other menu's Radio row and shows only while a tuner is attached. */
static int radio_menu_row(void *model, unsigned menu, const uint8_t *row)
{
    u32 index = RV_FIELD(model, menu ? SettingsModel_music_radio_row
                                     : SettingsModel_main_radio_row, u32);
    return index + 1 < menu_count(menu) && row == menu_row(menu, index);
}

int rv_stock_menu_item_get(uint32_t item, int32_t *shown)
{
    if (!rvx_ready())
        return RV_NOT_READY;
    void *service = NATIVE_CALL(PreferencesService_Get)();
    unsigned menu = 0;
    uint8_t *row = find_menu_item(item, &menu);
    if (!shown || !service || !row)
        return BAD_ARGUMENT;
    u32 preference = RV_FIELD(row, MenuSettingsRow_preference, u32);
    if (!NATIVE_CALL(MenuItemPreference_Bit)(preference))
        return RV_UNSUPPORTED;
    *shown = menu_pref_get(service, menu, preference) != 0;
    return OK;
}

/* What Settings' toggle does, for an absolute value and without Settings'
 * list on screen: the checkmark, the item, the preference bit and the rows'
 * notification. Rows that share the preference bit change with it, and both
 * Radio rows change together. */
int rv_stock_menu_item_set(rv_extension_handle self, uint32_t item, int32_t shown)
{
    (void)self;
    if (!rvx_ready())
        return RV_NOT_READY;
    void *service = NATIVE_CALL(PreferencesService_Get)();
    void *model = NATIVE_CALL(SettingsModel_GetInstance)();
    unsigned menu = 0;
    uint8_t *row = find_menu_item(item, &menu);
    if (!service || !model || !row || shown < 0 || shown > 1)
        return BAD_ARGUMENT;
    u32 preference = RV_FIELD(row, MenuSettingsRow_preference, u32);
    if (!NATIVE_CALL(MenuItemPreference_Bit)(preference))
        return RV_UNSUPPORTED;
    int radio = radio_menu_row(model, menu, row);
    void *tuner = radio ? NATIVE_CALL(RadioModel_Get)() : NULL;
    int attached = tuner && NATIVE_CALL(RadioModel_IsTunerAttached)(tuner);
    for (unsigned m = 0; m < 2; m++) {
        int changed = 0;
        for (unsigned i = 0; i + 1 < menu_count(m); i++) {
            uint8_t *r = menu_row(m, i);
            int same = m == menu && RV_FIELD(r, MenuSettingsRow_preference, u32) == preference;
            if (!same && !(radio && radio_menu_row(model, m, r)))
                continue;
            RV_FIELD(r, MenuSettingsRow_visible, uint8_t) = (uint8_t)shown;
            /* Through the thunk Settings calls, the hook site extensions see. */
            NATIVE_CALL(MenuItem_SetVisible_thunk)(RV_FIELD(r, MenuSettingsRow_item, u32),
                                                   radio ? shown && attached : (u32)shown);
            menu_pref_set(service, m, RV_FIELD(r, MenuSettingsRow_preference, u32), shown);
            changed = 1;
        }
        if (changed)
            NATIVE_CALL(Model_Notify)(model, Notify_All,
                                      m ? RES_Settings_MusicMenu_Item : RES_Settings_MainMenu_Item);
    }
    return OK;
}

static int leap(unsigned year)
{
    return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
}

/* Whether `t` names a date and time the clock holds: years 2000 to 2099. */
static int valid_date_time(const struct rv_date_time *t)
{
    static const uint8_t days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (t->year < 2000 || t->year > 2099 || t->month < 1 || t->month > 12)
        return 0;
    unsigned last = days[t->month - 1] + (t->month == 2 && leap(t->year));
    return t->day >= 1 && t->day <= last && t->hour < 24 && t->minute < 60 && t->second < 60;
}

int rv_stock_date_time_get(struct rv_date_time *now)
{
    uint8_t date[DateTime_bytes] = {0};
    if (!now)
        return BAD_ARGUMENT;
    NATIVE_CALL(RTC_ReadDateTime)((struct DateTime *)date);
    now->year = RV_FIELD(date, DateTime_year, uint16_t);
    now->month = date[DateTime_month];
    now->day = date[DateTime_day];
    now->hour = date[DateTime_hour];
    now->minute = date[DateTime_minute];
    now->second = date[DateTime_second];
    now->weekday = date[DateTime_weekday];
    return OK;
}

/* As Settings > Date & Time's commit: write the clock, reschedule the
 * alarms. The clock's offset goes into Apple's preferences, which are saved
 * before sleep. A date across the zone's daylight-saving change moves the
 * clock an hour once Apple notices, as after Settings. */
int rv_stock_date_time_set(rv_extension_handle self, const struct rv_date_time *now)
{
    (void)self;
    if (!rvx_ready())
        return RV_NOT_READY;
    void *service = NATIVE_CALL(PreferencesService_Get)();
    if (!now || !service || !valid_date_time(now))
        return BAD_ARGUMENT;
    uint8_t date[DateTime_bytes] = {0};
    date[DateTime_second] = now->second;
    date[DateTime_minute] = now->minute;
    date[DateTime_hour] = now->hour;
    date[DateTime_day] = now->day;
    date[DateTime_month] = now->month;
    RV_FIELD(date, DateTime_year, uint16_t) = now->year;
    NATIVE_CALL(RTC_SetDateTime)((const struct DateTime *)date);
    NATIVE_CALL(Preferences_StoreClockOffset)(browser(service));
    reschedule_alarms();
    return OK;
}

int rv_stock_time_zone(int32_t row, struct rv_time_zone *zone)
{
    if (!rvx_ready())
        return RV_NOT_READY;
    if (!zone || row < 0 || row >= TimeZone_Count)
        return BAD_ARGUMENT;
    int built = zones_open();
    const uint8_t *record = zone_record(row);
    if (!record) {
        zones_close(built);
        return NO_MEMORY;
    }
    u32 id = zone_id(record);
    void *strings = NATIVE_CALL(UI_GetResourceService)();
    const char *city =
        strings ? NATIVE_CALL(ResourceService_GetString)(
                      strings, RV_FIELD(record, TimeZone_city_name, u32))
                : NULL;
    rvx_copy_text(zone->city, sizeof zone->city, city);
    zone->minutes = (int16_t)NATIVE_CALL(TimeZone_GetOffsetMinutes)(id);
    zone->daylight_saving = NATIVE_CALL(TimeZone_IsDSTActive)(id) != 0;
    zone->region = (uint8_t)RV_FIELD(record, TimeZone_region, uint16_t);
    zones_close(built);
    return OK;
}

/* The core's exports (rvx-sdk/core.toml). */

int rv_stock_setting_get(enum rv_stock_setting setting, int32_t *value)
{
    if (!rvx_ready())
        return RV_NOT_READY;
    return rvx_stock_setting_get(setting, value);
}

int rv_stock_setting_set(rv_extension_handle self, enum rv_stock_setting setting,
                         int32_t value)
{
    if (!rvx_ready())
        return RV_NOT_READY;
    (void)self;
    return rvx_stock_setting_set(setting, value);
}
