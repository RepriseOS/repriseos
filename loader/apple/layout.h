/* SPDX-License-Identifier: GPL-3.0-only */

/* The companion's staging and scratch memory, and the addresses it uses in the
 * BootROM and in Apple's NOR loader 2.0.5. C, assembly and linker scripts
 * include this file. */

#ifndef APPLE_LAYOUT_H
#define APPLE_LAYOUT_H

#include "../../rvx-sdk/osos-2.0.5.h"

#ifndef __ASSEMBLER__
#include <stdint.h>
#endif

/* DRAM Rockbox stages the two files in, reserved from Apple's DXE. */
#define OSOS_STAGE 0x0b000000
#define COMPANION_STAGE 0x0bc00000
#define COMPANION_STAGE_END 0x0bffc000

#define BOOTSTRAP_BYTES APPLE_LOADER_BYTES
#define OSOS_HEADER_BYTES 0x800
#define OSOS_BODY_CAPACITY 0xb20000
#define EXTENSION_BYTES 0xc000
#define SYSINFO_BYTES 0x120

/* The handoff and native helper images, behind the staged OSOS body. */
#define HANDOFF_BASE (OSOS_STAGE + OSOS_BODY_CAPACITY)
#define EXECUTION_GATE (HANDOFF_BASE + 0x8)
#define STAGED_SYSINFO 0x0bb25900
#define STAGED_HEADER 0x0bb26000
#define NATIVE_HELPER_BASE 0x0bb28000
#define NATIVE_HELPER_END (HANDOFF_BASE + EXTENSION_BYTES)

/* DXE state kept across the native driver pass, and the size of the OSOS body. */
#define DXE_STATE 0x0bb30000
#define DXE_STATE_resume 0x1c
#define DXE_REGISTERS 0x0bb31000
#define BOOT_BODY_BYTES_ADDRESS 0x0bb32000

/* IRAM scratch of the companion. PreEfi also runs on STARTUP_STACK. */
#define STARTUP_MAP 0x22030000
#define LOADED_SYSINFO 0x22034000
#define ROM_CONTEXT 0x22035000
#define LOADED_HEADER 0x22036000
#define BDS_CONTEXT 0x22037000
#define SERVICES 0x22039000
#define SERVICES_finish 0x0
#define SERVICES_flush 0x4
#define SERVICES_rom_gate 0xc
#define SERVICES_rom_gate_state 0x10
#define STARTUP_STACK 0x2203b000
#define STARTUP_RECORD 0x2203c000
#define STARTUP_RECORD_dxe_base 0x60

/* Buffers the BootROM keeps references to. */
#define STARTUP_ROM_ARENA (0x0ae00000 | DRAM_UNCACHED_ALIAS)
#define HANDOFF_ROM_ARENA (0x0ad00000 | DRAM_UNCACHED_ALIAS)

/* State the BootROM changes while it prepares an image. */
#define BOOTROM_USB_STATE_POINTER 0x2203fffc
#define EXT_IRQ_ENABLE_REGISTER 0x39a000c0

/* Apple's loader, at the address it runs from. Bit 0 marks a Thumb entry. */
#define APPLE_LOADER_BASE IRAM_BASE
#define APPLE_LOADER_BYTES 0x1f800
#define APPLE_STARTUP_BASE (APPLE_LOADER_BASE + APPLE_STARTUP_OFFSET)
#define APPLE_STARTUP_LIMIT (APPLE_LOADER_BASE + APPLE_STARTUP_LIMIT_OFFSET)
#define APPLE_PREEFI_ENTRY 0x22010545
#define APPLE_DXE_ENTER 0x220106c0
#define APPLE_HOB_INIT 0x2200f8a9
#define APPLE_DXE_LOAD 0x2200f549

/* Offsets in the loader file. */
#define APPLE_STARTUP_OFFSET 0x1a730
#define APPLE_STARTUP_LIMIT_OFFSET 0x1f510
#define APPLE_DXE_CALL_PATCH 0xf646
#define APPLE_COLD_GUARD_PATCH 0x1056c
#define APPLE_HOB_PATCH 0x1058e
#define APPLE_DXE_LOAD_PATCH 0x105b6
#define APPLE_MMU_CHECK 0x1059e
#define APPLE_PREEFI_FFS 0xe1d8

/* Modules the companion relocates to a fixed address. */
#define APPLE_ROM_BASE 0x2201c300
#define APPLE_ROM_BYTES 0x15e0
#define APPLE_CLOCK_BASE 0x2201d900
#define APPLE_CLOCK_BYTES 0x840
#define APPLE_CPU_BASE 0x2201e180
#define APPLE_CPU_BYTES 0x9e0
#define APPLE_IRQ_BASE 0x2201eb80
#define APPLE_IRQ_BYTES 0x8e0
#define APPLE_BDS_BASE 0x0bb24000
#define APPLE_BDS_BYTES 0x1500
#define APPLE_BDS_CPU_MODE_CALL 0x4ce
#define APPLE_VERSION_BASE 0x0bb25800
#define APPLE_VERSION_CODE_BYTES 0x22

/* DxeMain, relative to the address PreEfi loads it at. */
#define APPLE_DXE_IMPORT_OFFSET 0x290
#define APPLE_DXE_ENTRY_OFFSET 0x243
#define APPLE_DXE_GET_MEMORY_MAP_OFFSET 0x2465
#define APPLE_DXE_STOP_OFFSET 0x380
#define APPLE_DXE_START_IMAGE_OFFSET 0x5898
/* Room DxeMain needs below OSOS_STAGE. */
#define APPLE_DXE_ROOM 0xa000

/* What PreEfi passes to DxeMain. The stack pointer starts 16 bytes below the
 * end of the stack. */
#define APPLE_DXE_HOB_LIST DRAM_BASE
#define APPLE_DXE_STACK 0x0aff7ff0
#define APPLE_DXE_STACK_END (APPLE_DXE_STACK + 0x10)
#define APPLE_DXE_STACK_BYTES 0x20000

#ifndef __ASSEMBLER__
#define BOOT_BODY_BYTES (*(volatile uint32_t *)BOOT_BODY_BYTES_ADDRESS)

_Static_assert(STAGED_SYSINFO + SYSINFO_BYTES <= STAGED_HEADER &&
                   STAGED_HEADER + OSOS_HEADER_BYTES <= NATIVE_HELPER_BASE &&
                   NATIVE_HELPER_END <= DXE_STATE,
               "Staged regions overlap");
#endif

#endif
