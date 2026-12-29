/* SPDX-License-Identifier: GPL-3.0-only */

/* Every address the USB helper uses. The first part is also for assembly and
 * the linker script. */

#ifndef REPRISE_MEMORY_H
#define REPRISE_MEMORY_H

/* Return code, copied to IRAM0 to start Apple's DFU again. */
#define RETURN_ADDR 0x22010000
#define RETURN_LIMIT 0x22014000

/* Results at the end of IRAM0, read by the installer. */
#define RECORD_ADDR 0x2201f000
#define UPLOAD_RESULT_ADDRESS 0x2201fa80
#define STORAGE_RESULT_ADDRESS 0x2201fbc0
/* REPRISE_TRACE_ADDRESS in core/resident/panic/recovery.h, where the core keeps its
 * crash data. */
#define CRASH_TRACE_ADDRESS 0x2201fdc0

/* The linked helper: IRAM1 for code and stacks, DRAM up to the USB buffer. */
#define HELPER_IRAM_START 0x22020800
#define HELPER_IRAM_END 0x22040000
#define HELPER_DRAM_START 0x08000000
#define UPLOAD_DATA_ADDRESS 0x09800000

/* Clearing the low bits maps the BootROM at address zero. */
#define MIUCON_ADDRESS 0x38100000

/* RAM the BootROM uses in DFU mode. Each *_STACK is the top of a stack. */
#define BOOTROM_RAM_START 0x22020000
#define BOOTROM_RAM_END 0x22040000
#define BOOTROM_FIQ_STACK 0x22022c80
#define BOOTROM_IRQ_STACK 0x22022c60
#define BOOTROM_ABORT_STACK 0x22020860
#define BOOTROM_UNDEFINED_STACK 0x22020840
/* Below the config and the context, which the BootROM keeps on its own SVC stack. */
#define RETURN_SVC_STACK 0x220264e8
#define BOOTROM_DFU_CONFIG 0x220264f0
#define BOOTROM_CONTEXT 0x2202653c
#define BOOTROM_USB_STATE 0x22028000
#define BOOTROM_CONTEXT_POINTER 0x2203fff8
#define BOOTROM_USB_STATE_POINTER 0x2203fffc
/* Where the BootROM puts the image it receives. */
#define BOOTROM_IMAGE_ADDRESS 0x22000000

/* BootROM functions, named from their code in the S5L8702 ROM that
 * `compatibility.bootrom_sha256` in firmware/apple.json identifies. */
#define BOOTROM_BASE 0x20000000
#define BOOTROM_IRQ_ENABLE 0x20000ef0
#define BOOTROM_EXT_IRQ_ENABLE 0x20000fd4      /* (group, bit) */
#define BOOTROM_IRQ_SET_HANDLER 0x2000106c     /* (irq, handler) */
#define BOOTROM_EXT_IRQ_SET_HANDLER 0x20001198 /* (group, bit, handler) */
#define BOOTROM_IRQ_INIT 0x200011bc
#define BOOTROM_CLOCK_GATE_ON 0x2000147c
#define BOOTROM_READ_CLOCKS 0x200017ac
#define BOOTROM_DFU_CONFIG_INIT 0x200031dc
#define BOOTROM_DFU_INIT 0x200035a8
#define BOOTROM_DFU_RUN 0x200036c8
#define BOOTROM_USB_IRQ_HANDLER 0x20003790
#define BOOTROM_EXT_IRQ_HANDLER 0x20003798
#define BOOTROM_DMA_INIT 0x200090e8

#ifndef __ASSEMBLER__
#ifdef UPLOAD_TEST_MEMORY
#include "test_memory.h"
#else
#define UPLOAD_CONFIG_QUALIFIER const volatile
#define UPLOAD_DATA ((uint8_t *)UPLOAD_DATA_ADDRESS)
#define UPLOAD_RESULT ((struct upload_result *)UPLOAD_RESULT_ADDRESS)
#define STORAGE_RESULT ((struct storage_result *)STORAGE_RESULT_ADDRESS)
#endif
#endif

#endif
