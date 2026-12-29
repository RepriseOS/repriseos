/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
/* Native layout assertions assume 32-bit pointers; this fixture runs on the host. */
#define _Static_assert(...)
#include "../../../core/apple/osos.h"
#undef _Static_assert
#include "../../../core/resident/panic/recovery.h"
#include "../../../core/resident/settings/store.h"

static struct reprise_crash_record retained;
static struct panic_trace retained_trace;
#undef REPRISE_CRASH_TRACE
#define REPRISE_CRASH_TRACE (&retained_trace)
static uint32_t wheel[8], wheel_buttons, wheel_pins;
static int hold_locked;
static unsigned hold_reads;
static uint32_t wheel_time;
static int wheel_timer_running;
static unsigned committed_syncs, writes;
static int fail_write, fail_read, fail_open, fail_directory, short_write;
static uint32_t partial_write;

struct file {
    char path[40], data[2048];
    uint32_t bytes, cursor;
};
static struct file files[128];
static unsigned file_count;

static struct file *find_file(const char *path)
{
    for (unsigned i = 0; i < file_count; i++)
        if (!strcmp(files[i].path, path))
            return &files[i];
    return NULL;
}

static int fake_open(const struct osos_path *path, uint32_t mode, void **handle)
{
    if (fail_open)
        return -99;
    struct file *f = find_file(path->text);
    if (mode == 1 && !f)
        return -43;
    if (mode == 2) {
        assert(!f); /* Recovery only creates files. */
        assert(file_count < sizeof files / sizeof *files);
        f = &files[file_count++];
        strcpy(f->path, path->text);
        writes++;
    }
    f->cursor = 0;
    *handle = f;
    return 0;
}

static int fake_read(void *handle, void *data, uint32_t bytes, uint32_t *read)
{
    struct file *f = handle;
    *read = 0;
    if (fail_read)
        return -99;
    if (f->cursor == f->bytes)
        return -39;
    if (bytes > f->bytes - f->cursor)
        bytes = f->bytes - f->cursor;
    memcpy(data, f->data + f->cursor, bytes);
    f->cursor += bytes;
    *read = bytes;
    return 0;
}

static int fake_write(void *handle, const void *data, uint32_t bytes, uint32_t *written)
{
    struct file *f = handle;
    assert(bytes < sizeof f->data);
    if ((fail_write || short_write) && partial_write < bytes)
        bytes = partial_write;
    memcpy(f->data, data, bytes);
    f->bytes = bytes;
    *written = bytes;
    return fail_write ? -1 : 0;
}

static void fake_close(void *handle)
{
    assert(handle);
}

/* The store holds one record, the crash marks. */
static struct reprise_crash_mark stored_marks[REPRISE_CRASH_MARKS];
static uint32_t stored_bytes;
static unsigned mark_writes;

static uint32_t fake_store_get(uint32_t key, void *data, uint32_t capacity)
{
    assert(key == REPRISE_STORE_CRASHED);
    uint32_t size = stored_bytes < capacity ? stored_bytes : capacity;
    memcpy(data, stored_marks, size);
    return size;
}

static void fake_store_set(uint32_t key, const void *data, uint32_t size)
{
    assert(key == REPRISE_STORE_CRASHED && size <= sizeof stored_marks);
    memcpy(stored_marks, data, size);
    stored_bytes = size;
    mark_writes++;
}

static int fake_directory(const char *path, uint32_t volume)
{
    assert(!strcmp(path, "/Reprise/Crashes") && !volume);
    return fail_directory ? -1 : 0;
}

static uint32_t fake_clock(void)
{
    if (wheel_timer_running) {
        assert(!(wheel[0] & 0x200000));
        return wheel_time++;
    }
    return 12345;
}

int reprise_panic_hold_locked(void)
{
    hold_reads++;
    return hold_locked;
}

static char *fake_warm_boot(uint32_t mode)
{
    (void)mode;
    return NULL;
}

static void fake_reset(void)
{
    assert(0);
}

int reprise_recovery_valid(void);

void rvx_sync(const void *start, const void *end)
{
    (void)start;
    (void)end;
    if (retained.commit) {
        assert(reprise_recovery_valid());
        committed_syncs++;
    }
}

