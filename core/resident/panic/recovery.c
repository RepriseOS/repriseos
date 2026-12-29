/* SPDX-License-Identifier: GPL-3.0-only */
#include "recovery.h"
#include "osos.h"
#include "resident/settings/store.h"
#include <stddef.h>

#define REG32(address) (*(volatile uint32_t *)(address))
#define WHEEL_PINS REG32(ADDR_GPIO_PCON14)
#define WHEEL_PIN_MASK 0x000f0f00u
#define WHEEL_PIN_ACTIVE 0x00020200u
#define WHEEL_PIN_PARKED 0x000e0e00u
#define WHEEL_PIN_E4_PARKED 0x000e0200u
#define WHEEL_CONTROL REG32(ADDR_WheelController)
#define WHEEL_GO REG32(ADDR_WheelController + 0x04)
#define WHEEL_STATUS REG32(ADDR_WheelController + WheelController_status)
#define WHEEL_ACKNOWLEDGE REG32(ADDR_WheelController + WheelController_acknowledge)
#define WHEEL_PACKET REG32(ADDR_WheelController + WheelController_packet)
#define WHEEL_TX REG32(ADDR_WheelController + 0x1c)
#define WHEEL_ENABLE 0x200000u
#define WHEEL_READY WheelController_Ready
#define WHEEL_ACK WheelController_Acknowledge
#define WHEEL_PACKET_MASK WheelPacket_Mask
#define WHEEL_PACKET_VALUE WheelPacket_Value
#define WHEEL_BUTTONS_MASK WheelPacket_ButtonsMask
#define WHEEL_BUTTONS_VALUE WheelPacket_ButtonsValue
#define WHEEL_CENTER 0x1u
#define WARM_BOOT_NONE 0u
#define COMMIT 0x31524352u /* RCR1 */
#define REPORT_BYTES 1536u

enum { FILE_NOT_FOUND = -43, FILE_EOF = -39 };

typedef uint32_t (*clock_fn)(void);

_Static_assert(sizeof(struct reprise_crash_record) <= REPRISE_RECOVERY_BYTES,
               "Crash reservation");
_Static_assert(sizeof(struct panic_trace) <= REPRISE_TRACE_BYTES, "Trace reservation");
_Static_assert(REPRISE_TRACE_ADDRESS >= 0x2201f800u, "BootROM copy boundary");

extern void rvx_sync(const void *start, const void *end);

static uint32_t report_id;
static const char hex_digits[] = "0123456789ABCDEF";

static uint32_t hash_bytes(const volatile uint8_t *p, uint32_t bytes)
{
    uint32_t hash = 2166136261u;
    for (uint32_t i = 0; i < bytes; i++)
        hash = (hash ^ p[i]) * 16777619u;
    return hash;
}

static uint32_t checksum(void)
{
    return hash_bytes((const volatile uint8_t *)REPRISE_CRASH_RECORD + 8,
                      sizeof *REPRISE_CRASH_RECORD - 8);
}

static uint32_t trace_checksum(void)
{
    return hash_bytes((const volatile uint8_t *)REPRISE_CRASH_TRACE,
                      sizeof *REPRISE_CRASH_TRACE);
}

static void sync_record(void)
{
    rvx_sync((const void *)REPRISE_CRASH_RECORD,
             (const void *)(REPRISE_CRASH_RECORD + 1));
}

static void clear(void)
{
    REPRISE_CRASH_RECORD->commit = 0;
    sync_record();
}

/* The checksum is written and flushed before the commit word; a reset between
 * the two leaves an invalid record. */
static void commit(void)
{
    REPRISE_CRASH_RECORD->checksum = checksum();
    sync_record();
    REPRISE_CRASH_RECORD->commit = COMMIT;
    sync_record();
}

int reprise_recovery_valid(void)
{
    return REPRISE_CRASH_RECORD->commit == COMMIT &&
           REPRISE_CRASH_RECORD->firmware == REPRISE_FIRMWARE_ID &&
           REPRISE_CRASH_RECORD->checksum == checksum();
}

uint32_t reprise_recovery_owner(void)
{
    return reprise_recovery_valid() ? REPRISE_CRASH_RECORD->owner.hash : 0;
}

