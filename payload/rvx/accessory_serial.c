/* SPDX-License-Identifier: GPL-3.0-only */
#include "accessory.h"
#include "osos.h"
#include "patch.h"
#include "../../rvx-sdk/osos-2.0.5.h"
#include "../../rvx-sdk/rv_api.h"
#include "core_sites.h"

/* Apple's data by address: the runtime links without the symbols' linker script. */
#define SERIAL_CONTEXT ((uint8_t *)ADDR_SerialContext)
#define IAP_MANAGER_STATE ((const uint8_t *)ADDR_IAPManagerState)
#define UART ((volatile u32 *)UART_Base)
#define UART_HANDLER                                                                     \
    ((volatile u32 *)(ADDR_InterruptController + InterruptController_handlers) +         \
     UART0_Interrupt)

/* The serial transports. The dock UART's interrupt pushes each byte into
 * SerialContext_rx_ring, escaping AA as AA 01 and marking an overrun with
 * AA 02. Apple's "BotSerAccsryMgr" task drains the ring through
 * SerialAccessory_ParseRing. While a session is open, the core drains it on
 * the same task.
 *
 * RV_ACCESSORY_SERIAL splits the bytes into iAP1 frames: 55, a length, the
 * payload and a checksum, after an optional FF. A claimed frame goes to the
 * session whole, from FF. An unclaimed frame goes to Apple's iAP through
 * SerialTransport_DeliverFrame, as Apple's parser hands it over. Bytes
 * outside a frame are dropped. RV_ACCESSORY_SERIAL_RAW hands every byte to
 * the session.
 *
 * Apple's autobaud sets the line's rate on the accessory's first byte, and a
 * framing error or a plugged accessory sets it again. A fixed line, raw or
 * with a rate, keeps the core's rate and format: filters skip Apple's
 * restarts, and uart_interrupt writes the line back when Apple changed it. */
enum {
    /* The UART's registers, in words from UART_Base. */
    ULCON = 0x00 / 4,
    UCON = 0x04 / 4,
    UBRDIV = 0x28 / 4,
    UABRSTAT = 0x30 / 4,
    UBRCONTX = 0x34 / 4,
    UBRCONRX = 0x38 / 4,
    /* UART_EnableInterrupts' UCON: RX, timeout, error and autobaud
     * interrupts. Apple's autobaud start adds bit 17. */
    UCON_INTERRUPTS = 0x15c85,
    UCON_AUTOBAUD_START = 0x20000,
    /* UABRSTAT while the UART measures a low pulse. */
    AUTOBAUD_COUNTING = 2,
    /* The UART's clock (Rockbox: ECLK). A bit lasts 16 x (UBRDIV + 1) ticks,
     * and each bit's two UBRCON bits add or take one sixteenth of that. */
    CLOCK_HZ = 12000000,
    /* Serial_WritePort1's port. */
    WRITE_PORT = 1,
    /* Accessory_SetPowerMode's modes: the 3.3 V supply off, and on. */
    POWER_OFF = 1,
    POWER_ON = 2,
    /* The IAPManagerState_mode values in which Apple's parser keeps frames
     * (meaning unverified). */
    IAP_MODE_3 = 3,
    IAP_MODE_4 = 4,
    ESCAPE = 0xaa,
    ESCAPED_AA = 1,
    /* A pause inside a frame that ends the frame, as in Apple's parser. */
    GAP_US = 250000,
    /* The longest payload of Apple's parser. */
    APPLE_BYTES = 512,
    HEAD_BYTES = CLAIM_BYTES,
    CHUNK = 64,
    /* No state of Apple's parser. It skips bytes in this state, and starts
     * over GAP_US after its own last byte. */
    PARSE_NONE = 0xff,
    /* The bytes Serial_WritePort1 writes without a busy wait: the FIFO. */
    FIFO_BYTES = 16,
};
_Static_assert(APPLE_BYTES <= SerialFrame_bytes - SerialFrame_payload, "a SerialFrame slot");

enum { SEEK, LENGTH, LONG_LENGTH, PREFIX, BODY };
enum { TO_SESSION, TO_APPLE, TO_NOWHERE };