#define reprise_store_get fake_store_get
#define reprise_store_set fake_store_set
#define osos_file_open fake_open
#define osos_file_read fake_read
#define osos_file_write fake_write
#define osos_file_close fake_close
#undef REPRISE_CRASH_RECORD
#define REPRISE_CRASH_RECORD ((volatile struct reprise_crash_record *)&retained)
#undef ADDR_Directory_CreateWithParents
#define ADDR_Directory_CreateWithParents ((uintptr_t)fake_directory)
#undef ADDR_Clock_GetMicroseconds
#define ADDR_Clock_GetMicroseconds ((uintptr_t)fake_clock)
#undef ADDR_SetWarmBootModeTag
#define ADDR_SetWarmBootModeTag ((uintptr_t)fake_warm_boot)
#undef ADDR_ResetSocAndWait
#define ADDR_ResetSocAndWait ((uintptr_t)fake_reset)
#undef ADDR_WheelState
#define ADDR_WheelState ((uintptr_t)&wheel_buttons - WheelState_buttons)
#undef ADDR_WheelController
#define ADDR_WheelController ((uintptr_t)wheel)
#undef ADDR_GPIO_PCON14
#define ADDR_GPIO_PCON14 ((uintptr_t)&wheel_pins)
#include "../../../core/resident/panic/recovery.c"

static struct file *report_file(void)
{
    char path[32];
    reprise_recovery_path(path, retained.report_id);
    return find_file(path);
}

static const struct reprise_crash_owner blamed = {0x1234abcd,
                                                  4096,
                                                  0x9999,
                                                  "org.example.crashy",
                                                  "Crashy Extension",
                                                  "crashy.rvx",
                                                  "https://github.com/example/crashy"};
static const struct reprise_crash_owner other = {0x5555aaaa,
                                                 10,
                                                 0x77,
                                                 "other",
                                                 "Other",
                                                 "o.rvx",
                                                 "https://github.com/example/other"};

static void capture_owner(const struct reprise_crash_owner *owner)
{
    struct panic_frame frame = {0};
    frame.type = 4;
    frame.dfar = 0xdeadbeef;
    frame.stack_count = 0xffffffff;
    frame.exception_kind = 3;
    frame.heap_free = 0x1000;
    frame.heap_total = 0x3600000;
    struct panic_trace trace = {0};
    trace.return_count = 2;
    trace.returns[0] = 0x0825d624;
    trace.returns[1] = 0x08283164;
    reprise_recovery_prepare();
    assert(report_id);
    reprise_recovery_capture(&frame, &trace, owner);
    assert(reprise_recovery_valid() && retained.report_id == report_id);
    assert(reprise_recovery_owner() == (owner ? owner->hash : 0));
}

static unsigned marks(void)
{
    return stored_bytes / sizeof *stored_marks;
}

static void capture(void)
{
    capture_owner(NULL);
}

/* The record names an interface's file once and stays a crash of the core. */
static void interface_file(void)
{
    static const struct reprise_crash_owner shown = {.content = 0x4321};
    capture();
    assert(!reprise_recovery_interface() && reprise_recovery_valid());
    reprise_recovery_prepare();
    char plain[REPORT_BYTES], named[REPORT_BYTES];
    format(plain);
    reprise_recovery_prepare();
    assert(!reprise_recovery_valid());

    capture_owner(&shown);
    unsigned marks_before = mark_writes;
    reprise_recovery_prepare();
    uint32_t id = retained.report_id;
    assert(retained.written && !reprise_recovery_owner());
    assert(reprise_recovery_interface() == 0x4321 && reprise_recovery_valid());
    assert(!reprise_recovery_interface() && retained.report_id == id);
    format(named);
    /* Only the line with the report's number differs. */
    assert(!strcmp(strstr(plain, "Firmware:"), strstr(named, "Firmware:")));
    reprise_recovery_prepare();
    assert(!reprise_recovery_valid() && mark_writes == marks_before);

    capture_owner(&blamed);
    assert(!reprise_recovery_interface() && reprise_recovery_owner() == blamed.hash);
    retained.commit = 0;
}

/* The record of a blamed extension outlives its report until the same mark
 * was found in the store at a later boot. */
