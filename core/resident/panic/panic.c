/* SPDX-License-Identifier: GPL-3.0-only */

#include "panic.h"
#include "osos-2.0.5.h"
#include "resident/patch.h"
#include "recovery.h"
#include "runtime/runtime.h"
#include "sad_ipod.h"
#include <stddef.h>

#define REG32(address) (*(volatile uint32_t *)(address))
/* CONTROL bits 6..2 enable layers 0..4 and bit 7 enables the video window.
 * A menu transition can leave that window scanning over the panic screen. */
#define DISP_CONTROL REG32(DISPLAY_PIPE_BASE + DisplayPipe_control)
#define DISP_LAYERS                                                                    \
    (DisplayLayerEnable_Layer0 | DisplayLayerEnable_Layer1 |                           \
     DisplayLayerEnable_Layer2 | DisplayLayerEnable_Layer3 |                           \
     DisplayLayerEnable_Layer4 | DisplayLayerEnable_Video)
#define MAIN_HEAP_FREE_BYTES MainHeap_free_bytes
#define MAIN_HEAP_TOTAL_BYTES MainHeap_total_bytes
/* Apple's DRAM text ends before its GameAPI data; its IRAM text ends here. */
#define OSOS_TEXT_END ADDR_GameAPI_ModuleRegistry
#define RETURN_SCAN_WORDS 256u
/* A software abort with less free heap than this, and no exception other than
 * an unknown one, is shown as out of memory. */
#define OUT_OF_MEMORY_BYTES 0x10000u
/* Uncaught exception kinds, + 1 as recorded. */
#define EXCEPTION_BAD_ALLOC (2 + 1)
#define EXCEPTION_UNKNOWN (3 + 1)
#define LCD_CONFIG REG32(LCD_BASE)
#define LCD_COMMAND REG32(LCD_BASE + LcdRegs_command)
#define LCD_DATA REG32(LCD_BASE + LcdRegs_data)
#define WIDTH 320u
#define HEIGHT 240u
#define WHITE 0xffffu
#define BACKGROUND 0x1803u

typedef char frame_layout_check
    [sizeof(struct panic_frame) == PANIC_FRAME_BYTES &&
             offsetof(struct panic_frame, exception_lr) == PANIC_EXLR &&
             offsetof(struct panic_frame, valid) == PANIC_VALID &&
             offsetof(struct panic_frame, sp) == PANIC_SP &&
             offsetof(struct panic_frame, caller) == PANIC_CALLER &&
             offsetof(struct panic_frame, stack_count) == PANIC_STACK_COUNT &&
             offsetof(struct panic_frame, stack) == PANIC_STACK
         ? 1
         : -1];

extern char __payload_start[], __bss_start[], __payload_limit[];

static uint16_t pixels[WIDTH];
static unsigned scan_y;
static uint32_t exception_kind;

/* Apple's raise helper calls this in place of its uncaught-exception reporter,
 * which prints the exception and aborts. */
PATCH_ARM void reprise_panic_uncaught(int kind, const char *what)
{
    exception_kind = (uint32_t)kind + 1;
    ((void (*)(int, const char *))ADDR_Runtime_ReportUncaughtException)(kind, what);
}

static void render_line(const struct panic_frame *frame);

