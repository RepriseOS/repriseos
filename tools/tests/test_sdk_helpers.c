/* SPDX-License-Identifier: GPL-3.0-only */

/* rv_media.h's item texts and numbers and rv_system.h over stand-ins for Apple's calls. */

#undef NDEBUG
#include "rv_media.h"
#include "rv_system.h"
#include "rv_usb.h"
#include <assert.h>
#include <string.h>

static int live, item_ok = 1, stopped;
static const char *stored;
static uint32_t answer, slept;
static uintptr_t methods[128];
static uintptr_t item[MediaItem_bytes / sizeof(uint32_t)];
static _Alignas(8) uint8_t app[App_disk_mode_state + 8];
static uint8_t service, picture;

void *App;

int MediaItem_IsValid(struct MediaItem *view)
{
    (void)view;
    return item_ok;
}

struct NativeString *NativeString_InitEmpty(struct NativeString *string)
{
    live++;
    stored = NULL;
    return string;
}

struct NativeString *NativeString_Destroy(struct NativeString *string)
{
    live--;
    return string;
}

char *NativeString_GetUtf8(struct NativeString *string)
{
    (void)string;
    return (char *)stored;
}

uint32_t rv_copy_utf8(char *out, uint32_t capacity, const char *text)
{
    if (!capacity)
        return 0;
    uint32_t length = text ? (uint32_t)strlen(text) : 0;
    if (length >= capacity)
        length = capacity - 1;
    memcpy(out, text ? text : "", length);
    out[length] = 0;
    return length;
}

void *MediaPlayer_GetInstance(void)
{
    return &service;
}

void MediaPlayer_Stop(void *player)
{
    stopped += player == &service;
}

uint32_t Clock_GetMicroseconds(void)
{
    return 0xfffffff0u;
}

void Scheduler_YieldOrDelay(uint32_t delay)
{
    slept = delay;
}

void *UI_GetResourceService(void)
{
    return &service;
}

void *ResourceService_GetBitmap(void *from, uint32_t id)
{
    return from == &service && id == RES_System_ScrollbarTop_Image ? &picture : NULL;
}

static void copy_title(const void *view, struct NativeString *string)
{
    (void)view, (void)string;
    stored = "A title";
}

static void copy_nothing(const void *view, struct NativeString *string)
{
    (void)view, (void)string;
}

static uint32_t get_number(const void *view)
{
    (void)view;
    return answer;
}

static void set(uint32_t slot, void *method)
{
    methods[slot / sizeof(void *)] = (uintptr_t)method;
}

static void test_texts(void)
{
    char out[8];
    memset(out, 'x', sizeof out);
    assert(rv_media_item_text(item, RV_MEDIA_TEXT_TITLE, out, sizeof out) == 7);
    assert(!strcmp(out, "A title") && !live);
    assert(rv_media_item_text(item, RV_MEDIA_TEXT_TITLE, out, 4) == 3);
    assert(!strcmp(out, "A t") && !live);
    assert(!rv_media_item_text(item, RV_MEDIA_TEXT_ARTIST, out, sizeof out) && !*out);
    out[0] = 'x';
    assert(!rv_media_item_text(item, (enum rv_media_text)99, out, sizeof out) && !*out);
    out[0] = 'x', item_ok = 0;
    assert(!rv_media_item_text(item, RV_MEDIA_TEXT_TITLE, out, sizeof out) && !*out);
    assert(!rv_media_item_text(NULL, RV_MEDIA_TEXT_TITLE, out, sizeof out));
    item_ok = 1;
    assert(!live);
}