uint32_t reprise_recovery_interface(void)
{
    if (!reprise_recovery_valid() || REPRISE_CRASH_RECORD->owner.hash)
        return 0;
    uint32_t content = REPRISE_CRASH_RECORD->owner.content;
    if (content) {
        clear();
        REPRISE_CRASH_RECORD->owner.content = 0;
        commit();
    }
    return content;
}

void reprise_recovery_capture(const struct panic_frame *frame,
                              const struct panic_trace *trace,
                              const struct reprise_crash_owner *owner)
{
    clear();
    volatile uint8_t *p = (volatile uint8_t *)REPRISE_CRASH_RECORD;
    for (uint32_t i = 4; i < sizeof *REPRISE_CRASH_RECORD; i++)
        p[i] = 0;
    REPRISE_CRASH_RECORD->firmware = REPRISE_FIRMWARE_ID;
    REPRISE_CRASH_RECORD->report_id = report_id;
    if (owner) {
        const uint8_t *from = (const uint8_t *)owner;
        volatile uint8_t *to = (volatile uint8_t *)&REPRISE_CRASH_RECORD->owner;
        for (uint32_t i = 0; i < sizeof *owner; i++)
            to[i] = from[i];
    }
    const uint8_t *from = (const uint8_t *)frame;
    volatile uint8_t *to = (volatile uint8_t *)&REPRISE_CRASH_RECORD->frame;
    for (uint32_t i = 0; i < sizeof *frame; i++)
        to[i] = from[i];
    from = (const uint8_t *)trace;
    to = (volatile uint8_t *)REPRISE_CRASH_TRACE;
    for (uint32_t i = 0; i < sizeof *trace; i++)
        to[i] = from[i];
    rvx_sync((const void *)REPRISE_CRASH_TRACE,
             (const void *)(REPRISE_CRASH_TRACE + 1));
    REPRISE_CRASH_RECORD->trace_checksum = trace_checksum();
    commit();
}

void reprise_recovery_backlight(const uint32_t result[4])
{
    if (!reprise_recovery_valid())
        return;
    clear();
    for (unsigned i = 0; i < 4; i++)
        REPRISE_CRASH_RECORD->backlight[i] = result[i];
    commit();
}

void reprise_recovery_path(char *out, uint32_t id)
{
    const char *prefix = "/Reprise/Crashes/";
    while (*prefix)
        *out++ = *prefix++;
    for (int shift = 28; shift >= 0; shift -= 4)
        *out++ = hex_digits[id >> shift & 15];
    const char *suffix = ".txt";
    while ((*out++ = *suffix++)) {
    }
}

static char *append(char *out, const char *value)
{
    while (*value)
        *out++ = *value++;
    return out;
}

static char *field(char *out, const char *key, const volatile char *value,
                   uint32_t capacity)
{
    out = append(out, key);
    out = append(out, ": ");
    for (uint32_t i = 0; i < capacity && value[i]; i++)
        *out++ = value[i];
    *out++ = '\n';
    return out;
}

static char *word(char *out, const char *key, uint32_t value)
{
    out = append(out, key);
    out = append(out, ": ");
    for (int shift = 28; shift >= 0; shift -= 4)
        *out++ = hex_digits[value >> shift & 15];
    *out++ = '\n';
    return out;
}