/* The reader task owns the framer. uart_interrupt reads `fixed` and the line
 * words. */
struct serial {
    volatile uint8_t fixed; /* the core holds the line's rate and format */
    uint8_t raw, power_off, escape;
    uint8_t phase, sink, sum;
    volatile u32 ends; /* counts end_connection */
    u32 frame_ends;    /* ends when the frame started */
    uint8_t format; /* ULCON of a fixed line */
    u32 divisor;    /* UBRDIV of a fixed line */
    u32 fine;       /* UBRCONTX and UBRCONRX of a fixed line */
    u32 rate;       /* the fixed line's rate */
    u32 last_us;    /* the last byte's time */
    u32 have, need, length;
    u32 apple_bytes;
    uint8_t head[HEAD_BYTES];
    uint8_t apple[APPLE_BYTES];
};

static struct rv_accessory *open_session(void)
{
    return accessory_session(RV_ACCESSORY_SERIAL);
}

static struct serial *serial_of(const struct rv_accessory *s)
{
    return s->state;
}

static u32 frame_bits(uint8_t format)
{
    return 1 + (format & RV_ACCESSORY_SERIAL_7_BITS ? 7 : 8) +
           (format & (RV_ACCESSORY_SERIAL_EVEN | RV_ACCESSORY_SERIAL_ODD) ? 1 : 0) +
           (format & RV_ACCESSORY_SERIAL_2_STOP ? 2 : 1);
}

/* The divisor and fine-tune pattern for `rate`, within 2 % over a whole
 * frame. 0 when the UART has none. */
static int line_for(u32 rate, uint8_t format, u32 *divisor, u32 *fine)
{
    if (rate < 2900 || rate > 760000)
        return 0;
    u32 bits = frame_bits(format);
    u32 d = (CLOCK_HZ + 8 * rate) / (16 * rate);
    d = d ? d - 1 : 0;
    if (d > 255)
        return 0;
    u32 step = d + 1, base = bits * 16 * step;
    /* The adjusted bits spread over the frame, as Apple's 0xcc330 does. */
    u32 ideal = (bits * CLOCK_HZ + rate / 2) / rate;
    int k = ideal >= base ? (int)((ideal - base + step / 2) / step)
                          : -(int)((base - ideal + step / 2) / step);
    if (k > (int)bits)
        k = (int)bits;
    if (k < -(int)bits)
        k = -(int)bits;
    u32 actual = (u32)((int)base + k * (int)step);
    unsigned long long got = (unsigned long long)actual * rate;
    unsigned long long want = (unsigned long long)bits * CLOCK_HZ;
    unsigned long long off = got > want ? got - want : want - got;
    if (off * 50 > want)
        return 0;
    u32 pattern = 0, count = (u32)(k < 0 ? -k : k);
    for (u32 i = 0; i < bits; i++)
        if ((i + 1) * count / bits != i * count / bits)
            pattern |= (k > 0 ? 1u : 3u) << (2 * i);
    if (divisor)
        *divisor = d;
    if (fine)
        *fine = pattern;
    return 1;
}

/* The rate Apple's autobaud set, from the UART, for 8N1. */
static u32 line_rate(void)
{
    u32 step = (UART[UBRDIV] & 0xff) + 1, pattern = UART[UBRCONRX];
    int adjust = 0;
    for (u32 i = 0; i < 10; i++) {
        u32 code = (pattern >> (2 * i)) & 3;
        adjust += code == 1 ? 1 : code == 3 ? -1 : 0;
    }
    u32 ticks = (u32)((int)(160 * step) + adjust * (int)step);
    return (10 * CLOCK_HZ + ticks / 2) / ticks;
}

static uint8_t ulcon(uint8_t format)
{
    return (format & RV_ACCESSORY_SERIAL_7_BITS ? 2 : 3) |
           (format & RV_ACCESSORY_SERIAL_2_STOP ? 1 << 2 : 0) |
           (format & RV_ACCESSORY_SERIAL_EVEN ? 5 << 3 : 0) |
           (format & RV_ACCESSORY_SERIAL_ODD ? 4 << 3 : 0);
}

