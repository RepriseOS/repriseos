/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdint.h>
#include <string.h>
/* The runtime's layout assertions assume 32-bit pointers. */
#define _Static_assert(...)
#define REPRISE_PATCH_H
#define PATCH_ARM
#define optimize(...)
#include "../../../core/runtime/ui/screen.h"
#include "../../../rvx-sdk/osos-2.0.5.h"
#include "../../../rvx-sdk/rv_api.h"
#include "../../../rvx-sdk/rv_menus.h"
#undef _Static_assert

/* Apple's objects as plain bytes at the symbols header's offsets. */
static uint8_t service[0x100], model[0x400], radio[0xa0], player[4], settings[4], alarms[4];
static void *browser_object = (void *)0x1;
static void *fake_app = (void *)0x2;

/* Main Menu rows 3 and 17 share 0x8231, row 8 is Radio, row 21 Rentals has no
 * bit, the last row is Reset Menu. Music row 7 is Radio. */
static uint8_t main_rows[34 * 0x14], music_rows[13 * 0x14];
static uint8_t visible[128];
static uint32_t item_shown[64], item_calls, notify_main, notify_music;
static int tuner;

static const uint32_t radio_regions[5][2] = {
    {0x0dad0bb5, 1}, {0x0dad0bb6, 0xb}, {0x0dad0bb7, 4}, {0x0dad0bb8, 2}, {0x0dad0bb9, 3}};

static uint8_t zone_table[205 * 0x14], *zones_sorted;
static unsigned zone_builds, zone_frees, selected_zone_row = 999;
static int zone_alloc_fails;
static uint32_t zone_preference;

static int8_t audiobook_speed, applied_speed = 99;
static uint8_t clock_now[DateTime_bytes];
static unsigned clock_offsets, reschedules;

#undef ADDR_App
#define ADDR_App ((uintptr_t)&fake_app)
#undef ADDR_MainMenuSettingsRows
#define ADDR_MainMenuSettingsRows ((uintptr_t)main_rows)
#undef ADDR_MusicMenuSettingsRows
#define ADDR_MusicMenuSettingsRows ((uintptr_t)music_rows)
#undef ADDR_RadioRegions
#define ADDR_RadioRegions ((uintptr_t)radio_regions)
#undef ADDR_TimeZone_sorted_records
#define ADDR_TimeZone_sorted_records ((uintptr_t)&zones_sorted)
#undef NATIVE_CALL
#define NATIVE_CALL(name) fake_##name

