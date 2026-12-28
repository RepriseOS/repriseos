/* SPDX-License-Identifier: GPL-3.0-only */
/* Every backlight poll is bounded, also when the hardware stalls. */
#include <assert.h>
#include <stdint.h>
#include "../../../rvx-sdk/osos-2.0.5.h"

static uint32_t i2c[9], clock_gates;
static uint32_t ticks;
static int clock_stopped;
static uint32_t gpio_status;

static uintptr_t controller(void);

static uint32_t fake_clock(void)
{
    return clock_stopped ? ticks : ticks++;
}

#undef ADDR_I2C0Controller
#define ADDR_I2C0Controller controller()
#undef ADDR_ClockRegister_PowerGate1
#define ADDR_ClockRegister_PowerGate1 ((uintptr_t)&clock_gates)
#undef ADDR_Clock_GetMicroseconds
#define ADDR_Clock_GetMicroseconds ((uintptr_t)fake_clock)
#include "../../../core/resident/panic/panic_backlight.c"

static uintptr_t controller(void)
{
    if (i2c[1] == (I2C_STATUS_MASTER_RECEIVE | I2C_STATUS_START) &&
        !(i2c[0] & I2C_CONTROL_ACK))
        i2c[3] = gpio_status;
    return (uintptr_t)i2c;
}

int main(void)
{
    uint32_t result[4];
    clock_gates = CLOCK_GATE_I2C0 | 0x80000000;
    i2c[4] = 1;
    i2c[3] = 0xfeed;
    reprise_panic_backlight(result); /* controller stays busy */
    assert(i2c[3] == 0xfeed);
    assert(clock_gates == 0x80000000);
    assert(result[0] == 3);
    i2c[4] = 0;
    clock_gates = 0;
    i2c[1] = I2C_STATUS_BUSY;
    reprise_panic_backlight(result); /* an interrupted transaction is left alone */
    assert(i2c[3] == 0xfeed && result[0] == 2);
    assert(!reprise_panic_hold_locked() && i2c[3] == 0xfeed);
    i2c[1] = 0;
    i2c[4] = 0;
    reprise_panic_backlight(result); /* a pending STOP is consumed first */
    assert(result[0] == 1 && !(i2c[1] & I2C_STATUS_BUSY));
    i2c[8] = I2C_TRANSFER_DONE;
    clock_stopped = 1;
    reprise_panic_backlight(result); /* frozen clock: bounded, then STOP */
    assert(result[0] == (6 | 2 << 8) && !(i2c[1] & I2C_STATUS_BUSY));
    assert(i2c[3] == PMU_BACKLIGHT_ENABLE);
    assert(!reprise_panic_hold_locked() && i2c[3] == PMU_GPIO_STATUS);
    clock_stopped = 0;
    reprise_panic_backlight(result);
    assert(i2c[3] == PMU_BACKLIGHT_ON);
    gpio_status = 0xfd;
    assert(reprise_panic_hold_locked());
    gpio_status = 0x02;
    assert(!reprise_panic_hold_locked());
    assert(!(i2c[1] & I2C_STATUS_BUSY));
    return 0;
}