/* Five-bit rows, most significant pixel first. */
static const char alphabet[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-+:./_";
static const uint8_t glyphs[][7] = {
    {14, 17, 19, 21, 25, 17, 14}, {4, 12, 4, 4, 4, 4, 14},
    {14, 17, 1, 2, 4, 8, 31},     {30, 1, 1, 14, 1, 1, 30},
    {2, 6, 10, 18, 31, 2, 2},     {31, 16, 16, 30, 1, 1, 30},
    {14, 16, 16, 30, 17, 17, 14}, {31, 1, 2, 4, 8, 8, 8},
    {14, 17, 17, 14, 17, 17, 14}, {14, 17, 17, 15, 1, 1, 14},
    {14, 17, 17, 31, 17, 17, 17}, {30, 17, 17, 30, 17, 17, 30},
    {14, 17, 16, 16, 16, 17, 14}, {30, 17, 17, 17, 17, 17, 30},
    {31, 16, 16, 30, 16, 16, 31}, {31, 16, 16, 30, 16, 16, 16},
    {14, 17, 16, 23, 17, 17, 15}, {17, 17, 17, 31, 17, 17, 17},
    {14, 4, 4, 4, 4, 4, 14},      {7, 2, 2, 2, 2, 18, 12},
    {17, 18, 20, 24, 20, 18, 17}, {16, 16, 16, 16, 16, 16, 31},
    {17, 27, 21, 21, 17, 17, 17}, {17, 25, 21, 19, 17, 17, 17},
    {14, 17, 17, 17, 17, 17, 14}, {30, 17, 17, 30, 16, 16, 16},
    {14, 17, 17, 17, 21, 18, 13}, {30, 17, 17, 30, 20, 18, 17},
    {15, 16, 16, 14, 1, 1, 30},   {31, 4, 4, 4, 4, 4, 4},
    {17, 17, 17, 17, 17, 17, 14}, {17, 17, 17, 17, 17, 10, 4},
    {17, 17, 17, 21, 21, 21, 10}, {17, 17, 10, 4, 10, 17, 17},
    {17, 17, 10, 4, 4, 4, 4},     {31, 1, 2, 4, 8, 16, 31},
    {0, 0, 0, 31, 0, 0, 0},       {0, 4, 4, 31, 4, 4, 0},
    {0, 4, 4, 0, 4, 4, 0},        {0, 0, 0, 0, 0, 6, 6},
    {1, 2, 2, 4, 8, 8, 16},       {0, 0, 0, 0, 0, 0, 31}};

static void text(unsigned x, unsigned y, unsigned scale, const char *value)
{
    if (scan_y < y || scan_y >= y + 7 * scale)
        return;
    unsigned row = (scan_y - y) / scale;
    for (; *value; value++, x += 6 * scale) {
        char letter = *value;
        if (letter >= 'a' && letter <= 'z')
            letter -= 'a' - 'A';
        unsigned index = 0;
        while (alphabet[index] && alphabet[index] != letter)
            index++;
        if (!alphabet[index])
            continue;
        for (unsigned col = 0; col < 5; col++) {
            if (!(glyphs[index][row] & (16u >> col)))
                continue;
            for (unsigned dx = 0; dx < scale; dx++) {
                unsigned px = x + col * scale + dx;
                if (px < WIDTH)
                    pixels[px] = WHITE;
            }
        }
    }
}

static void sad_ipod(void)
{
    if (scan_y < 134 || scan_y >= 134 + sizeof sad_ipod_rows / sizeof *sad_ipod_rows)
        return;
    const uint8_t *row = sad_ipod_rows[scan_y - 134];
    for (unsigned x = 0; x < 54; x++)
        if (row[x / 8] & (0x80u >> (x % 8)))
            pixels[WIDTH - 12 - 54 + x] = WHITE;
}

static char *decimal(char *out, uint32_t value)
{
    char digits[10];
    unsigned n = 0;
    do {
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    while (n)
        *out++ = digits[--n];
    *out = 0;
    return out;
}

static char *copy(char *out, const char *text)
{
    while (*text)
        *out++ = *text++;
    *out = 0;
    return out;
}

static char *hex(char *out, uint32_t value)
{
    for (unsigned digit = 0; digit < 8; digit++)
        *out++ = "0123456789ABCDEF"[(value >> (28 - digit * 4)) & 15];
    *out = 0;
    return out;
}

/* The uncaught exception kind, then main heap free and total bytes. */
static void heap_line(const struct panic_frame *frame, unsigned y)
{
    char line[64];
    char *out = line;
    if (frame->exception_kind) {
        out = copy(out, "EXC ");
        out = decimal(out, frame->exception_kind - 1);
        out = copy(out, " ");
    }
    if (!frame->heap_total) {
        copy(out, "HEAP UNAVAILABLE");
    } else {
        out = copy(out, "HEAP FREE ");
        out = decimal(out, frame->heap_free);
        out = copy(out, " OF ");
        decimal(out, frame->heap_total);
    }
    text(12, y, 1, line);
}

static int out_of_memory(const struct panic_frame *frame)
{
    uint32_t kind = frame->exception_kind;
    return kind == EXCEPTION_BAD_ALLOC ||
           ((!kind || kind == EXCEPTION_UNKNOWN) && frame->heap_total &&
            frame->heap_free < OUT_OF_MEMORY_BYTES);
}

/* Apple's text and data below its BSS, the payload's text and the heap, which
 * holds RVX modules. */
static int code_address(uint32_t address)
{
    if (address >= IRAM_BASE)
        return address >= IRAM_BASE + 8 && address < IRAM_IMAGE_END;
    return (address >= DRAM_BASE + 8 && address < OSOS_TEXT_END) ||
           (address >= (uint32_t)__payload_start + 8 && address < (uint32_t)__bss_start) ||
           (address >= (uint32_t)__payload_limit + 8 && address < DRAM_END);
}

/* The instruction before `address` is a call: ARM BL, BLX, or a write to pc
 * after mov lr, pc; for a Thumb address, a BL or BLX pair or blx rX. */
static int after_call(uint32_t address)
{
    if (!code_address(address))
        return 0;
    if (address & 1) {
        const uint16_t *half = (const uint16_t *)(address - 1);
        return ((half[-2] & 0xf800) == 0xf000 && (half[-1] & 0xe800) == 0xe800) ||
               (half[-1] & 0xff87) == 0x4780;
    }
    if (address & 3)
        return 0;
    const uint32_t *word = (const uint32_t *)address;
    uint32_t call = word[-1];
    /* RVX modules are Thumb; heap data passes the conditional checks too often. */
    if (address >= (uint32_t)__payload_limit && address < DRAM_END)
        return (call & 0xff000000) == 0xeb000000;
    return (call & 0x0f000000) == 0x0b000000 || (call & 0xff000000) == 0xfa000000 ||
           (call & 0x0ffffff0) == 0x012fff30 ||
           (word[-2] == 0xe1a0e00f && (call & 0xf000) == 0xf000);
}

/* Heap figures, the exception kind and the return addresses above sp. */
static void complete_frame(struct panic_frame *frame, struct panic_trace *trace)
{
    frame->exception_kind = exception_kind;
    uint32_t heap = *(volatile uint32_t *)ADDR_MainHeap;
    if (heap >= DRAM_BASE && heap <= DRAM_END - 8 && !(heap & 3)) {
        frame->heap_free = *(uint32_t *)(heap + MAIN_HEAP_FREE_BYTES);
        frame->heap_total = *(uint32_t *)(heap + MAIN_HEAP_TOTAL_BYTES);
    }
    uint32_t at = frame->sp;
    for (unsigned i = 0; i < RETURN_SCAN_WORDS && trace->return_count < PANIC_RETURN_WORDS;
         i++, at += 4) {
        if (at & 3 || !((at >= DRAM_BASE && at < DRAM_END) || (at >= IRAM_BASE && at < IRAM_END)))
            break;
        /* Task stacks are in the heap; a pointer into the scanned stack is data. */
        uint32_t value = *(const uint32_t *)at;
        if (value - frame->sp >= RETURN_SCAN_WORDS * 4 && after_call(value))
            trace->returns[trace->return_count++] = value;
    }
}

static void field(unsigned x, unsigned y, unsigned scale, const char *label,
                  uint32_t value)
{
    char line[15];
    unsigned i = 0;
    while (label[i] && i < 5) {
        line[i] = label[i];
        i++;
    }
    while (i < 5)
        line[i++] = ' ';
    hex(line + i, value);
    text(x, y, scale, line);
}

static int wait_bits(uintptr_t address, uint32_t mask, uint32_t expected)
{
    for (unsigned remaining = 2000000; remaining; remaining--) {
        if ((REG32(address) & mask) == expected)
            return 1;
    }
    return 0;
}

static int lcd_config(uint32_t value)
{
    if (!wait_bits(LCD_BASE + LcdRegs_status, 2, 2))
        return 0;
    for (volatile unsigned delay = 0; delay < 1000; delay++) {
    }
    LCD_CONFIG = value;
    return 1;
}

static int lcd_command(uint32_t value)
{
    if (!wait_bits(LCD_BASE + LcdRegs_status, 0x10, 0))
        return 0;
    LCD_COMMAND = value;
    return 1;
}

static int lcd_data(uint32_t value)
{
    if (!wait_bits(LCD_BASE + LcdRegs_status, 0x10, 0))
        return 0;
    LCD_DATA = value;
    return 1;
}

static int lcd_register(uint32_t command, uint32_t value)
{
    return lcd_command(command) && lcd_data(value);
}

static int lcd_range(uint32_t command, unsigned end)
{
    return lcd_command(command) && lcd_data(0) && lcd_data(0) && lcd_data(end >> 8) &&
           lcd_data(end & 255);
}

static int stop_lcd_dma(void)
{
    /* Only enabled DMAC0 channels targeting the LCD pixel port are stopped. */
    if (REG32(ClockRegister_PowerGate0) & (1u << 25))
        return 1;
    for (unsigned channel = 0; channel < DMA_ChannelCount; channel++) {
        uintptr_t base = DMA_Controller1 + DMA_ChannelRegsStart +
                         channel * DMA_ChannelRegsStride;
        uint32_t config = REG32(base + DmaChannelRegs_config);
        if (!(config & DmaChannelConfig_Enable) ||
            REG32(base + DmaChannelRegs_destination) != LCD_BASE + LcdRegs_data)
            continue;
        REG32(base + DmaChannelRegs_config) = config | (1u << 18);
        if (!wait_bits(base + DmaChannelRegs_config, 1u << 17, 0))
            return 0;
        REG32(base + DmaChannelRegs_config) = config & ~DmaChannelConfig_Enable;
        REG32(base + DmaChannelRegs_next) = 0;
    }
    return 1;
}

static int show_pixels(const struct panic_frame *frame)
{
    /* Reuse RetailOS panel initialization and the active backlight. */
    REG32(ClockRegister_PowerGate0) &= ~(1u << 1);       /* LCD clock */
    REG32(ADDR_ClockRegister_PowerGate1) &= ~(1u << 12); /* GPIO clock */
    unsigned panel = (REG32(ADDR_GPIO_PDAT6) >> 4) & 3;
    uint32_t timing = LCD_CONFIG & 0x80000007;

    /* Stop Apple's frame engine and layer scan-out before taking over the
     * command interface. */
    DISP_CONTROL &= ~DISP_LAYERS;
    REG32(LCD_BASE + LcdRegs_pipe_open) = 0;
    if (!stop_lcd_dma() || !wait_bits(LCD_BASE + LcdRegs_frame_status, 3, 0))
        return 0;
    if (!lcd_config(timing | (panel < 2 ? 0xc20 : 0xda8)))
        return 0;
    if (panel < 2) {
        if (!lcd_range(0x2a, WIDTH - 1) || !lcd_range(0x2b, HEIGHT - 1) ||
            !lcd_command(0x2c))
            return 0;
    } else {
        if (!lcd_register(0x210, 0) || !lcd_register(0x211, WIDTH - 1) ||
            !lcd_register(0x212, 0) || !lcd_register(0x213, HEIGHT - 1) ||
            !lcd_register(0x200, 0) || !lcd_register(0x201, 0) || !lcd_command(0x202))
            return 0;
    }
    if (!lcd_config(timing | 0x100db0))
        return 0;
    for (unsigned y = 0; y < HEIGHT; y++) {
        scan_y = y;
        render_line(frame);
        for (unsigned x = 0; x < WIDTH; x++) {
            if (!lcd_data(pixels[x]))
                return 0;
        }
    }
    return wait_bits(LCD_BASE + LcdRegs_status, 2, 2);
}

static void register_field(unsigned x, unsigned y, unsigned index, uint32_t value)
{
    char label[4] = {'R', '0', 0, 0};
    if (index < 10) {
        label[1] += index;
    } else {
        label[1] = '1';
        label[2] = '0' + index - 10;
    }
    field(x, y, 1, label, value);
}

static void software_details(const struct panic_frame *frame)
{
    field(12, 52, 2, "LR", frame->exception_lr);
    field(12, 72, 1, "SP", frame->sp);
    field(166, 72, 1, "CPSR", frame->cpsr);
    heap_line(frame, 84);
    text(12, 96, 1, "REGISTERS");
    text(166, 96, 1, "STACK");
    if (frame->valid) {
        for (unsigned i = 0; i < 13; i++)
            register_field(12, 108 + i * 10, i, frame->registers[i]);
    } else {
        text(12, 108, 1, "UNAVAILABLE");
    }
    for (unsigned i = 0; i < frame->stack_count && i < PANIC_STACK_WORDS; i++) {
        unsigned offset = i * 4;
        char label[4] = {'+', "0123456789ABCDEF"[offset >> 4],
                         "0123456789ABCDEF"[offset & 15], 0};
        field(166, 108 + i * 10, 1, label, frame->stack[i]);
    }
    if (!frame->stack_count)
        text(166, 108, 1, "UNAVAILABLE");
}

static void render_line(const struct panic_frame *frame)
{
    for (unsigned x = 0; x < WIDTH; x++)
        pixels[x] = BACKGROUND;

    if (reprise_recovery_valid() && REPRISE_CRASH_RECORD->report_id) {
        text(12, 16, 2, "WE RAN INTO AN ERROR");
        sad_ipod();
        if (REPRISE_CRASH_RECORD->owner.hash) {
            char name[40];
            unsigned i = 0;
            for (; i < sizeof name - 1 && REPRISE_CRASH_RECORD->owner.name[i]; i++)
                name[i] = REPRISE_CRASH_RECORD->owner.name[i];
            name[i] = 0;
            text(12, 52, 1, name[0] ? name : "EXTENSION ERROR");
            text(12, 76, 1, "CENTER WILL RESTART WITHOUT");
            text(12, 90, 1, "THIS EXTENSION.");
        } else {
            text(12, 52, 1, "REPRISEOS");
            text(12, 76, 1, "CENTER WILL RESTART. HOLD PREVIOUS");
            text(12, 90, 1, "AT START TO SKIP EXTENSIONS.");
        }
        char path[32];
        reprise_recovery_path(path, REPRISE_CRASH_RECORD->report_id);
        text(12, 116, 1, "REPORT WILL BE SAVED AFTER RESTART:");
        text(12, 130, 1, path);
        text(12, 158, 1, "OPEN AN ISSUE AND ATTACH THE REPORT:");
        unsigned length = 0;
        while (length < sizeof REPRISE_CRASH_RECORD->owner.repository &&
               REPRISE_CRASH_RECORD->owner.repository[length])
            length++;
        if (length > 88) {
            text(12, 172, 1, "SEE THE REPORT FOR THE LINK.");
        } else if (length) {
            /* Two lines of 40 characters fit left of the sad iPod; the screen
             * leaves out the https://. */
            for (unsigned half = 0; half < 2; half++) {
                char line[41];
                unsigned i = 0;
                for (; i < 40 && 8 + half * 40 + i < length; i++)
                    line[i] = REPRISE_CRASH_RECORD->owner.repository[8 + half * 40 + i];
                line[i] = 0;
                text(12, 172 + half * 14, 1, line);
            }
        } else {
            text(12, 172, 1, "GITHUB.COM/REPRISEOS/REPRISEOS/ISSUES");
        }
        text(12, 210, 2, "CENTER TO RESTART");
        return;
    }

    const char *reason = "CPU EXCEPTION";
    uint32_t pc = frame->exception_lr;
    switch (frame->type) {
    case 1:
        reason = "UNDEFINED INSTRUCTION";
        pc -= (frame->spsr & 0x20) ? 2 : 4;
        break;
    case 3:
        reason = "PREFETCH ABORT";
        pc -= 4;
        break;
    case 4:
        reason = "DATA ABORT";
        pc -= 8;
        break;
    case 5:
        reason = "RESERVED VECTOR";
        break;
    case 7:
        reason = "UNEXPECTED FIQ";
        pc -= 4;
        break;
    case 8:
        reason = out_of_memory(frame) ? "OUT OF MEMORY" : "SOFTWARE ABORT";
        break;
    }
    text(12, 10, 2, "OS PANIC");
    text(206, 10, 1, "CENTER TO RESTART");
    text(12, 32, 2, reason);
    if (frame->type == 8) {
        software_details(frame);
        return;
    }
    if (frame->valid) {
        field(12, 54, 2, "PC", pc);
        field(12, 74, 2, "EXLR", frame->exception_lr);
    } else {
        text(12, 54, 1, "EXCEPTION STACK UNREADABLE");
    }
    if (frame->type == 4) {
        field(12, 94, 2, "DFAR", frame->dfar);
        field(12, 114, 2, "DFSR", frame->dfsr);
    } else if (frame->type == 3) {
        field(12, 94, 2, "IFSR", frame->ifsr);
    }
    field(12, 134, 1, "CPSR", frame->cpsr);
    field(166, 134, 1, "SPSR", frame->spsr);
    heap_line(frame, 146);
    if (frame->valid) {
        for (unsigned i = 0; i < 13; i++)
            register_field(i < 7 ? 12 : 166, 158 + (i % 7) * 9, i, frame->registers[i]);
    } else {
        text(12, 168, 1, "SAVED REGISTERS UNAVAILABLE");
    }
    field(12, 224, 1, "CALL", frame->caller);
    field(166, 224, 1, "SP", frame->sp);
}

void reprise_panic_screen(struct panic_frame *frame)
{
    REG32(ADDR_WatchdogRegister_Control) = 0;
    static struct panic_trace trace;
    complete_frame(frame, &trace);
    /* The record is committed before the runtime's lookup runs. A fault in the
     * lookup re-enters reprise_panic_entry, which halts with the screen dark, and
     * the Menu and Center reset out of it loses the record. */
    reprise_recovery_capture(frame, &trace, NULL);
    struct reprise_crash_owner owner;
    if (rvx_gate_crash_owner(frame, &owner))
        reprise_recovery_capture(frame, &trace, &owner);
    uint32_t backlight[4];
    reprise_panic_backlight(backlight);
    reprise_recovery_backlight(backlight);
    show_pixels(frame);
    reprise_recovery_wait();
}