static void quarantine(void)
{
    stored_bytes = 0;
    mark_writes = 0;
    capture_owner(&blamed);
    assert(!mark_writes);
    reprise_recovery_prepare();
    assert(mark_writes == 1 && marks() == 1);
    assert(stored_marks[0].hash == blamed.hash && stored_marks[0].size == 4096 &&
           stored_marks[0].content == 0x9999);
    assert(reprise_recovery_valid() && retained.written);
    assert(strstr(report_file()->data, "Attributed owner: 1234ABCD\n"));
    assert(strstr(report_file()->data, "SP: 00000000\nCaller LR: 00000000\nStack words: "));
    assert(strstr(report_file()->data, "Extension: Crashy Extension\n"));
    assert(strstr(report_file()->data, "Extension ID: org.example.crashy\n"));
    assert(strstr(report_file()->data, "File: crashy.rvx\n"));
    assert(strstr(report_file()->data, "File size: 00001000\n"));
    assert(strstr(report_file()->data, "Return address: 0825D624\nReturn address: 08283164\n"));
    assert(strstr(report_file()->data, "C++ exception kind: 00000002\nHeap free: 00001000\n"
                                       "Heap total: 03600000\n"));
    assert(strstr(report_file()->data, "Repository: https://github.com/example/crashy\n"));
    assert(!strstr(report_file()->data, "Issue:"));
    retained_trace.returns[0] ^= 1;
    assert(reprise_recovery_owner() == blamed.hash);
    /* A lost flush: the mark is written again and the record stays. */
    stored_bytes = 0;
    reprise_recovery_prepare();
    assert(mark_writes == 2 && reprise_recovery_valid());
    reprise_recovery_prepare();
    assert(mark_writes == 2 && !reprise_recovery_valid());
    assert(marks() == 1);

    /* A mark of the same id for another file is replaced in place. */
    stored_marks[0].content = 0x1111;
    capture_owner(&blamed);
    reprise_recovery_prepare();
    assert(mark_writes == 3 && marks() == 1 && stored_marks[0].content == 0x9999);
    assert(reprise_recovery_valid());
    reprise_recovery_prepare();
    assert(!reprise_recovery_valid());

    /* A second extension is added after the first; the fifth drops the oldest. */
    capture_owner(&other);
    reprise_recovery_prepare();
    assert(marks() == 2 && stored_marks[0].hash == blamed.hash &&
           stored_marks[1].hash == other.hash);
    reprise_recovery_prepare();
    struct reprise_crash_owner third = other;
    for (uint32_t i = 1; i <= 3; i++) {
        third.hash = 0x100 + i;
        capture_owner(&third);
        reprise_recovery_prepare();
        reprise_recovery_prepare();
    }
    assert(marks() == 4 && stored_marks[0].hash == other.hash &&
           stored_marks[3].hash == 0x103);
    reprise_recovery_release(0x102);
    assert(marks() == 3 && stored_marks[2].hash == 0x103);
    stored_bytes = 0;

    /* The runtime releases a mark whose package is gone or changed. */
    capture_owner(&blamed);
    reprise_recovery_prepare();
    assert(marks() == 1 && retained.written);
    reprise_recovery_release(blamed.hash ^ 1);
    assert(marks() == 1 && reprise_recovery_valid());
    reprise_recovery_release(blamed.hash);
    assert(!stored_bytes && !reprise_recovery_valid());
    /* Before the report is saved, the release drops the mark only. */
    capture_owner(&blamed);
    fail_directory = 1;
    reprise_recovery_prepare(); /* marks, cannot write */
    assert(marks() == 1 && reprise_recovery_valid() && !retained.written);
    reprise_recovery_release(blamed.hash);
    assert(!stored_bytes && reprise_recovery_valid());
    fail_directory = 0;
    reprise_recovery_prepare();
    assert(marks() == 1 && retained.written);
    reprise_recovery_release(blamed.hash);
    assert(!reprise_recovery_valid());
    stored_bytes = 0;
}

/* A short write is kept and the report goes to a fresh id at the next boot. */
static void retry_failed_write(uint32_t partial)
{
    capture();
    fail_write = 1;
    partial_write = partial;
    reprise_recovery_prepare();
    assert(reprise_recovery_valid());
    struct file *old = report_file();
    assert(old && old->bytes == partial);
    uint32_t id = retained.report_id;
    unsigned before = writes;
    char saved[sizeof old->data];
    memcpy(saved, old->data, sizeof saved);
    assert(!retained.written);
    fail_write = 0;
    reprise_recovery_prepare();
    assert(writes == before + 1 && retained.report_id != id &&
           reprise_recovery_valid());
    assert(!memcmp(saved, old->data, sizeof saved) && old->bytes == partial);
    reprise_recovery_prepare();
    assert(!reprise_recovery_valid());
}