static uint32_t format(char *buffer)
{
    char *p = append(buffer, "RepriseOS crash report v1\n");
    p = word(p, "Report", REPRISE_CRASH_RECORD->report_id);
    p = word(p, "Firmware", REPRISE_CRASH_RECORD->firmware);
    const volatile struct reprise_crash_owner *owner = &REPRISE_CRASH_RECORD->owner;
    p = word(p, "Attributed owner", owner->hash);
    p = field(p, "Extension", owner->name, sizeof owner->name);
    p = field(p, "Extension ID", owner->id, sizeof owner->id);
    p = field(p, "File", owner->file, sizeof owner->file);
    p = word(p, "File size", owner->size);
    static const char *const labels[] = {
        "R0",   "R1",           "R2",          "R3",   "R4",         "R5",
        "R6",   "R7",           "R8",          "R9",   "R10",        "R11",
        "R12",  "Exception LR", "Type",        "CPSR", "SPSR",       "DFSR",
        "DFAR", "IFSR",         "Frame valid", "SP",   "Caller LR",  "Stack words"};
    const volatile uint32_t *w =
        (const volatile uint32_t *)&REPRISE_CRASH_RECORD->frame;
    for (unsigned i = 0; i < sizeof labels / sizeof *labels; i++)
        p = word(p, labels[i], w[i]);
    for (unsigned i = 0;
         i < PANIC_STACK_WORDS && i < REPRISE_CRASH_RECORD->frame.stack_count; i++)
        p = word(p, "Stack", REPRISE_CRASH_RECORD->frame.stack[i]);
    if (REPRISE_CRASH_RECORD->frame.exception_kind)
        p = word(p, "C++ exception kind",
                 REPRISE_CRASH_RECORD->frame.exception_kind - 1);
    p = word(p, "Heap free", REPRISE_CRASH_RECORD->frame.heap_free);
    p = word(p, "Heap total", REPRISE_CRASH_RECORD->frame.heap_total);
    p = word(p, "Backlight (1=on)", REPRISE_CRASH_RECORD->backlight[0]);
    p = word(p, "I2C clock gates", REPRISE_CRASH_RECORD->backlight[1]);
    p = word(p, "I2C status", REPRISE_CRASH_RECORD->backlight[2]);
    p = word(p, "I2C control", REPRISE_CRASH_RECORD->backlight[3]);
    if (owner->repository[0])
        p = field(p, "Repository", owner->repository, sizeof owner->repository);
    else
        p = append(p, "Issue: https://github.com/RepriseOS/repriseos/issues\n");
    /* Keep optional lines last so a later reset that loses the trace still
     * matches the prefix of a previously saved report. */
    if (REPRISE_CRASH_RECORD->trace_checksum == trace_checksum()) {
        for (unsigned i = 0;
             i < PANIC_RETURN_WORDS && i < REPRISE_CRASH_TRACE->return_count; i++)
            p = word(p, "Return address", REPRISE_CRASH_TRACE->returns[i]);
    }
    return (uint32_t)(p - buffer);
}

enum report_match { REPORT_MISSING, REPORT_SAME, REPORT_DIFFERENT, REPORT_UNREADABLE };

static int open_path(const char *text, uint32_t mode, void **handle)
{
    struct osos_path path;
    osos_path_init(&path, text);
    return osos_file_open(&path, mode, handle);
}

/* Compares the first `bytes` bytes of the file; trailing bytes are ignored. */
static enum report_match matches(const char *path, const char *expected, uint32_t bytes)
{
    void *handle;
    int status = open_path(path, 1, &handle);
    if (status)
        return status == FILE_NOT_FOUND ? REPORT_MISSING : REPORT_UNREADABLE;
    char chunk[64];
    enum report_match result = REPORT_SAME;
    for (uint32_t at = 0; at < bytes && result == REPORT_SAME;) {
        uint32_t want = bytes - at, got = 0;
        if (want > sizeof chunk)
            want = sizeof chunk;
        status = osos_file_read(handle, chunk, want, &got);
        if (status && status != FILE_EOF) {
            result = REPORT_UNREADABLE;
            break;
        }
        if (got != want)
            result = REPORT_DIFFERENT;
        for (uint32_t i = 0; result == REPORT_SAME && i < got; i++)
            if (chunk[i] != expected[at + i])
                result = REPORT_DIFFERENT;
        at += want;
    }
    osos_file_close(handle);
    return result;
}

/* Report ids are non-security PRNG values. An id is free when opening its file
 * reports FILE_NOT_FOUND; any other open error ends the search with 0. */
static uint32_t unused_id(uint32_t seed)
{
    char path[32];
    uint32_t id = seed ? seed : 1;
    for (unsigned attempt = 0; attempt < 64; attempt++) {
        id ^= id << 13;
        id ^= id >> 17;
        id ^= id << 5;
        if (reprise_recovery_valid() && id == REPRISE_CRASH_RECORD->report_id)
            continue;
        reprise_recovery_path(path, id);
        void *handle;
        int status = open_path(path, 1, &handle);
        if (!status) {
            osos_file_close(handle);
            continue;
        }
        return status == FILE_NOT_FOUND ? id : 0;
    }
    return 0;
}