static int autobaud_counting(void)
{
    return (UART[UABRSTAT] & 3) == AUTOBAUD_COUNTING;
}

/* Writing UCON without the start bit stops an autobaud that waits for a low
 * pulse. With the bit clear during a count, the UART interrupts on every
 * rising edge (Rockbox: uartc_port_abr_stop). The bit then stays set, and
 * the interrupt that ends the count comes back here. */
static void apply_line(const struct serial *x)
{
    u32 irq = cfw_rvx_lock();
    UART[UCON] = UCON_INTERRUPTS | (autobaud_counting() ? UCON_AUTOBAUD_START : 0);
    UART[ULCON] = x->format;
    UART[UBRDIV] = x->divisor;
    UART[UBRCONTX] = x->fine;
    UART[UBRCONRX] = x->fine;
    cfw_rvx_unlock(irq);
}

static int line_changed(const struct serial *x)
{
    return (UART[UCON] & UCON_AUTOBAUD_START) || autobaud_counting() ||
           UART[UBRDIV] != x->divisor || UART[ULCON] != x->format || UART[UBRCONRX] != x->fine;
}

/* Under cfw_rvx_lock, so the events keep the connections' order. */
static void activate(struct rv_accessory *s, u32 rate)
{
    s->rate = rate;
    s->connection++;
    s->active = 1;
    accessory_queue_event(s, RV_ACCESSORY_ACTIVE, rate);
}

static void start_connection(struct rv_accessory *s, u32 rate)
{
    u32 irq = cfw_rvx_lock();
    if (!s->active)
        activate(s, rate);
    cfw_rvx_unlock(irq);
    accessory_wake(s);
}

/* Any task. A raw session starts its next connection at once. The reader
 * drops a frame begun before the end at its next byte. */
static void end_connection(struct rv_accessory *s)
{
    u32 irq = cfw_rvx_lock();
    if (s->active && s->open)
        accessory_queue_event(s, RV_ACCESSORY_INACTIVE, 0);
    s->active = 0;
    if (s->filling < RX_SLOTS)
        s->rx[s->filling].state = MESSAGE_FREE;
    s->filling = RX_SLOTS;
    serial_of(s)->ends++;
    if (serial_of(s)->raw)
        activate(s, serial_of(s)->rate);
    cfw_rvx_unlock(irq);
    accessory_wake(s);
}

/* The next free message for the reader to fill, or 0 when all four wait. */
static int slot_begin(struct rv_accessory *s)
{
    u32 irq = cfw_rvx_lock();
    struct message *m = s->rx + s->rx_next;
    int free = m->state == MESSAGE_FREE;
    if (free) {
        m->bytes = 0;
        m->overflow = 0;
        m->connection = s->connection;
        m->state = MESSAGE_FILLING;
        s->filling = s->rx_next;
    } else {
        s->dropped++;
    }
    cfw_rvx_unlock(irq);
    return free;
}

/* Reader task: the slot is the reader's while it is FILLING. */
static void slot_append(struct rv_accessory *s, const uint8_t *data, u32 bytes)
{
    u32 index = s->filling;
    if (index >= RX_SLOTS)
        return;
    struct message *m = s->rx + index;
    if (m->bytes + bytes > s->transport->message_bytes)
        m->overflow = 1;
    else {
        accessory_copy(m->data + m->bytes, data, bytes);
        m->bytes += bytes;
    }
}

static void slot_finish(struct rv_accessory *s, int ok)
{
    u32 irq = cfw_rvx_lock();
    u32 index = s->filling;
    int ready = 0;
    if (index < RX_SLOTS) {
        struct message *m = s->rx + index;
        ready = ok && !m->overflow && m->state == MESSAGE_FILLING;
        if (ready) {
            m->state = MESSAGE_READY;
            s->rx_next = (s->rx_next + 1) % RX_SLOTS;
        } else {
            m->state = MESSAGE_FREE;
            s->dropped++;
        }
        s->filling = RX_SLOTS;
    }
    cfw_rvx_unlock(irq);
    if (ready)
        accessory_wake(s);
}