static void hold_recovery(void)
{
    wheel[4] = 7;
    wheel[3] = WHEEL_READY;
    wheel[6] = WHEEL_BUTTONS_VALUE | (WheelButton_Previous << 16);
    assert(reprise_wheel_poll() == WheelButton_Previous && wheel[4] == 7);
    wheel[6] = WHEEL_PACKET_VALUE | (WheelButton_Next << 8);
    assert(reprise_wheel_poll() == WheelButton_Next && wheel[4] == 7);
    wheel[3] = 0;
    assert(!reprise_wheel_poll() && wheel[4] == 7);
    memset(wheel, 0, sizeof wheel);
    uint32_t center = WHEEL_PACKET_VALUE | (WHEEL_CENTER << 8);
    wheel_pins = 0xab2e2ecdu;
    wheel_buttons = WHEEL_CENTER;
    wheel[0] = 0x300000;
    wheel[3] = WHEEL_READY;
    wheel[6] = WHEEL_PACKET_VALUE;
    wheel_time = UINT32_MAX - 500;
    wheel_timer_running = 1;
    unsigned released = prepare_wheel();
    wheel_timer_running = 0;
    assert(wheel_time == 500);
    assert(!released && wheel_pins == 0xab2222cdu);
    assert(wheel[0] == 0x300000 && wheel[5] == WHEEL_ACK);
    assert(wheel[7] == 0xc000011d && (wheel[1] & 1));

    hold_locked = 1;
    assert(!restart_requested(&released, WHEEL_BUTTONS_VALUE | (1 << 16)));
    assert(!restart_requested(&released, WHEEL_PACKET_VALUE) && released);
    assert(!restart_requested(&released, center) && !released);
    hold_locked = 0;
    assert(!restart_requested(&released, center));
    assert(!restart_requested(&released, WHEEL_PACKET_VALUE));
    assert(restart_requested(&released, center) && hold_reads == 2);

    /* A crash between the two pin writes can leave just E4 parked. */
    wheel_pins = 0xab2e22cdu;
    assert(!prepare_wheel() && wheel_pins == 0xab2222cdu);
    assert(!restart_requested(&released, WHEEL_BUTTONS_VALUE) && released);
    assert(restart_requested(&released, center));

    memset(wheel, 0, sizeof wheel);
    wheel_buttons = 0;
    assert(prepare_wheel() && !wheel[1] && !wheel[7]);
    wheel[3] = WHEEL_READY;
    wheel[6] = center;
    assert(!prepare_wheel() && wheel[5] == WHEEL_ACK);
}