static unsigned read_marks(struct reprise_crash_mark *marks)
{
    uint32_t bytes = reprise_store_get(REPRISE_STORE_CRASHED, marks,
                                       REPRISE_CRASH_MARKS * sizeof *marks);
    return bytes / sizeof *marks;
}

static void write_marks(const struct reprise_crash_mark *marks, unsigned count)
{
    reprise_store_set(REPRISE_STORE_CRASHED, marks, count * sizeof *marks);
}

/* Marks the blamed extension in the store. The record stays until a boot finds
 * the same mark already there: reprise_settings_boot() flushes the store after
 * this, so the mark reaches the disk before the record can go. */
static int mark_owner(void)
{
    const volatile struct reprise_crash_owner *owner = &REPRISE_CRASH_RECORD->owner;
    if (!owner->hash)
        return 1;
    struct reprise_crash_mark marks[REPRISE_CRASH_MARKS];
    unsigned count = read_marks(marks), at = 0;
    while (at < count && marks[at].hash != owner->hash)
        at++;
    if (at < count && marks[at].size == owner->size && marks[at].content == owner->content)
        return 1;
    if (at == count && count == REPRISE_CRASH_MARKS) {
        /* Full: the oldest mark makes room. */
        for (unsigned i = 1; i < count; i++)
            marks[i - 1] = marks[i];
        at = count - 1;
    } else if (at == count) {
        count++;
    }
    marks[at].hash = owner->hash;
    marks[at].size = owner->size;
    marks[at].content = owner->content;
    write_marks(marks, count);
    return 0;
}

void reprise_recovery_release(uint32_t hash)
{
    if (!hash)
        return;
    struct reprise_crash_mark marks[REPRISE_CRASH_MARKS];
    unsigned count = read_marks(marks), kept = 0;
    for (unsigned i = 0; i < count; i++)
        if (marks[i].hash != hash)
            marks[kept++] = marks[i];
    if (kept != count)
        write_marks(marks, kept);
    if (reprise_recovery_owner() == hash && REPRISE_CRASH_RECORD->written)
        clear();
}

/* Writes the report of the last crash and picks the id the next crash will be
 * saved as. The record stays until a later boot reads the report back unchanged,
 * or finds a report it already saved deleted or edited, and the mark of the
 * blamed extension has survived a store flush. */
void reprise_recovery_prepare(void)
{
    typedef int (*directory_fn)(const char *, uint32_t);
    int directory =
        !((directory_fn)ADDR_Directory_CreateWithParents)("/Reprise/Crashes", 0);
    if (reprise_recovery_valid() && REPRISE_CRASH_RECORD->report_id) {
        int marked = mark_owner();
        char path[32], report[REPORT_BYTES];
        uint32_t bytes = format(report);
        reprise_recovery_path(path, REPRISE_CRASH_RECORD->report_id);
        enum report_match existing = matches(path, report, bytes);
        if (existing == REPORT_SAME ||
            (REPRISE_CRASH_RECORD->written && existing != REPORT_UNREADABLE)) {
            if (marked)
                clear();
        } else if (directory && existing != REPORT_UNREADABLE) {
            if (existing == REPORT_DIFFERENT) {
                uint32_t id = unused_id(REPRISE_CRASH_RECORD->report_id);
                if (!id)
                    goto next_report;
                /* Commit the new id before writing: after a reset that leaves a
                 * partial file, the next boot picks another id. */
                clear();
                REPRISE_CRASH_RECORD->report_id = id;
                commit();
                reprise_recovery_path(path, id);
                bytes = format(report);
            }
            void *handle;
            if (!open_path(path, 2, &handle)) {
                uint32_t written = 0;
                int status = osos_file_write(handle, report, bytes, &written);
                osos_file_close(handle);
                if (!status && matches(path, report, bytes) == REPORT_SAME) {
                    clear();
                    REPRISE_CRASH_RECORD->written = 1;
                    commit();
                }
            }
        }
    }
next_report:
    report_id = unused_id(((clock_fn)ADDR_Clock_GetMicroseconds)());
}