static void abort_frame(struct rv_accessory *s, struct serial *x)
{
    if (x->phase == BODY && x->sink == TO_SESSION)
        slot_finish(s, 0);
    x->phase = SEEK;
}

/* The frame's first bytes are in head: the session claims it, or Apple gets
 * it. A frame longer than a message is noise that looks like a header, or
 * too long for either. */
static void route(struct rv_accessory *s, struct serial *x)
{
    int claimed = accessory_claims(s, x->head, x->have);
    if (x->need > s->transport->message_bytes) {
        if (claimed) {
            u32 irq = cfw_rvx_lock();
            s->dropped++;
            cfw_rvx_unlock(irq);
        }
        x->phase = SEEK;
        return;
    }
    x->sink = TO_NOWHERE;
    if (claimed) {
        if (slot_begin(s)) {
            x->sink = TO_SESSION;
            slot_append(s, x->head, x->have);
        }
    } else if (x->length >= 2 && x->length <= APPLE_BYTES) {
        x->sink = TO_APPLE;
        x->apple_bytes = 0;
        for (u32 i = x->head[2] ? 3 : 5; i < x->have && x->apple_bytes < x->length; i++)
            x->apple[x->apple_bytes++] = x->head[i];
    }
    x->phase = BODY;
}

/* The first good frame starts the connection. 0 when the connection the
 * frame began in ended. */
static int connect(struct rv_accessory *s, struct serial *x)
{
    u32 rate = x->fixed ? x->rate : line_rate();
    u32 irq = cfw_rvx_lock();
    int current = x->frame_ends == x->ends;
    int start = current && !s->active;
    if (start)
        activate(s, rate);
    if (current) {
        s->rate = rate;
        if (s->filling < RX_SLOTS)
            s->rx[s->filling].connection = s->connection;
    }
    cfw_rvx_unlock(irq);
    if (start)
        accessory_wake(s);
    return current;
}

static void finish_frame(struct rv_accessory *s, struct serial *x)
{
    int ok = x->sum == 0 && connect(s, x);
    if (x->sink == TO_SESSION) {
        slot_finish(s, ok);
    } else if (x->sink == TO_APPLE && ok) {
        uint8_t mode = IAP_MANAGER_STATE[IAPManagerState_mode];
        if (mode == IAP_MODE_3 || mode == IAP_MODE_4) {
            NATIVE_CALL(SerialTransport_DeliverFrame)(
                SERIAL_CONTEXT[SerialContext_transport_id], x->apple, x->length);
            u32 irq = cfw_rvx_lock();
            s->passed++;
            cfw_rvx_unlock(irq);
        }
    }
    x->phase = SEEK;
}

/* The claims see the whole frame, or its first HEAD_BYTES. */
static void check_frame(struct rv_accessory *s, struct serial *x)
{
    if (x->phase == PREFIX && x->have == (x->need < HEAD_BYTES ? x->need : HEAD_BYTES))
        route(s, x);
    if (x->phase == BODY && x->have == x->need)
        finish_frame(s, x);
}

static void frame_byte(struct rv_accessory *s, struct serial *x, uint8_t b)
{
    if (x->phase == SEEK) {
        if (b != 0x55)
            return;
        x->frame_ends = x->ends;
        x->head[0] = 0xff;
        x->head[1] = b;
        x->have = 2;
        x->sum = 0;
        x->phase = LENGTH;
        return;
    }
    x->sum += b;
    if (x->phase == BODY) {
        x->have++;
        if (x->sink == TO_SESSION)
            slot_append(s, &b, 1);
        else if (x->sink == TO_APPLE && x->apple_bytes < x->length)
            x->apple[x->apple_bytes++] = b;
    } else {
        x->head[x->have++] = b;
        if (x->phase == LENGTH) {
            x->length = b;
            x->need = 3 + x->length + 1;
            x->phase = b ? PREFIX : LONG_LENGTH;
        } else if (x->phase == LONG_LENGTH && x->have == 5) {
            x->length = (u32)x->head[3] << 8 | x->head[4];
            x->need = 5 + x->length + 1;
            x->phase = PREFIX;
        }
    }
    check_frame(s, x);
}

