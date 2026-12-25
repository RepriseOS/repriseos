/* SPDX-License-Identifier: GPL-3.0-only */

#include "record.h"

/* Interrupts and clock gates. Rockbox does not know the purpose of gate 45. */
#define IRQ_USB 19
#define IRQ_EXT_GROUP0 33
#define EXT_DFU_BIT 2
#define GATE_SHA 0
#define GATE_AES 10
#define GATE_45 45

#define WORD(a) (*(volatile uint32_t *)(a))
#define CALL0(a) ((void (*)(void))(a))()
#define CALL1(a, x) ((void (*)(uint32_t))(a))(x)
#define CALL2(a, x, y) ((void (*)(uint32_t, uint32_t))(a))(x, y)
#define CALL3(a, x, y, z) ((void (*)(uint32_t, uint32_t, uint32_t))(a))(x, y, z)

extern void verify_rom_mapping(void);

void enter_dfu(void)
{
    verify_rom_mapping();
    /* Same context/config locations as ROM main + DFUBoot, below its SVC stack. */
    const uint32_t context = BOOTROM_CONTEXT;
    const uint32_t config = BOOTROM_DFU_CONFIG;
    WORD(BOOTROM_CONTEXT_POINTER) = context;
    WORD(BOOTROM_USB_STATE_POINTER) = BOOTROM_USB_STATE;
    CALL0(BOOTROM_READ_CLOCKS);
    CALL0(BOOTROM_IRQ_INIT);
    CALL1(BOOTROM_CLOCK_GATE_ON, GATE_AES);
    CALL1(BOOTROM_CLOCK_GATE_ON, GATE_SHA);
    CALL1(BOOTROM_CLOCK_GATE_ON, GATE_45);
    CALL1(BOOTROM_DFU_CONFIG_INIT, config); /* Populate stock DFU descriptors. */
    WORD(config) = context;
    WORD(config + 4) = BOOTROM_USB_STATE;
    WORD(config + 0x28) = 0x20000;
    WORD(config + 0x2c) = BOOTROM_IMAGE_ADDRESS;
    WORD(config + 0x34) = 0x00010101;
    WORD(config + 0x38) = 1;
    WORD(context + 0x738) = config;

    /* Enter the USB branch of ROM DFUBoot, skipping all boot-media selection. */
    CALL2(BOOTROM_IRQ_SET_HANDLER, IRQ_USB, BOOTROM_USB_IRQ_HANDLER);
    CALL3(BOOTROM_EXT_IRQ_SET_HANDLER, 0, EXT_DFU_BIT, BOOTROM_EXT_IRQ_HANDLER);
    CALL1(BOOTROM_DFU_INIT, config);
    CALL1(BOOTROM_IRQ_ENABLE, IRQ_USB);
    CALL1(BOOTROM_IRQ_ENABLE, IRQ_EXT_GROUP0);
    CALL2(BOOTROM_EXT_IRQ_ENABLE, 0, EXT_DFU_BIT);
    CALL0(BOOTROM_DMA_INIT);
    RECORD->returns++;
    verify_rom_mapping();
    /* USB requests can run once the complete return state is ready. */
    asm volatile("msr cpsr_c, #0x13" ::: "memory");
    CALL0(BOOTROM_DFU_RUN);
    for (;;)
        ;
}