static void test_numbers(void)
{
    static const struct {
        enum rv_media_number number;
        uint32_t slot, mask;
    } rows[] = {
        {RV_MEDIA_NUMBER_DURATION_MS, MediaItem_duration_method, ~0u},
        {RV_MEDIA_NUMBER_YEAR, MediaItem_year_method, 0xffff},
        {RV_MEDIA_NUMBER_TRACK, MediaItem_track_number_method, 0xffff},
        {RV_MEDIA_NUMBER_DISC, MediaItem_disc_number_method, 0xffff},
        {RV_MEDIA_NUMBER_PLAY_COUNT, MediaItem_play_count_method, ~0u},
        {RV_MEDIA_NUMBER_SKIP_COUNT, MediaItem_skip_count_method, ~0u},
        {RV_MEDIA_NUMBER_BITRATE, MediaItem_bitrate_method, 0xffff},
        {RV_MEDIA_NUMBER_FILE_SIZE, MediaItem_file_size_method, ~0u},
        {RV_MEDIA_NUMBER_CHAPTER_COUNT, MediaItem_chapter_count_method, ~0u},
    };

    for (uint32_t i = 0; i < sizeof rows / sizeof *rows; i++) {
        /* Only this getter is there, so a wrong slot crashes. */
        memset(methods, 0, sizeof methods);
        set(rows[i].slot, get_number);
        answer = 0x12345678u;
        assert(rv_media_item_number(item, rows[i].number) == (answer & rows[i].mask));
        item_ok = 0;
        assert(!rv_media_item_number(item, rows[i].number));
        item_ok = 1;
    }
    memset(methods, 0, sizeof methods);
    set(MediaItem_rating_method, get_number);
    answer = 80;
    assert(rv_media_item_number(item, RV_MEDIA_NUMBER_RATING) == 80);
    answer = 101;
    assert(!rv_media_item_number(item, RV_MEDIA_NUMBER_RATING));
    answer = (uint32_t)-20;
    assert(!rv_media_item_number(item, RV_MEDIA_NUMBER_RATING));
    assert(!rv_media_item_number(NULL, RV_MEDIA_NUMBER_RATING));
    assert(!rv_media_item_number(item, (enum rv_media_number)99));
}

static void test_system(void)
{
    assert(rv_clock_us() == 0xfffffff0u);
    rv_task_sleep(5);
    assert(slept == 5);
    assert(rv_stock_bitmap(RES_System_ScrollbarTop_Image) == &picture);
    assert(!rv_stock_bitmap(1));
    rv_player_stop();
    assert(stopped == 1);
    assert(!rv_disk_mode_active());
    App = app;
    for (int state = DiskModeState_Idle; state <= DiskModeState_Reloading; state++) {
        app[App_disk_mode_state] = (uint8_t)state;
        assert(rv_disk_mode_active() == (state != DiskModeState_Idle));
    }
}

static void disk_command(const char *command, enum rv_usb_disk_command kind, uint32_t first,
                         uint32_t count)
{
    uint8_t cbw[31] = "USBC";
    uint32_t at, n;
    memcpy(cbw + 15, command, 16);
    assert(rv_usb_disk_command(cbw, &at, &n) == kind && at == first && n == count);
}

static void test_disk_commands(void)
{
    disk_command("\x2a\0\x00\x01\x02\x03\0\x01\x04\0\0\0\0\0\0", RV_USB_DISK_WRITES, 0x10203, 0x104);
    disk_command("\xaa\0\x00\x01\x02\x03\0\0\x01\x04\0\0\0\0\0", RV_USB_DISK_WRITES, 0x10203, 0x104);
    disk_command("\x8a\0\0\0\0\0\x00\x01\x02\x03\0\0\x01\x04\0", RV_USB_DISK_WRITES, 0x10203, 0x104);
    disk_command("\x8a\0\0\0\0\1\x00\x01\x02\x03\0\0\x01\x04\0", RV_USB_DISK_OTHER, 0, 0);
    disk_command("\x0a\xe1\x02\x03\0\0\0\0\0\0\0\0\0\0\0", RV_USB_DISK_WRITES, 0x10203, 256);
    disk_command("\x28\0\x00\x01\x02\x03\0\x01\x04\0\0\0\0\0\0", RV_USB_DISK_READS, 0, 0);
    disk_command("\x42\0\0\0\0\0\0\0\x18\0\0\0\0\0\0", RV_USB_DISK_OTHER, 0, 0);
    disk_command("\xc6\0\0\0\0\0\0\0\0\0\0\0\0\0\0", RV_USB_DISK_OTHER, 0, 0);
}

int main(void)
{
    RV_FIELD(item, 0, void *) = methods;
    RV_FIELD(item, MediaItem_record, void *) = &service;
    set(MediaItem_title_method, copy_title);
    set(MediaItem_artist_method, copy_nothing);
    test_texts();
    test_numbers();
    test_system();
    test_disk_commands();
    return 0;
}