/* Raw bytes join the newest message while the accessory task has yet to
 * take it, so a slow extension gets them in fewer calls. */
static void raw_bytes(struct rv_accessory *s, const uint8_t *data, u32 bytes)
{
    u32 room = s->transport->message_bytes;
    while (bytes) {
        u32 irq = cfw_rvx_lock();
        if (s->filling >= RX_SLOTS) {
            u32 last = (s->rx_next + RX_SLOTS - 1) % RX_SLOTS;
            struct message *m = s->rx + last;
            if (m->state == MESSAGE_READY && m->connection == s->connection && m->bytes < room) {
                m->state = MESSAGE_FILLING;
                s->filling = last;
                s->rx_next = last;
            }
        }
        u32 index = s->filling;
        cfw_rvx_unlock(irq);
        if (index >= RX_SLOTS) {
            if (!slot_begin(s))
                return;
            index = s->filling;
            if (index >= RX_SLOTS)
                return;
        }
        struct message *m = s->rx + index;
        u32 n = room - m->bytes < bytes ? room - m->bytes : bytes;
        slot_append(s, data, n);
        data += n;
        bytes -= n;
        if (m->bytes == room)
            slot_finish(s, 1);
    }
}

/* Takes the place of Apple's parser on the "BotSerAccsryMgr" task while a
 * session is open. The interrupt zeroes SerialContext_parse_state on a line
 * error and when autobaud set a rate: the frame it falls into ends. */
static PATCH_ARM u32 on_parse_ring(void *context, const void *next)
{
    struct rv_accessory *s = open_session();
    if (!s)
        return rvx_next(next, (u32)context, 0, 0, 0, 0, 0);
    struct serial *x = serial_of(s);
    void *ring = (uint8_t *)context + SerialContext_rx_ring;
    volatile uint8_t *state = (uint8_t *)context + SerialContext_parse_state;
    if (x->phase != SEEK && NATIVE_CALL(Clock_GetMicroseconds)() - x->last_us > GAP_US)
        abort_frame(s, x);
    uint8_t chunk[CHUNK];
    u32 count = 0;
    while (!NATIVE_CALL(SerialRing_IsEmpty)(ring)) {
        int reset = !*state;
        if (reset)
            *state = PARSE_NONE;
        if (x->phase != SEEK && (reset || x->frame_ends != x->ends))
            abort_frame(s, x);
        uint8_t b = NATIVE_CALL(SerialRing_Pop)(ring);
        if (x->escape) {
            x->escape = 0;
            if (b != ESCAPED_AA) {
                /* An overrun or a broken escape: bytes are missing. */
                if (x->raw) {
                    u32 irq = cfw_rvx_lock();
                    s->dropped++;
                    cfw_rvx_unlock(irq);
                } else {
                    abort_frame(s, x);
                }
                continue;
            }
            b = ESCAPE;
        } else if (b == ESCAPE) {
            x->escape = 1;
            continue;
        }
        if (!x->raw) {
            frame_byte(s, x, b);
            continue;
        }
        chunk[count++] = b;
        if (count == CHUNK) {
            raw_bytes(s, chunk, count);
            count = 0;
        }
    }
    if (x->raw) {
        if (count)
            raw_bytes(s, chunk, count);
        if (s->filling < RX_SLOTS)
            slot_finish(s, 1);
    }
    x->last_us = NATIVE_CALL(Clock_GetMicroseconds)();
    return 0;
}

/* Apple's iAP sends, from SerialTransport_Send. 0 is Serial_WritePort1's
 * success: Apple frees the packet as after a write. */
static PATCH_ARM u32 on_write(u32 port, const uint8_t *bytes, u32 count, u32 wait,
                              const void *next)
{
    struct rv_accessory *s = open_session();
    if (s && (s->claim_tx || serial_of(s)->raw))
        return 0;
    return rvx_next(next, port, (u32)bytes, count, wait, 0, 0);
}