int main(void)
{
    capture();
    hold_recovery();
    uint32_t backlight[4] = {1, 0x10, 0x90, 0x184};
    reprise_recovery_backlight(backlight);
    assert(reprise_recovery_valid());
    assert(retained.backlight[0] == 1 && retained.backlight[3] == 0x184);
    uint32_t commit = retained.commit;
    retained.commit = 0;
    assert(!reprise_recovery_valid());
    retained.commit = commit;
    retained.frame.dfar ^= 1;
    assert(!reprise_recovery_valid());
    retained.frame.dfar ^= 1;
    retained.firmware ^= 1;
    assert(!reprise_recovery_valid());
    retained.firmware ^= 1;

    /* Losing all memory below the original reservation only drops the trace. */
    memset(&retained_trace, 0, sizeof retained_trace);
    assert(reprise_recovery_valid());

    /* Written at the next boot, kept until a later boot reads it back. */
    reprise_recovery_prepare();
    assert(writes == 1 && reprise_recovery_valid() && retained.written);
    assert(!strncmp(report_file()->data, "RepriseOS crash report v1\n", 26));
    assert(!strstr(report_file()->data, "Return address:"));
    assert(strstr(report_file()->data, "Heap free: 00001000\n"));
    assert(strstr(report_file()->data, "DFAR: DEADBEEF\n"));
    assert(strstr(report_file()->data, "Backlight (1=on): 00000001\n"));
    assert(strstr(report_file()->data, "Issue: https://github.com/RepriseOS/repriseos/issues\n"));
    assert(report_id != retained.report_id);
    uint32_t id = retained.report_id;
    fail_read = 1;
    reprise_recovery_prepare();
    assert(writes == 1 && reprise_recovery_valid() && retained.report_id == id);
    fail_read = 0;
    fail_open = 1;
    reprise_recovery_prepare();
    assert(writes == 1 && reprise_recovery_valid() && !report_id);
    fail_open = 0;
    reprise_recovery_prepare();
    assert(writes == 1 && !reprise_recovery_valid());

    /* A foreign file under the id moves the report past a taken id. */
    capture();
    id = retained.report_id;
    char path[32];
    void *handle;
    struct osos_path native;
    reprise_recovery_path(path, id);
    osos_path_init(&native, path);
    assert(!fake_open(&native, 2, &handle));
    struct file *old = handle;
    strcpy(old->data, "foreign");
    old->bytes = 7;
    uint32_t collision = unused_id(id);
    reprise_recovery_path(path, collision);
    osos_path_init(&native, path);
    assert(!fake_open(&native, 2, &handle));
    unsigned before = writes;
    reprise_recovery_prepare();
    assert(writes == before + 1 && reprise_recovery_valid() && retained.written);
    assert(retained.report_id != id && retained.report_id != collision);
    assert(!strcmp(old->data, "foreign"));
    reprise_recovery_prepare();
    assert(!reprise_recovery_valid());

    /* A deleted or edited saved report clears the record without a write. */
    capture();
    reprise_recovery_prepare();
    before = writes;
    report_file()->path[0] = 0;
    reprise_recovery_prepare();
    assert(writes == before && !reprise_recovery_valid());
    capture();
    reprise_recovery_prepare();
    before = writes;
    report_file()->data[0] ^= 1;
    reprise_recovery_prepare();
    assert(writes == before && !reprise_recovery_valid());
    retry_failed_write(0);
    retry_failed_write(64);
    retry_failed_write(73);

    /* A short write the file system reports as complete fails the read-back. */
    capture();
    short_write = 1;
    partial_write = 64;
    reprise_recovery_prepare();
    assert(reprise_recovery_valid() && !retained.written && report_file()->bytes == 64);
    short_write = 0;
    reprise_recovery_prepare();
    assert(reprise_recovery_valid() && retained.written);
    reprise_recovery_prepare();
    assert(!reprise_recovery_valid());

    capture();
    id = retained.report_id;
    before = writes;
    fail_directory = 1;
    reprise_recovery_prepare();
    assert(writes == before && retained.report_id == id && reprise_recovery_valid());
    fail_directory = 0;
    reprise_recovery_prepare();
    assert(writes == before + 1);

    interface_file();
    quarantine();

    /* The longest report fits the buffer. */
    retained.frame.stack_count = PANIC_STACK_WORDS;
    retained_trace.return_count = PANIC_RETURN_WORDS;
    retained.trace_checksum = trace_checksum();
    retained.frame.exception_kind = 3;
    memset((void *)&retained.owner.repository, 'x', sizeof retained.owner.repository);
    memset((void *)&retained.owner.id, 'x', sizeof retained.owner.id);
    memset((void *)&retained.owner.name, 'x', sizeof retained.owner.name);
    memset((void *)&retained.owner.file, 'x', sizeof retained.owner.file);
    char formatted[REPORT_BYTES + 1];
    assert(format(formatted) < REPORT_BYTES);

    unsigned released = 0;
    assert(!center_pressed(&released, WHEEL_PACKET_VALUE | (WHEEL_CENTER << 8)));
    assert(!center_pressed(&released, 0) && !released);
    assert(!center_pressed(&released, WHEEL_PACKET_VALUE) && released);
    assert(!center_pressed(&released, WHEEL_PACKET_VALUE | (3 << 8)));
    assert(center_pressed(&released, WHEEL_PACKET_VALUE | (WHEEL_CENTER << 8)));
    released = 0;
    assert(!center_pressed(&released, WHEEL_BUTTONS_VALUE));
    assert(center_pressed(&released, WHEEL_BUTTONS_VALUE | (WHEEL_CENTER << 16)));
    assert(committed_syncs >= 10);
    puts("PASS: record integrity, report retries, id collisions, crash marks, Center packets");
    return 0;
}
