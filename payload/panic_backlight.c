/* SPDX-License-Identifier: GPL-3.0-only */

/* Polling transfer sequence follows Rockbox's s5l8702 I2C driver,
 * firmware/target/arm/s5l8702/i2c-s5l8702.c (Copyright (C) 2009 by Bertrik
 * Sikken). Modified by the RepriseOS authors, 2026. Rockbox is
 * GPL-2.0-or-later; this version is GPL-3.0-only.
 *
 * Only LEDENA is written: brightness, overvoltage protection, current limit
 * and power rails retain their values. */
#include "../rvx-sdk/osos-2.0.5.h"
#include "panic.h"
#include <stdint.h>

#define REG32(address) (*(volatile uint32_t *)(address))
#define I2C_CONTROL REG32(ADDR_I2C0Controller)
#define I2C_STATUS REG32(ADDR_I2C0Controller + I2C0Controller_status)
#define I2C_DATA REG32(ADDR_I2C0Controller + I2C0Controller_data)
#define I2C_BUSY REG32(ADDR_I2C0Controller + I2C0Controller_busy)
#define I2C_TRANSFER_STATUS REG32(ADDR_I2C0Controller + I2C0Controller_transfer_status)
#define CLOCK_GATES REG32(ADDR_ClockRegister_PowerGate1)
#define CLOCK_GATE_I2C0 PowerGate1_I2C0
#define I2C_CONTROL_ACK 0x80u
#define I2C_CONTROL_INTERRUPTS 0x3f00u
#define I2C_CONTROL_CONTINUE 0x10u
#define I2C_STATUS_MASTER_TRANSMIT 0xc0u
#define I2C_STATUS_MASTER_RECEIVE 0x80u
#define I2C_STATUS_START 0x30u
#define I2C_STATUS_BUSY 0x20u
#define I2C_STATUS_NACK 0x1u
#define I2C_BYTE_DONE 0x100u
#define I2C_TRANSFER_DONE 0x2100u
#define PMU_WRITE_ADDRESS 0xe6u
#define PMU_BACKLIGHT_ENABLE 0x29u
#define PMU_BACKLIGHT_ON 0x1u
#define PMU_GPIO_STATUS 0x87u
#define PMU_HOLD_UNLOCKED 0x02u

#define POLL_LIMIT 100000u

static int ready(void)
{
    for (unsigned n = 0; n < POLL_LIMIT; n++)
        if (!I2C_BUSY)
            return 1;
    return 0;
}

static int completed(void)
{
    for (unsigned n = 0; n < POLL_LIMIT; n++) {
        if (I2C_BUSY)
            continue;
        if (!(I2C_STATUS & I2C_STATUS_BUSY) || (I2C_TRANSFER_STATUS & I2C_BYTE_DONE)) {
            I2C_TRANSFER_STATUS |= I2C_TRANSFER_DONE;
            return 1;
        }
    }
    return 0;
}

static int settle(void)
{
    typedef uint32_t (*clock_fn)(void);
    clock_fn microseconds = (clock_fn)ADDR_Clock_GetMicroseconds;
    uint32_t start = microseconds();
    for (unsigned n = 0; n < POLL_LIMIT; n++)
        if ((uint32_t)(microseconds() - start) >= 5)
            return 1;
    return 0;
}

/* Report result: 0 not attempted, 1 ACKed, 2 busy transaction, 3 controller
 * busy timeout, 4 transfer timeout, 5 NACK, 6 stopped timer, 7 STOP timeout.
 * The upper byte identifies a failed address/register/value stage (1/2/3). */
static unsigned send_byte(uint8_t value)
{
    if (!ready())
        return 3;
    I2C_DATA = value;
    if (!settle())
        return 6;
    if (!ready())
        return 3;
    I2C_CONTROL = I2C_CONTROL;
    if (!completed())
        return 4;
    return (I2C_STATUS & I2C_STATUS_NACK) ? 5 : 1;
}

static int stop_transfer(void)
{
    if (!ready())
        return 0;
    I2C_STATUS &= ~I2C_STATUS_BUSY;
    if (!ready())
        return 0;
    I2C_CONTROL = I2C_CONTROL_CONTINUE;
    return completed();
}

/* Only a successful START leaves a transfer for the caller to stop. */
static unsigned start_transfer(unsigned mode)
{
    if (!ready())
        return 3;
    if (I2C_STATUS & I2C_STATUS_BUSY)
        return 2;
    /* Apple's driver consumes byte completion but can leave STOP pending. */
    I2C_TRANSFER_STATUS |= I2C_TRANSFER_DONE;
    if (!ready())
        return 3;
    I2C_CONTROL = (I2C_CONTROL & ~I2C_CONTROL_INTERRUPTS) | I2C_CONTROL_ACK;
    if (!ready())
        return 3;
    I2C_STATUS = mode;
    if (!ready())
        return 3;
    I2C_DATA = PMU_WRITE_ADDRESS | (mode == I2C_STATUS_MASTER_RECEIVE);
    if (!ready())
        return 3;
    I2C_STATUS = mode | I2C_STATUS_START;
    int done = completed();
    if (done && !(I2C_STATUS & I2C_STATUS_NACK))
        return 1;
    if (!stop_transfer())
        return 7;
    unsigned error = done ? 5 : 4;
    return error | (1u << 8);
}

void cfw_panic_backlight(uint32_t result[4])
{
    result[0] = 3;
    result[1] = CLOCK_GATES;
    result[2] = result[3] = 0;
    /* Leave I2C0 clocked for the Hold check. Never take over an interrupted
     * PMU transaction while IRQ/FIQ are masked. */
    CLOCK_GATES &= ~CLOCK_GATE_I2C0;
    if (!ready())
        return;
    result[2] = I2C_STATUS;
    result[3] = I2C_CONTROL;
    unsigned status = start_transfer(I2C_STATUS_MASTER_TRANSMIT);
    if (status != 1) {
        result[0] = status;
        return;
    }
    unsigned stage = 2;
    status = send_byte(PMU_BACKLIGHT_ENABLE);
    if (status == 1) {
        stage = 3;
        status = send_byte(PMU_BACKLIGHT_ON);
    }
    result[0] = status == 1 ? 1 : status | stage << 8;
    if (!stop_transfer())
        result[0] = 7;
}

/* A failed PMU read must not disable the only warm restart path. */
int cfw_panic_hold_locked(void)
{
    if (start_transfer(I2C_STATUS_MASTER_TRANSMIT) != 1)
        return 0;
    unsigned status = send_byte(PMU_GPIO_STATUS);
    if (!stop_transfer() || status != 1)
        return 0;

    if (start_transfer(I2C_STATUS_MASTER_RECEIVE) != 1)
        return 0;
    int locked = 0;
    if (ready()) {
        I2C_CONTROL &= ~I2C_CONTROL_ACK;
        if (completed() && ready())
            locked = !(I2C_DATA & PMU_HOLD_UNLOCKED);
    }
    stop_transfer();
    return locked;
}