#define STUB(name, ...)                                                                        \
    static void fake_##name(__VA_ARGS__)                                                       \
    {                                                                                          \
        assert(!"unexpected " #name);                                                          \
    }
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
STUB(App_ApplyVolume, void *a, uint32_t b)
STUB(App_SetVolumeLimit, void *a, uint32_t b)
STUB(DateTimeSettings_Toggle24HourClock, void *a)
STUB(DateTimeSettings_ToggleDaylightSaving, void *a)
STUB(DateTimeSettings_ToggleTimeInTitle, void *a)
STUB(PreferencesService_SetBrightness, void *a, uint32_t b)
STUB(SettingsModel_NotifyBrightness, void *a)
STUB(SettingsModel_NotifyClicker, void *a)
STUB(SettingsModel_NotifyRepeat, void *a)
STUB(SettingsModel_NotifyShuffle, void *a)
STUB(SettingsModel_NotifySortBy, void *a)
STUB(SettingsModel_NotifySoundCheck, void *a)
STUB(SettingsModel_SelectEQMenuIndex, void *a, uint32_t b)
STUB(SettingsModel_SetLanguage, void *a, uint32_t b)
#pragma GCC diagnostic pop

static void fake_SettingsModel_NotifyVolumeLimit(void *m) { (void)m; }
static uint32_t eu_region, eu_limit;

static uint32_t fake_Platform_UsesVolumeWarningPolicy(void) { return eu_region; }
static uint8_t fake_Settings_GetEUVolumeLimit(void *b) { (void)b; return (uint8_t)eu_limit; }
static void fake_Settings_SetEUVolumeLimit(void *b, uint32_t on) { (void)b; eu_limit = on; }
#undef ADDR_Platform_UsesVolumeWarningPolicy
#define ADDR_Platform_UsesVolumeWarningPolicy fake_Platform_UsesVolumeWarningPolicy

static uint32_t backlight_set;
static int backlight_looks;
void rvx_backlight_moved(void)
{
    backlight_looks++;
}

static void fake_SettingsModel_SetBacklightTimer(void *m, uint32_t id)
{
    (void)m;
    backlight_set = id;
}

static void *fake_PreferencesService_Get(void) { return service; }
static void *fake_SettingsModel_GetInstance(void) { return model; }
static int volume_gets;
static uint32_t ceiling(void *v) { (void)v; return 100; }
static uint8_t volume_methods[0x100];
static void *volume = volume_methods;
static void *fake_Volume_Get(void) { volume_gets++; return &volume; }
static void *fake_MediaPlayer_GetInstance(void) { return player; }
static void *fake_RadioModel_Get(void) { return radio; }
static void *fake_DateTimeSettings_Get(void) { return settings; }
static void *fake_AlarmsService_Get(void) { return alarms; }
static void *fake_UI_GetResourceService(void) { return service; }
static int combination_lock;
static void *fake_ScreenLockService_Get(void)
{
    return combination_lock ? &combination_lock : NULL;
}
static int fake_ScreenLockService_GetLockState(void *s)
{
    (void)s;
    return ScreenLockState_Locked;
}
static uint32_t fake_Volume_GetLimit(void *v) { (void)v; return 0; }
static uint32_t fake_PreferencesService_GetBrightness(void *s) { (void)s; return 0; }
static int fake_SettingsModel_GetLanguageIndex(void *m) { (void)m; return 0; }
static int fake_RTC_GetZoneOffsets(int16_t *zone, uint8_t *dst)
{
    *zone = 0;
    *dst = 0;
    return 1;
}

static int fake_PreferencesService_GetAudiobookSpeed(void *s)
{
    assert(s == service);
    return audiobook_speed;
}

static void fake_PreferencesService_SetAudiobookSpeed(void *s, int speed)
{
    assert(s == service);
    audiobook_speed = (int8_t)speed;
}

static int fake_MediaPlayer_ApplyAudiobookSpeed(void *p, int8_t speed)
{
    assert(p == player);
    applied_speed = speed;
    return 0;
}

static void fake_RadioModel_SelectRegion(void *m, uint32_t row)
{
    assert(m == radio && row < 5);
    radio[RadioModel_region] = (uint8_t)radio_regions[row][1];
}

static int fake_RadioModel_IsTunerAttached(void *m)
{
    assert(m == radio);
    return tuner;
}

/* Every preference has its own bit but Rentals, which has none. */
static uint32_t fake_MenuItemPreference_Bit(uint32_t preference)
{
    assert(preference >= 0x8200 && preference < 0x8280);
    return preference != 0x823d;
}

static int fake_PreferencesService_IsMenuItemVisible(void *s, uint32_t preference)
{
    assert(s == service && preference < 0x8240);
    return visible[preference - 0x8200];
}

static int fake_PreferencesService_IsMusicMenuItemVisible(void *s, uint32_t preference)
{
    assert(s == service && preference >= 0x8240);
    return visible[preference - 0x8200];
}

static void set_bit(uint32_t preference, int shown)
{
    visible[preference - 0x8200] = (uint8_t)shown;
}

static void fake_PreferencesService_SetMenuItemVisible(void *s, uint32_t preference, int visible)
{
    assert(s == service && preference < 0x8240);
    set_bit(preference, visible);
}

static void fake_PreferencesService_SetMusicMenuItemVisible(void *s, uint32_t preference,
                                                           int visible)
{
    assert(s == service && preference >= 0x8240);
    set_bit(preference, visible);
}

static int fake_MenuItem_SetVisible_thunk(uint32_t item, uint32_t shown)
{
    item_shown[item & 63] = shown;
    item_calls++;
    return 0;
}

static void fake_Model_Notify(void *m, uint32_t type, uint32_t property)
{
    assert(m == model && type == Notify_All);
    if (property == RES_Settings_MainMenu_Item)
        notify_main++;
    else if (property == RES_Settings_MusicMenu_Item)
        notify_music++;
    else
        assert(!"notify");
}

static int fake_RTC_ReadDateTime(struct DateTime *out)
{
    memcpy(out, clock_now, sizeof clock_now);
    return 1;
}

static int fake_RTC_SetDateTime(const struct DateTime *date)
{
    memcpy(clock_now, date, sizeof clock_now);
    return 0;
}

static void fake_Preferences_StoreClockOffset(void *b)
{
    assert(b == browser_object);
    clock_offsets++;
}

static int fake_AlarmsService_AdvancePastAlarms(void *s)
{
    assert(s == alarms);
    return 0;
}

static int fake_AlarmsService_ScheduleNextAlarm(void *s)
{
    assert(s == alarms);
    reschedules++;
    return 0;
}

static uint32_t fake_Preferences_GetTimeZoneId(void *b)
{
    assert(b == browser_object);
    return zone_preference;
}

static void fake_TimeZone_BuildSortedList(void)
{
    if (!zones_sorted && !zone_alloc_fails) {
        zones_sorted = zone_table;
        zone_builds++;
    }
}

static void fake_TimeZone_FreeSortedList(void)
{
    assert(zones_sorted);
    zones_sorted = NULL;
    zone_frees++;
}

static const void *fake_TimeZone_GetSortedRecord(uint32_t row)
{
    return zones_sorted && row < 205 ? zones_sorted + row * TimeZone_bytes : NULL;
}

static void fake_DateTimeSettings_SelectTimeZone(void *s, uint32_t row)
{
    assert(s == settings && zones_sorted && row < 205);
    selected_zone_row = row;
    zone_preference = RV_FIELD(zones_sorted + row * TimeZone_bytes, TimeZone_zone_id, uint16_t);
}

static int fake_TimeZone_GetOffsetMinutes(uint32_t zone)
{
    return (int)zone * 15 - 720;
}

static int fake_TimeZone_IsDSTActive(uint32_t zone)
{
    return zone & 1;
}

/* 46 ASCII bytes and a two-byte character: 48 bytes plus the NUL. */
static char long_city[] = "Aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\xc3\xa9";

static char *fake_ResourceService_GetString(void *s, uint32_t id)
{
    assert(s == service);
    return id == 0x77 ? long_city : "Calgary";
}

static int started;
int rvx_ready(void) { return started; }

#include "../../../core/runtime/libraries/settings/settings.c"

static void row(uint8_t *rows, unsigned index, uint32_t item, uint32_t preference)
{
    RV_FIELD(rows + index * 0x14, MenuSettingsRow_item, uint32_t) = item;
    RV_FIELD(rows + index * 0x14, MenuSettingsRow_preference, uint32_t) = preference;
}

static uint8_t checked(const uint8_t *rows, unsigned index)
{
    return rows[index * 0x14 + MenuSettingsRow_visible];
}

static void setup(void)
{
    RV_FIELD(service, PreferencesService_browser, void *) = browser_object;
    for (unsigned i = 0; i < 33; i++)
        row(main_rows, i, 0x0dad0700 + i, 0x8200 + i);
    row(main_rows, 3, RV_MAIN_PLAYLISTS, 0x8231);
    row(main_rows, 8, RV_MAIN_RADIO, 0x8233);
    row(main_rows, 14, RV_MAIN_PODCASTS, 0x8236);
    row(main_rows, 17, RV_MAIN_VIDEO_PLAYLISTS, 0x8231);
    row(main_rows, 21, RV_MAIN_RENTALS, 0x823d);
    row(main_rows, 33, 0, 0);
    for (unsigned i = 0; i < 12; i++)
        row(music_rows, i, 0x0dad0800 + i, 0x8240 + i);
    row(music_rows, 7, RV_MUSIC_RADIO, 0x8248);
    row(music_rows, 8, RV_MUSIC_GENRES, 0x8249);
    row(music_rows, 12, 0x0dad0899, 0x8230);
    RV_FIELD(model, SettingsModel_main_radio_row, uint32_t) = 8;
    RV_FIELD(model, SettingsModel_music_radio_row, uint32_t) = 7;
    for (unsigned i = 0; i < 205; i++) {
        uint8_t *r = zone_table + i * TimeZone_bytes;
        RV_FIELD(r, TimeZone_city_name, uint32_t) = i == 7 ? 0x77 : 0x10;
        RV_FIELD(r, TimeZone_region, uint16_t) = 1 + i % 8;
        RV_FIELD(r, TimeZone_zone_id, uint16_t) = (uint16_t)(300 + i);
    }
}

static void test_audiobook_speed(void)
{
    int32_t v = 0;
    assert(rvx_stock_setting_set(RV_STOCK_SETTING_AUDIOBOOK_SPEED, 2) == BAD_ARGUMENT);
    assert(rvx_stock_setting_set(RV_STOCK_SETTING_AUDIOBOOK_SPEED, -2) == BAD_ARGUMENT);
    assert(applied_speed == 99);
    assert(rvx_stock_setting_set(RV_STOCK_SETTING_AUDIOBOOK_SPEED, -1) == OK);
    assert(audiobook_speed == -1 && applied_speed == -1);
    assert(rvx_stock_setting_get(RV_STOCK_SETTING_AUDIOBOOK_SPEED, &v) == OK && v == -1);
    audiobook_speed = 5;
    assert(rvx_stock_setting_get(RV_STOCK_SETTING_AUDIOBOOK_SPEED, &v) == NOT_FOUND);
}

static void test_radio_region(void)
{
    int32_t v = 0;
    radio[RadioModel_region] = 1;
    assert(rvx_stock_setting_get(RV_STOCK_SETTING_RADIO_REGION, &v) == OK && v == 0);
    assert(rvx_stock_setting_set(RV_STOCK_SETTING_RADIO_REGION, 5) == BAD_ARGUMENT);
    assert(rvx_stock_setting_set(RV_STOCK_SETTING_RADIO_REGION, -1) == BAD_ARGUMENT);
    for (int32_t r = 0; r < 5; r++) {
        assert(rvx_stock_setting_set(RV_STOCK_SETTING_RADIO_REGION, r) == OK);
        assert(rvx_stock_setting_get(RV_STOCK_SETTING_RADIO_REGION, &v) == OK && v == r);
    }
    assert(radio[RadioModel_region] == 3);
    radio[RadioModel_region] = 0x99;
    assert(rvx_stock_setting_get(RV_STOCK_SETTING_RADIO_REGION, &v) == NOT_FOUND);
}

static void test_time_zone(void)
{
    int32_t v = -1;
    unsigned scheduled = reschedules;
    assert(rvx_stock_setting_set(RV_STOCK_SETTING_TIME_ZONE, 205) == BAD_ARGUMENT);
    assert(rvx_stock_setting_set(RV_STOCK_SETTING_TIME_ZONE, -1) == BAD_ARGUMENT);
    assert(selected_zone_row == 999 && zone_builds == 0);
    /* Outside Settings > Time Zone each call builds the list and frees it. */
    assert(rvx_stock_setting_set(RV_STOCK_SETTING_TIME_ZONE, 10) == OK);
    assert(selected_zone_row == 10 && zone_preference == 310 && !zones_sorted);
    assert(zone_builds == 1 && zone_frees == 1 && reschedules == scheduled + 1);
    assert(rvx_stock_setting_get(RV_STOCK_SETTING_TIME_ZONE, &v) == OK && v == 10);
    assert(!zones_sorted && zone_frees == 2);
    zone_preference = 9999;
    assert(rvx_stock_setting_get(RV_STOCK_SETTING_TIME_ZONE, &v) == NOT_FOUND);
    /* The open screen's list stays. */
    zones_sorted = zone_table;
    zone_preference = 304;
    assert(rvx_stock_setting_get(RV_STOCK_SETTING_TIME_ZONE, &v) == OK && v == 4);
    assert(zones_sorted == zone_table && zone_frees == 3);
    zones_sorted = NULL;
    zone_alloc_fails = 1;
    assert(rvx_stock_setting_set(RV_STOCK_SETTING_TIME_ZONE, 3) == NO_MEMORY);
    assert(rvx_stock_setting_get(RV_STOCK_SETTING_TIME_ZONE, &v) == NO_MEMORY);
    struct rv_time_zone none;
    assert(rv_stock_time_zone(3, &none) == NO_MEMORY);
    assert(zone_frees == 3 && selected_zone_row == 10);
    zone_alloc_fails = 0;

    struct rv_time_zone z;
    assert(rv_stock_time_zone(205, &z) == BAD_ARGUMENT);
    assert(rv_stock_time_zone(-1, &z) == BAD_ARGUMENT);
    assert(rv_stock_time_zone(0, NULL) == BAD_ARGUMENT);
    assert(rv_stock_time_zone(2, &z) == OK);
    assert(!strcmp(z.city, "Calgary") && z.minutes == 302 * 15 - 720);
    assert(z.daylight_saving == 0 && z.region == 3 && !zones_sorted);
    /* A character cut by the end of the buffer is dropped whole. */
    assert(rv_stock_time_zone(7, &z) == OK);
    assert(strlen(z.city) == 46 && z.daylight_saving == 1);
}

static void test_menu_items(void)
{
    int32_t v = -1;
    assert(rv_stock_menu_item_get(0x1234, &v) == BAD_ARGUMENT);
    assert(rv_stock_menu_item_get(0, &v) == BAD_ARGUMENT);
    assert(rv_stock_menu_item_get(RV_MAIN_PODCASTS, NULL) == BAD_ARGUMENT);
    assert(rv_stock_menu_item_set(NULL, RV_MAIN_PODCASTS, 2) == BAD_ARGUMENT);
    assert(rv_stock_menu_item_get(RV_MAIN_RENTALS, &v) == RV_UNSUPPORTED);
    assert(rv_stock_menu_item_set(NULL, RV_MAIN_RENTALS, 1) == RV_UNSUPPORTED);
    assert(item_calls == 0 && notify_main == 0);

    main_rows[5 * 0x14 + MenuSettingsRow_visible] = 1;
    assert(rv_stock_menu_item_set(NULL, RV_MAIN_PODCASTS, 1) == OK);
    assert(checked(main_rows, 14) == 1 && item_shown[RV_MAIN_PODCASTS & 63] == 1);
    assert(item_calls == 1);
    assert(rv_stock_menu_item_get(RV_MAIN_PODCASTS, &v) == OK && v == 1);
    assert(notify_main == 1 && notify_music == 0);

    /* Playlists and Video Playlists share their preference. */
    assert(rv_stock_menu_item_set(NULL, RV_MAIN_VIDEO_PLAYLISTS, 1) == OK);
    assert(checked(main_rows, 3) == 1 && checked(main_rows, 17) == 1);
    assert(rv_stock_menu_item_get(RV_MAIN_PLAYLISTS, &v) == OK && v == 1);
    unsigned calls = item_calls;
    assert(rv_stock_menu_item_set(NULL, RV_MAIN_PLAYLISTS, 0) == OK);
    assert(checked(main_rows, 3) == 0 && checked(main_rows, 17) == 0);
    assert(item_calls == calls + 2 && notify_music == 0);
    assert(item_shown[RV_MAIN_VIDEO_PLAYLISTS & 63] == 0);

    /* Both Radio rows change together; the items show only with a tuner. */
    unsigned main_before = notify_main, music_before = notify_music;
    calls = item_calls;
    assert(rv_stock_menu_item_set(NULL, RV_MAIN_RADIO, 1) == OK);
    assert(item_calls == calls + 2);
    assert(checked(main_rows, 8) == 1 && checked(music_rows, 7) == 1);
    assert(item_shown[RV_MAIN_RADIO & 63] == 0 && item_shown[RV_MUSIC_RADIO & 63] == 0);
    assert(rv_stock_menu_item_get(RV_MUSIC_RADIO, &v) == OK && v == 1);
    assert(notify_main == main_before + 1 && notify_music == music_before + 1);
    tuner = 1;
    assert(rv_stock_menu_item_set(NULL, RV_MUSIC_RADIO, 1) == OK);
    assert(item_shown[RV_MAIN_RADIO & 63] == 1 && item_shown[RV_MUSIC_RADIO & 63] == 1);

    main_before = notify_main;
    assert(rv_stock_menu_item_set(NULL, RV_MUSIC_GENRES, 0) == OK);
    assert(checked(music_rows, 8) == 0 && notify_main == main_before);
    /* Rows outside the item's preference keep their checkmarks. */
    assert(checked(main_rows, 5) == 1 && checked(main_rows, 4) == 0);
    for (unsigned i = 0; i < 12; i++)
        assert(checked(music_rows, i) == (i == 7));
    assert(rv_stock_menu_item_get(RV_MUSIC_GENRES, &v) == OK && v == 0);
    /* Reset Menu is no item. */
    assert(rv_stock_menu_item_set(NULL, 0x0dad0899, 1) == BAD_ARGUMENT);
}

static int set_date(uint16_t year, uint8_t month, uint8_t day, uint8_t hour, uint8_t minute,
                    uint8_t second)
{
    struct rv_date_time t = {year, month, day, hour, minute, second, 0};
    return rv_stock_date_time_set(NULL, &t);
}

static void test_date_time(void)
{
    assert(rv_stock_date_time_set(NULL, NULL) == BAD_ARGUMENT);
    assert(rv_stock_date_time_get(NULL) == BAD_ARGUMENT);
    assert(set_date(1999, 12, 31, 0, 0, 0) == BAD_ARGUMENT);
    assert(set_date(2100, 1, 1, 0, 0, 0) == BAD_ARGUMENT);
    assert(set_date(2027, 0, 1, 0, 0, 0) == BAD_ARGUMENT);
    assert(set_date(2027, 13, 1, 0, 0, 0) == BAD_ARGUMENT);
    assert(set_date(2027, 1, 0, 0, 0, 0) == BAD_ARGUMENT);
    assert(set_date(2027, 1, 32, 0, 0, 0) == BAD_ARGUMENT);
    assert(set_date(2027, 2, 29, 0, 0, 0) == BAD_ARGUMENT);
    assert(set_date(2027, 4, 31, 0, 0, 0) == BAD_ARGUMENT);
    assert(set_date(2027, 1, 1, 24, 0, 0) == BAD_ARGUMENT);
    assert(set_date(2027, 1, 1, 0, 60, 0) == BAD_ARGUMENT);
    assert(set_date(2027, 1, 1, 0, 0, 60) == BAD_ARGUMENT);
    assert(clock_offsets == 0);

    unsigned scheduled = reschedules;
    assert(set_date(2028, 2, 29, 23, 59, 30) == OK);
    assert(set_date(2000, 2, 29, 0, 0, 0) == OK);
    assert(set_date(2099, 12, 31, 23, 59, 59) == OK);
    assert(clock_offsets == 3 && reschedules == scheduled + 3);
    clock_now[DateTime_weekday] = 4;
    struct rv_date_time t;
    assert(rv_stock_date_time_get(&t) == OK);
    assert(t.year == 2099 && t.month == 12 && t.day == 31);
    assert(t.hour == 23 && t.minute == 59 && t.second == 59 && t.weekday == 4);
}

/* While the iPod starts every call answers without touching Apple's objects. */
static void test_before_ready(void)
{
    int32_t v = 7;
    struct rv_time_zone zone;
    struct rv_date_time now = {.year = 2026, .month = 1, .day = 1};
    assert(rv_stock_setting_get(RV_STOCK_SETTING_CLOCK_24H, &v) == RV_NOT_READY);
    assert(rv_stock_setting_set(NULL, RV_STOCK_SETTING_CLOCK_24H, 1) == RV_NOT_READY);
    assert(rv_stock_menu_item_get(RV_MAIN_PODCASTS, &v) == RV_NOT_READY);
    assert(rv_stock_menu_item_set(NULL, RV_MAIN_PODCASTS, 1) == RV_NOT_READY);
    assert(rv_stock_date_time_set(NULL, &now) == RV_NOT_READY);
    assert(rv_stock_time_zone(2, &zone) == RV_NOT_READY);
    assert(v == 7 && !volume_gets);
    started = 1;
}

static void test_eu_volume_limit(void)
{
    int32_t v = 7;
    eu_region = 0;
    assert(rv_stock_setting_get(RV_STOCK_SETTING_EU_VOLUME_LIMIT, &v) == RV_NOT_FOUND);
    assert(rv_stock_setting_set(NULL, RV_STOCK_SETTING_EU_VOLUME_LIMIT, 1) ==
           RV_NOT_FOUND);
    assert(v == 7 && !eu_limit);
    eu_region = 1;
    assert(rv_stock_setting_set(NULL, RV_STOCK_SETTING_EU_VOLUME_LIMIT, 2) ==
           RV_BAD_ARGUMENT);
    assert(rv_stock_setting_set(NULL, RV_STOCK_SETTING_EU_VOLUME_LIMIT, 1) == RV_OK);
    assert(rv_stock_setting_get(RV_STOCK_SETTING_EU_VOLUME_LIMIT, &v) == RV_OK);
    assert(v == 1 && eu_limit == 1);
    assert(rv_stock_setting_set(NULL, RV_STOCK_SETTING_EU_VOLUME_LIMIT, 0) == RV_OK);
    assert(!eu_limit);
}

static void test_volume_limit_locked(void)
{
    uint32_t (*method)(void *) = ceiling;
    memcpy(volume_methods + Volume_ceiling_method, &method, sizeof method);
    combination_lock = 1;
    assert(rv_stock_setting_set(NULL, RV_STOCK_SETTING_VOLUME_LIMIT, 0) == RV_READ_ONLY);
    combination_lock = 0;
}

/* Settings > Backlight has no row for 15 s. */
static void test_backlight(void)
{
    assert(rvx_stock_setting_set(RV_STOCK_SETTING_BACKLIGHT, 15) == BAD_ARGUMENT);
    assert(rvx_stock_setting_set(RV_STOCK_SETTING_BACKLIGHT, 3) == BAD_ARGUMENT);
    assert(!backlight_set);
    assert(rvx_stock_setting_set(RV_STOCK_SETTING_BACKLIGHT, 20) == OK);
    assert(backlight_set == BacklightTimer_20s && backlight_looks == 1);
}

int main(void)
{
    setup();
    test_before_ready();
    test_audiobook_speed();
    test_radio_region();
    test_time_zone();
    test_menu_items();
    test_date_time();
    test_volume_limit_locked();
    test_eu_volume_limit();
    test_backlight();
    int32_t v;
    assert(rvx_stock_setting_get(RV_STOCK_SETTING_EU_VOLUME_LIMIT + 1, &v) == BAD_ARGUMENT);
    assert(rvx_stock_setting_get(RV_STOCK_SETTING_NONE, &v) == BAD_ARGUMENT);
    assert(rvx_stock_setting_set(RV_STOCK_SETTING_EU_VOLUME_LIMIT + 1, 0) == BAD_ARGUMENT);
    return 0;
}