static int wheel_decode(uint32_t packet, uint32_t *buttons)
{
    if ((packet & WHEEL_PACKET_MASK) == WHEEL_PACKET_VALUE)
        *buttons = packet >> 8 & 31;
    else if ((packet & WHEEL_BUTTONS_MASK) == WHEEL_BUTTONS_VALUE)
        *buttons = packet >> 16 & 31;
    else
        return 0;
    return 1;
}

static uint32_t wheel_receive(void)
{
    uint32_t packet = WHEEL_PACKET;
    WHEEL_ACKNOWLEDGE = WHEEL_ACK;
    return packet;
}

static int center_pressed(unsigned *released, uint32_t packet)
{
    uint32_t buttons;
    if (!wheel_decode(packet, &buttons))
        return 0;
    if (!buttons)
        *released = 1;
    return *released && buttons == WHEEL_CENTER;
}

/* Apple pulses enable low for 1 ms and shifts the command right one bit.
 * Bound the delay in case the microsecond timer has stopped. */
static void query_buttons(void)
{
    clock_fn microseconds = (clock_fn)ADDR_Clock_GetMicroseconds;
    WHEEL_CONTROL &= ~WHEEL_ENABLE;
    uint32_t start = microseconds();
    for (unsigned n = 0; n < 100000; n++)
        if (microseconds() - start >= 1000)
            break;
    WHEEL_CONTROL |= WHEEL_ENABLE;
    WHEEL_TX = 0x80000000u | (WHEEL_BUTTONS_VALUE >> 1);
    WHEEL_GO |= 1;
}

/* Unlike panic, startup returns to the wheel driver. Mask only its
 * interrupt while polling and always restore the original setting. */
uint32_t reprise_wheel_poll(void)
{
    volatile uint32_t *enable =
        (volatile uint32_t *)(ADDR_WheelController + WheelController_interrupt_enable);
    uint32_t saved = *enable;
    *enable = 0;
    query_buttons();
    clock_fn microseconds = (clock_fn)ADDR_Clock_GetMicroseconds;
    uint32_t start = microseconds(), buttons = 0;
    for (unsigned n = 0; n < 100000; n++) {
        if ((WHEEL_STATUS & WHEEL_READY) && wheel_decode(wheel_receive(), &buttons))
            break;
        if (microseconds() - start >= 2000)
            break;
    }
    *enable = saved;
    return buttons;
}

static unsigned prepare_wheel(void)
{
    /* Hold parks E4 then E2. With interrupts masked the normal unlock handler
     * cannot restore them, and the cached button state can be stale. */
    uint32_t pins = WHEEL_PINS;
    uint32_t lines = pins & WHEEL_PIN_MASK;
    if (lines == WHEEL_PIN_PARKED || lines == WHEEL_PIN_E4_PARKED) {
        WHEEL_PINS = (pins & ~WHEEL_PIN_MASK) | WHEEL_PIN_ACTIVE;
        if (WHEEL_STATUS & WHEEL_READY)
            (void)WHEEL_PACKET;
        WHEEL_ACKNOWLEDGE = WHEEL_ACK;

        query_buttons();
        return 0;
    }

    unsigned released = !*(volatile uint32_t *)(ADDR_WheelState + WheelState_buttons);
    /* A packet already waiting at the crash is dropped and counts as held. */
    if (WHEEL_STATUS & WHEEL_READY) {
        uint32_t pending = wheel_receive();
        released = 0;
        center_pressed(&released, pending);
    }
    return released;
}

static int restart_requested(unsigned *released, uint32_t packet)
{
    if (!center_pressed(released, packet))
        return 0;
    *released = 0;
    return !reprise_panic_hold_locked();
}

void reprise_recovery_wait(void)
{
    unsigned released = prepare_wheel();
    for (;;) {
        if (!(WHEEL_STATUS & WHEEL_READY))
            continue;
        uint32_t value = wheel_receive();
        if (restart_requested(&released, value)) {
            ((char *(*)(uint32_t))ADDR_SetWarmBootModeTag)(WARM_BOOT_NONE);
            ((void (*)(void))ADDR_ResetSocAndWait)();
        }
    }
}