/* "RsistrAccsryMgr" restarts autobaud when an accessory goes in or out. */
static PATCH_ARM u32 on_rearm(u32 port, const void *next)
{
    struct rv_accessory *s = open_session();
    if (!s)
        return rvx_next(next, port, 0, 0, 0, 0, 0);
    struct serial *x = serial_of(s);
    if (x->fixed)
        apply_line(x);
    end_connection(s);
    return x->fixed ? 0 : rvx_next(next, port, 0, 0, 0, 0, 0);
}

/* "RsistrAccsryMgr" sets the UART up again after a light sleep. */
static PATCH_ARM u32 on_init(u32 port, const void *next)
{
    u32 result = rvx_next(next, port, 0, 0, 0, 0, 0);
    struct rv_accessory *s = open_session();
    if (s && serial_of(s)->fixed)
        apply_line(serial_of(s));
    return result;
}

static PATCH_ARM u32 on_start_autobaud(u32 port, const void *next)
{
    struct rv_accessory *s = open_session();
    if (s && serial_of(s)->fixed)
        return 0;
    return rvx_next(next, port, 0, 0, 0, 0, 0);
}

/* The UART interrupt's handler while the core holds the line, in place of
 * Serial_InterruptEntry. A framing error or a bad count restarts Apple's
 * autobaud in Serial_HandleInterrupt. apply_line then writes the line back.
 *
 * The interrupt stack has 512 bytes. The kernel's services and scheduler run
 * on it too. The handler sits in Apple's table, without a hook's dispatch on
 * the stack. */
static PATCH_ARM void uart_interrupt(void)
{
    NATIVE_CALL(Serial_HandleInterrupt)(SERIAL_CONTEXT);
    struct rv_accessory *s = open_session();
    if (s && serial_of(s)->fixed && line_changed(serial_of(s)))
        apply_line(serial_of(s));
}

static const struct rvx_hook hooks[] = {
    {RV_CORE_SITE_SerialAccessory_ParseRing_call, (u32)on_parse_ring, 0, RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_Serial_WritePort1_call, (u32)on_write, 0, RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_ResistorAccessoryTask_Run_Rearm_call, (u32)on_rearm, 0, RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_ResistorAccessoryTask_Run_Init_call, (u32)on_init, 0, RV_HOOK_MODE_FILTER, 0},
    {RV_CORE_SITE_ResistorAccessoryTask_Run_StartAutobaud_call, (u32)on_start_autobaud, 0,
     RV_HOOK_MODE_FILTER, 0},
};

enum {
    FORMATS = RV_ACCESSORY_SERIAL_7_BITS | RV_ACCESSORY_SERIAL_EVEN | RV_ACCESSORY_SERIAL_ODD |
              RV_ACCESSORY_SERIAL_2_STOP,
};

static int check(const struct rv_accessory_config *c)
{
    int raw = c->transport == RV_ACCESSORY_SERIAL_RAW;
    int used = c->claims[0].length || c->claims[1].length;
    uint8_t format = c->serial.format;
    if (c->identity != RV_ACCESSORY_IDENTITY_IPOD || (c->flags & ~RV_ACCESSORY_CLAIM_TX) ||
        c->vendor_count || (format & ~FORMATS) ||
        (format & RV_ACCESSORY_SERIAL_EVEN && format & RV_ACCESSORY_SERIAL_ODD))
        return BAD_ARGUMENT;
    if (raw ? used || !c->serial.rate : !used || format)
        return BAD_ARGUMENT;
    for (u32 i = 0; i < sizeof c->serial.reserved; i++)
        if (c->serial.reserved[i])
            return BAD_ARGUMENT;
    if (c->serial.rate && !line_for(c->serial.rate, format, NULL, NULL))
        return RV_UNSUPPORTED;
    /* A fixed line needs the interrupt's handler: Apple's, or the core's own
     * while a session holds it. */
    if (c->serial.rate && *UART_HANDLER != ADDR_Serial_InterruptEntry &&
        *UART_HANDLER != (u32)uart_interrupt)
        return CONFLICT;
    return OK;
}

static void prepare(struct rv_accessory *s)
{
    struct serial *x = serial_of(s);
    x->raw = s->config.transport == RV_ACCESSORY_SERIAL_RAW;
    x->rate = s->config.serial.rate;
    x->format = ulcon(s->config.serial.format);
    line_for(x->rate, s->config.serial.format, &x->divisor, &x->fine);
    x->power_off = 0;
    x->escape = 0;
    x->phase = SEEK;
    s->link = SERIAL_CONTEXT;
}

static void opened(struct rv_accessory *s)
{
    struct serial *x = serial_of(s);
    x->fixed = x->rate != 0;
    if (x->fixed) {
        *UART_HANDLER = (u32)uart_interrupt;
        apply_line(x);
    }
    if (x->raw)
        start_connection(s, x->rate);
}

/* The line goes back to Apple's autobaud, as UART_Init and the reader's
 * start leave it. A send that runs finishes first, and the accessory task
 * goes idle, so the extension can open again at once. */
static void closed(struct rv_accessory *s)
{
    struct serial *x = serial_of(s);
    u32 port = SERIAL_CONTEXT[SerialContext_port];
    while (s->sending || s->busy)
        NATIVE_CALL(Scheduler_YieldOrDelay)(1);
    if (x->fixed) {
        x->fixed = 0;
        *UART_HANDLER = ADDR_Serial_InterruptEntry;
        NATIVE_CALL(UART_Init)(port);
        UART[UBRCONTX] = 0;
        UART[UBRCONRX] = 0;
        NATIVE_CALL(UART_EnableInterrupts)(port);
        NATIVE_CALL(UART_StartAutobaud)(port);
    }
    if (x->power_off)
        NATIVE_CALL(Accessory_SetPowerMode)(POWER_ON);
    x->power_off = 0;
}

/* Serial_WritePort1 returns 0 once the bytes left the FIFO. It keeps the CPU
 * from the tasks below while more than the FIFO holds waits, and sleeps while
 * the FIFO empties. A raw message goes out in pieces of about 10 ms with a
 * sleep in each. A frame goes out in one call: Apple's own sends may not
 * come between its bytes. */
static int transmit(struct rv_accessory *s, void *link, const uint8_t *data, u32 bytes)
{
    (void)link;
    const struct serial *x = serial_of(s);
    u32 piece = bytes;
    uint8_t connection = s->tx[s->tx_head].connection;
    if (x->raw) {
        piece = x->rate / 1000;
        if (piece < FIFO_BYTES)
            piece = FIFO_BYTES;
    }
    while (bytes) {
        u32 n = bytes < piece ? bytes : piece;
        if (!s->open || !s->active || s->connection != connection ||
            NATIVE_CALL(Serial_WritePort1)(WRITE_PORT, data, n, 1) != 0)
            return RV_NOT_BOUND;
        data += n;
        bytes -= n;
    }
    return RV_OK;
}

static int reconnect(struct rv_accessory *s)
{
    struct serial *x = serial_of(s);
    if (x->fixed)
        apply_line(x);
    end_connection(s);
    if (!x->fixed)
        NATIVE_CALL(UART_StartAutobaud)(SERIAL_CONTEXT[SerialContext_port]);
    return OK;
}

static int power(struct rv_accessory *s, int on)
{
    NATIVE_CALL(Accessory_SetPowerMode)(on ? POWER_ON : POWER_OFF);
    serial_of(s)->power_off = !on;
    return OK;
}

const struct accessory_transport accessory_serial = {
    .task_name = "RVXSerial",
    .hooks = hooks,
    .hook_count = sizeof hooks / sizeof hooks[0],
    .capabilities =
        RV_ACCESSORY_HAS_SERIAL | RV_ACCESSORY_HAS_SERIAL_RAW | RV_ACCESSORY_HAS_ACCESSORY_POWER,
    .store = 1,
    .message_bytes = RV_ACCESSORY_SERIAL_MESSAGE_BYTES,
    .state_bytes = sizeof(struct serial),
    .check = check,
    .prepare = prepare,
    .opened = opened,
    .closed = closed,
    .transmit = transmit,
    .reconnect = reconnect,
    .power = power,
};
